/*
 * TactileCAD Native macOS Studio (AppKit + WKWebView + Embedded C++20 B-Rep Core)
 *
 * Cross-compiled on Linux/Windows with Zig (zero Xcode, zero Apple SDK, zero macOS runner).
 * Links ONLY against /usr/lib/libSystem.B.dylib; reaches AppKit & WebKit at runtime
 * via dlopen + typed objc_msgSend (adapted from Foadsf/floss-macos-gui-mwe).
 *
 * SPDX-License-Identifier: MIT OR Apache-2.0
 */

#include "tactile_cad.h"
#include "build_info.h"
#include "embedded_assets.h"

extern "C" {
#include "objc_rt.h"
}

#include <arpa/inet.h>
#include <netinet/in.h>
#include <pthread.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#if defined(__aarch64__)
#define TCAD_SLICE_ARCH "arm64"
#elif defined(__x86_64__)
#define TCAD_SLICE_ARCH "x86_64"
#else
#define TCAD_SLICE_ARCH "unknown"
#endif

namespace {

std::atomic<bool> g_server_running{true};
std::atomic<bool> g_rt_loaded{false};
int g_listen_fd = -1;
uint16_t g_server_port = 0;

double extract_json_tol(const std::string& body, double fallback = 0.005) {
    const auto pos = body.find("\"tol\"");
    if (pos == std::string::npos) return fallback;
    const auto colon = body.find(':', pos + 5);
    if (colon == std::string::npos) return fallback;
    char* endp = nullptr;
    const double v = std::strtod(body.c_str() + colon + 1, &endp);
    if (endp == body.c_str() + colon + 1 || v < 0.002 || v > 0.35) return fallback;
    return v;
}

void trigger_macos_haptic() {
    if (!g_rt_loaded.load()) return;
    id mgr_cls = reinterpret_cast<id>(CLS("NSHapticFeedbackManager"));
    if (!mgr_cls) return;
    id performer = MSG(id)(mgr_cls, S("defaultPerformer"));
    if (performer) {
        // NSHapticFeedbackPatternLevelChange (2), NSHapticFeedbackPerformanceTimeDefault (0)
        MSG(void, NSInteger, NSUInteger)(performer, S("performFeedbackPattern:performanceTime:"), 2, 0);
    }
}

std::string json_escape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 32);
    for (char c : s) {
        if (c == '\\') out += "\\\\";
        else if (c == '"') out += "\\\"";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (c == '\t') out += "\\t";
        else out.push_back(c);
    }
    return out;
}

void send_all(int fd, const char* data, size_t len) {
    size_t sent = 0;
    while (sent < len) {
        ssize_t n = send(fd, data + sent, len - sent, 0);
        if (n <= 0) break;
        sent += static_cast<size_t>(n);
    }
}

void send_http(int fd, int status, const char* status_text, const char* content_type, const void* body, size_t len) {
    char hdr[512];
    int hlen = std::snprintf(
        hdr, sizeof(hdr),
        "HTTP/1.1 %d %s\r\n"
        "Content-Type: %s\r\n"
        "Content-Length: %zu\r\n"
        "Access-Control-Allow-Origin: *\r\n"
        "Connection: close\r\n\r\n",
        status, status_text, content_type, len
    );
    send_all(fd, hdr, static_cast<size_t>(hlen));
    if (body && len > 0) send_all(fd, static_cast<const char*>(body), len);
}

std::string extract_json_project(const std::string& body) {
    // Accepts either {"project":{...}} or direct .tcad JSON
    const auto pos = body.find("\"project\"");
    if (pos == std::string::npos) return body;
    const auto brace = body.find('{', pos + 9);
    if (brace == std::string::npos) return body;
    int depth = 0;
    bool in_str = false;
    for (size_t i = brace; i < body.size(); ++i) {
        char c = body[i];
        if (c == '"' && (i == 0 || body[i - 1] != '\\')) in_str = !in_str;
        else if (!in_str) {
            if (c == '{') ++depth;
            else if (c == '}') {
                --depth;
                if (depth == 0) return body.substr(brace, i - brace + 1);
            }
        }
    }
    return body;
}

void handle_client(int fd) {
    std::string req;
    req.reserve(8192);
    char buf[4096];
    size_t content_length = 0;
    size_t header_end = std::string::npos;

    for (;;) {
        ssize_t n = recv(fd, buf, sizeof(buf), 0);
        if (n <= 0) break;
        req.append(buf, static_cast<size_t>(n));
        if (header_end == std::string::npos) {
            header_end = req.find("\r\n\r\n");
            if (header_end != std::string::npos) {
                const auto cl_pos = req.find("Content-Length:");
                const auto cl_pos2 = (cl_pos == std::string::npos) ? req.find("content-length:") : cl_pos;
                if (cl_pos2 != std::string::npos && cl_pos2 < header_end) {
                    content_length = static_cast<size_t>(std::strtoull(req.c_str() + cl_pos2 + 15, nullptr, 10));
                }
            }
        }
        if (header_end != std::string::npos && req.size() >= header_end + 4 + content_length) break;
        if (req.size() > 8 * 1024 * 1024) break;
    }

    if (req.empty()) return;
    const auto sp1 = req.find(' ');
    const auto sp2 = (sp1 != std::string::npos) ? req.find(' ', sp1 + 1) : std::string::npos;
    if (sp1 == std::string::npos || sp2 == std::string::npos) return;

    const std::string method = req.substr(0, sp1);
    std::string path = req.substr(sp1 + 1, sp2 - sp1 - 1);
    const auto qpos = path.find('?');
    if (qpos != std::string::npos) path = path.substr(0, qpos);
    const std::string body = (header_end != std::string::npos && req.size() > header_end + 4)
        ? req.substr(header_end + 4) : "";

    if (method == "OPTIONS") {
        send_http(fd, 204, "No Content", "text/plain", "", 0);
        return;
    }

    if (method == "GET") {
        if (path == "/api/health") {
            const std::string j = "{\"ok\":true,\"tcad_cli\":\"embedded-macos-cpp20\",\"tcad_occt_cli\":null,\"tcad_wasm\":\"embedded\",\"macos_haptic\":true}";
            send_http(fd, 200, "OK", "application/json", j.data(), j.size());
            return;
        }
        if (path == "/") path = "/tactile-cad-mvp.html";
        for (size_t i = 0; i < TCAD_EMBEDDED_ASSET_COUNT; ++i) {
            if (path == TCAD_EMBEDDED_ASSETS[i].path) {
                send_http(fd, 200, "OK", TCAD_EMBEDDED_ASSETS[i].mime,
                          TCAD_EMBEDDED_ASSETS[i].data, TCAD_EMBEDDED_ASSETS[i].size);
                return;
            }
        }
        const std::string nf = "{\"ok\":false,\"error\":\"Not found\"}";
        send_http(fd, 404, "Not Found", "application/json", nf.data(), nf.size());
        return;
    }

    if (method == "POST") {
        if (path == "/api/haptic") {
            trigger_macos_haptic();
            const std::string ok = "{\"ok\":true}";
            send_http(fd, 200, "OK", "application/json", ok.data(), ok.size());
            return;
        }
        if (path == "/api/build") {
            const std::string proj = extract_json_project(body);
            const double tol = extract_json_tol(body, 0.005);
            const size_t mlen = tcad_eval_project_json(proj.c_str(), tol, nullptr, 0);
            if (mlen == 0) {
                const std::string err = "{\"ok\":false,\"error\":\"C++20 evaluation failed\"}";
                send_http(fd, 422, "Unprocessable Entity", "application/json", err.data(), err.size());
                return;
            }
            std::string mesh_json(mlen + 1, '\0');
            tcad_eval_project_json(proj.c_str(), tol, mesh_json.data(), mesh_json.size());
            mesh_json.resize(mlen);

            const size_t slen = tcad_export_project_artifact(proj.c_str(), "step", tol, nullptr, 0);
            std::string step_str(slen, '\0');
            if (slen > 0) {
                tcad_export_project_artifact(proj.c_str(), "step", tol, reinterpret_cast<uint8_t*>(step_str.data()), slen);
            }
            const std::string resp = "{\"ok\":true,\"mesh\":" + mesh_json + ",\"step\":\"" + json_escape(step_str) + "\"}";
            send_http(fd, 200, "OK", "application/json", resp.data(), resp.size());
            return;
        }
        if (path == "/api/solve-sketch-graph") {
            const size_t need = tcad_solve_sketch_graph_json(body.c_str(), nullptr, 0);
            if (need == 0) {
                const std::string err = "{\"ok\":false,\"error\":\"DogLeg solve failed\"}";
                send_http(fd, 422, "Unprocessable Entity", "application/json", err.data(), err.size());
                return;
            }
            std::string rep(need + 1, '\0');
            tcad_solve_sketch_graph_json(body.c_str(), rep.data(), rep.size());
            rep.resize(need);
            const std::string resp = "{\"ok\":true,\"report\":" + rep + "}";
            send_http(fd, 200, "OK", "application/json", resp.data(), resp.size());
            return;
        }
        if (path == "/api/export-2d" || path == "/api/export-hlr-svg") {
            const std::string proj = extract_json_project(body);
            const size_t dlen = tcad_export_project_artifact(proj.c_str(), "dxf", 0.03, nullptr, 0);
            const size_t slen = tcad_export_project_artifact(proj.c_str(), "svg", 0.03, nullptr, 0);
            std::string dxf(dlen, '\0'), svg(slen, '\0');
            if (dlen > 0) tcad_export_project_artifact(proj.c_str(), "dxf", 0.03, reinterpret_cast<uint8_t*>(dxf.data()), dlen);
            if (slen > 0) tcad_export_project_artifact(proj.c_str(), "svg", 0.03, reinterpret_cast<uint8_t*>(svg.data()), slen);
            const std::string resp = "{\"ok\":true,\"hlr\":true,\"dxf\":\"" + json_escape(dxf) + "\",\"svg\":\"" + json_escape(svg) + "\"}";
            send_http(fd, 200, "OK", "application/json", resp.data(), resp.size());
            return;
        }
    }
    const std::string err = "{\"ok\":false,\"error\":\"Unsupported endpoint\"}";
    send_http(fd, 404, "Not Found", "application/json", err.data(), err.size());
}

void* server_thread_fn(void*) {
    while (g_server_running.load()) {
        struct sockaddr_in cli{};
        socklen_t clilen = sizeof(cli);
        int cfd = accept(g_listen_fd, reinterpret_cast<struct sockaddr*>(&cli), &clilen);
        if (cfd < 0) continue;
        handle_client(cfd);
        close(cfd);
    }
    return nullptr;
}

bool start_embedded_server() {
    g_listen_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (g_listen_fd < 0) return false;
    int yes = 1;
    setsockopt(g_listen_fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));

    struct sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons(0);
    if (bind(g_listen_fd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) != 0) return false;
    if (listen(g_listen_fd, 16) != 0) return false;

    socklen_t alen = sizeof(addr);
    if (getsockname(g_listen_fd, reinterpret_cast<struct sockaddr*>(&addr), &alen) != 0) return false;
    g_server_port = ntohs(addr.sin_port);

    pthread_t th;
    pthread_create(&th, nullptr, server_thread_fn, nullptr);
    pthread_detach(th);
    return true;
}

static BOOL app_should_terminate_after_last_window_closed(id, SEL, id) { return YES; }

int run_self_test() {
    const char* proj = "{\"name\":\"MacSelfTest\",\"features\":[{\"id\":1,\"type\":\"BaseExtrude\",\"profile_pts\":[[0,0],[40,0],[40,30],[0,30]],\"height_or_depth\":12.0}]}";
    const size_t mlen = tcad_eval_project_json(proj, 0.04, nullptr, 0);
    const size_t slen = tcad_export_project_artifact(proj, "step", 0.04, nullptr, 0);
    if (mlen < 200 || slen < 400 || TCAD_EMBEDDED_ASSET_COUNT < 2) {
        std::fprintf(stderr, "Self-test FAILED (mesh=%zu, step=%zu, assets=%zu)\n",
                     mlen, slen, static_cast<size_t>(TCAD_EMBEDDED_ASSET_COUNT));
        return 1;
    }
    std::printf("TactileCAD %s (%s) self-test PASS: mesh_json=%zu B, step=%zu B, embedded_assets=%zu\n",
                APP_VERSION, TCAD_SLICE_ARCH, mlen, slen, static_cast<size_t>(TCAD_EMBEDDED_ASSET_COUNT));
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--version") == 0) {
            std::printf("%s %s (%s, commit %s, built %s, %s)\n",
                        APP_NAME, APP_VERSION, TCAD_SLICE_ARCH, BUILD_COMMIT, BUILD_DATE, TOOLCHAIN);
            return 0;
        }
        if (std::strcmp(argv[i], "--self-test") == 0) {
            return run_self_test();
        }
    }

    if (!start_embedded_server()) {
        std::fprintf(stderr, "Failed to start embedded TactileCAD loopback bridge\n");
        return 1;
    }

    if (!rt_load()) return 1;
    g_rt_loaded.store(true);
    if (!dlopen("/System/Library/Frameworks/WebKit.framework/WebKit", RTLD_LAZY | RTLD_GLOBAL)) {
        std::fprintf(stderr, "dlopen(WebKit) failed: %s\n", dlerror());
        return 1;
    }

    id pool = alloc_init("NSAutoreleasePool");
    id app = MSG(id)(CLS("NSApplication"), S("sharedApplication"));
    MSG(void, NSInteger)(app, S("setActivationPolicy:"), 0 /* NSApplicationActivationPolicyRegular */);

    // App delegate so closing the main window quits cleanly
    Class del_cls = rt.allocateClassPair(rt.getClass("NSObject"), "TactileAppDelegate", 0);
    rt.addMethod(del_cls, S("applicationShouldTerminateAfterLastWindowClosed:"),
                 reinterpret_cast<IMP>(app_should_terminate_after_last_window_closed), "c@:@");
    rt.registerClassPair(del_cls);
    id delegate = alloc_init("TactileAppDelegate");
    MSG(void, id)(app, S("setDelegate:"), delegate);

    // Minimal macOS menu bar (Quit Cmd+Q)
    id menubar = alloc_init("NSMenu");
    id app_menu_item = alloc_init("NSMenuItem");
    MSG(void, id)(menubar, S("addItem:"), app_menu_item);
    id app_menu = alloc_init("NSMenu");
    id quit_item = MSG(id, id, SEL, id)(
        MSG(id)(CLS("NSMenuItem"), S("alloc")),
        S("initWithTitle:action:keyEquivalent:"),
        str("Quit TactileCAD"), S("terminate:"), str("q")
    );
    MSG(void, id)(app_menu, S("addItem:"), quit_item);
    MSG(void, id)(app_menu_item, S("setSubmenu:"), app_menu);
    MSG(void, id)(app, S("setMainMenu:"), menubar);

    // Native AppKit window hosting WKWebView
    const NSUInteger style = (1u << 0) | (1u << 1) | (1u << 2) | (1u << 3); // Titled|Closable|Miniaturizable|Resizable
    id window = MSG(id, NSRect, NSUInteger, NSUInteger, BOOL)(
        MSG(id)(CLS("NSWindow"), S("alloc")),
        S("initWithContentRect:styleMask:backing:defer:"),
        rect(120, 90, 1280, 820), style, 2 /* NSBackingStoreBuffered */, NO
    );
    MSG(void, id)(window, S("setTitle:"), str("TactileCAD Studio"));
    MSG(void)(window, S("center"));

    id cfg = alloc_init("WKWebViewConfiguration");
    id content_view = MSG(id)(window, S("contentView"));
    NSRect bounds = rt_bounds(content_view);
    id webview = MSG(id, NSRect, id)(
        MSG(id)(CLS("WKWebView"), S("alloc")),
        S("initWithFrame:configuration:"),
        bounds, cfg
    );
    MSG(void, NSUInteger)(webview, S("setAutoresizingMask:"), 2 | 16 /* WidthSizable | HeightSizable */);
    MSG(void, id)(content_view, S("addSubview:"), webview);

    char url_buf[128];
    std::snprintf(url_buf, sizeof(url_buf), "http://127.0.0.1:%u/tactile-cad-mvp.html", static_cast<unsigned>(g_server_port));
    id nsurl = MSG(id, id)(CLS("NSURL"), S("URLWithString:"), str(url_buf));
    id req = MSG(id, id)(CLS("NSURLRequest"), S("requestWithURL:"), nsurl);
    MSG(id, id)(webview, S("loadRequest:"), req);

    MSG(void, id)(window, S("makeKeyAndOrderFront:"), nil);
    MSG(void, BOOL)(app, S("activateIgnoringOtherApps:"), YES);
    MSG(void)(app, S("run"));

    g_server_running.store(false);
    if (g_listen_fd >= 0) close(g_listen_fd);
    MSG(void)(pool, S("drain"));
    return 0;
}
