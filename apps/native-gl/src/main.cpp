// TactileCAD Native Desktop GPU Viewport (SDL2 + OpenGL 3.3 Core + libtactile_cad)
// License: MIT OR Apache-2.0

#include "tactile_cad.h"
#include "tcad/interop.hpp"
#include "tcad/layout.hpp"
#include "tcad/project_io.hpp"
#include "tcad/touch.hpp"

#include <GL/glew.h>
#include <SDL2/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

using namespace tcad;

namespace {

const char* kPbrVert = R"GLSL(
#version 330 core
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNorm;
layout(location = 2) in uint aPickId;

uniform mat4 uViewProj;
out vec3 vWorldPos;
out vec3 vNormal;
flat out uint vPickId;

void main() {
    vWorldPos = aPos;
    vNormal = aNorm;
    vPickId = aPickId;
    gl_Position = uViewProj * vec4(aPos, 1.0);
}
)GLSL";

const char* kPbrFrag = R"GLSL(
#version 330 core
in vec3 vWorldPos;
in vec3 vNormal;
flat in uint vPickId;

uniform vec3 uEyePos;
uniform uint uSelectedPickId;
out vec4 FragColor;

void main() {
    vec3 N = normalize(vNormal);
    vec3 V = normalize(uEyePos - vWorldPos);
    vec3 L1 = normalize(vec3(0.55, -0.45, 0.72));
    vec3 L2 = normalize(vec3(-0.65, 0.55, 0.38));

    float diff1 = max(dot(N, L1), 0.0);
    float diff2 = max(dot(N, L2), 0.0);
    vec3 H1 = normalize(L1 + V);
    float spec = pow(max(dot(N, H1), 0.0), 42.0) * 0.24;
    float hemi = 0.5 * N.z + 0.5;
    float fresnel = pow(1.0 - max(dot(N, V), 0.0), 3.0) * 0.14;

    vec3 baseColor = (vPickId == uSelectedPickId && uSelectedPickId != 0u)
        ? vec3(0.11, 0.48, 0.86)
        : vec3(0.84, 0.86, 0.89);

    vec3 ambient = mix(vec3(0.18, 0.20, 0.23), vec3(0.36, 0.39, 0.43), hemi);
    vec3 color = baseColor * (ambient + diff1 * 0.68 + diff2 * 0.24) + vec3(spec + fresnel);
    color = pow(clamp(color, 0.0, 1.0), vec3(1.0 / 2.2));
    FragColor = vec4(color, 1.0);
}
)GLSL";

const char* kEdgeVert = R"GLSL(
#version 330 core
layout(location = 0) in vec3 aPos;
uniform mat4 uViewProj;
void main() {
    vec4 clip = uViewProj * vec4(aPos, 1.0);
    clip.z -= 0.0005 * clip.w;
    gl_Position = clip;
}
)GLSL";

const char* kEdgeFrag = R"GLSL(
#version 330 core
uniform vec4 uColor;
out vec4 FragColor;
void main() {
    FragColor = uColor;
}
)GLSL";

const char* kPickVert = R"GLSL(
#version 330 core
layout(location = 0) in vec3 aPos;
layout(location = 2) in uint aPickId;
uniform mat4 uViewProj;
flat out uint vPickId;
void main() {
    vPickId = aPickId;
    gl_Position = uViewProj * vec4(aPos, 1.0);
}
)GLSL";

const char* kPickFrag = R"GLSL(
#version 330 core
flat in uint vPickId;
layout(location = 0) out uint OutPickId;
void main() {
    OutPickId = vPickId;
}
)GLSL";

const char* kHudVert = R"GLSL(
#version 330 core
layout(location = 0) in vec2 aPos;
uniform vec2 uScreenSize;
void main() {
    vec2 ndc = vec2(2.0 * aPos.x / uScreenSize.x - 1.0, 1.0 - 2.0 * aPos.y / uScreenSize.y);
    gl_Position = vec4(ndc, 0.0, 1.0);
}
)GLSL";

const char* kHudFrag = R"GLSL(
#version 330 core
uniform vec4 uColor;
out vec4 FragColor;
void main() {
    FragColor = uColor;
}
)GLSL";

struct Mat4f {
    float m[16]{};
};

Mat4f mat4_mul(const Mat4f& a, const Mat4f& b) {
    Mat4f r{};
    for (int c = 0; c < 4; ++c) {
        for (int row = 0; row < 4; ++row) {
            r.m[c * 4 + row] =
                a.m[0 * 4 + row] * b.m[c * 4 + 0] +
                a.m[1 * 4 + row] * b.m[c * 4 + 1] +
                a.m[2 * 4 + row] * b.m[c * 4 + 2] +
                a.m[3 * 4 + row] * b.m[c * 4 + 3];
        }
    }
    return r;
}

Mat4f perspective_gl(float fov_y_rad, float aspect, float near_p, float far_p) {
    const float f = 1.0f / std::tan(0.5f * fov_y_rad);
    Mat4f r{};
    r.m[0] = f / aspect;
    r.m[5] = f;
    r.m[10] = (far_p + near_p) / (near_p - far_p);
    r.m[11] = -1.0f;
    r.m[14] = (2.0f * far_p * near_p) / (near_p - far_p);
    return r;
}

Mat4f look_at_gl(Vec3 eye, Vec3 target, Vec3 up) {
    const Vec3 f = (target - eye).norm();
    const Vec3 s = f.cross(up).norm();
    const Vec3 u = s.cross(f);
    Mat4f r{};
    r.m[0] = static_cast<float>(s.x); r.m[4] = static_cast<float>(s.y); r.m[8] = static_cast<float>(s.z);
    r.m[1] = static_cast<float>(u.x); r.m[5] = static_cast<float>(u.y); r.m[9] = static_cast<float>(u.z);
    r.m[2] = static_cast<float>(-f.x); r.m[6] = static_cast<float>(-f.y); r.m[10] = static_cast<float>(-f.z);
    r.m[12] = static_cast<float>(-s.dot(eye));
    r.m[13] = static_cast<float>(-u.dot(eye));
    r.m[14] = static_cast<float>(f.dot(eye));
    r.m[15] = 1.0f;
    return r;
}

GLuint compile_shader(GLenum type, const char* src) {
    GLuint sh = glCreateShader(type);
    glShaderSource(sh, 1, &src, nullptr);
    glCompileShader(sh);
    GLint ok = 0;
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetShaderInfoLog(sh, sizeof(log), nullptr, log);
        throw std::runtime_error(std::string("GLSL compile error: ") + log);
    }
    return sh;
}

GLuint link_program(const char* vs, const char* fs) {
    GLuint v = compile_shader(GL_VERTEX_SHADER, vs);
    GLuint f = compile_shader(GL_FRAGMENT_SHADER, fs);
    GLuint p = glCreateProgram();
    glAttachShader(p, v);
    glAttachShader(p, f);
    glLinkProgram(p);
    glDeleteShader(v);
    glDeleteShader(f);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetProgramInfoLog(p, sizeof(log), nullptr, log);
        throw std::runtime_error(std::string("GLSL link error: ") + log);
    }
    return p;
}

ProjectDocument make_preset(int idx) {
    ProjectDocument doc;
    if (idx == 0) {
        doc.name = "SensorHousing_MVP";
        FeatureNode base; base.id = 1; base.type = FeatureType::BaseExtrude; base.name = "Base 80x50x18";
        base.profile_pts = {{0, 0}, {80, 0}, {80, 50}, {0, 50}}; base.height_or_depth = 18.0;
        doc.features.push_back(base);
        FeatureNode fil; fil.id = 2; fil.type = FeatureType::CornerFillet; fil.name = "Fillets R6";
        fil.corner_radii = {{0, 6.0}, {1, 6.0}, {2, 6.0}, {3, 6.0}};
        doc.features.push_back(fil);
        FeatureNode h1; h1.id = 3; h1.type = FeatureType::ThroughHole; h1.name = "Left Bore R4";
        h1.circle_center = {12.0, 25.0}; h1.radius = 4.0;
        doc.features.push_back(h1);
        FeatureNode h2; h2.id = 4; h2.type = FeatureType::ThroughHole; h2.name = "Right Bore R4";
        h2.circle_center = {68.0, 25.0}; h2.radius = 4.0;
        doc.features.push_back(h2);
        FeatureNode pocket; pocket.id = 5; pocket.type = FeatureType::FacePocket; pocket.name = "PCB Cavity";
        pocket.host_face_tag = "CapTop"; pocket.profile_pts = {{24, 12}, {56, 12}, {56, 38}, {24, 38}};
        pocket.corner_radius = 3.0; pocket.height_or_depth = 8.0;
        doc.features.push_back(pocket);
        FeatureNode pin; pin.id = 6; pin.type = FeatureType::FaceBoss; pin.name = "Standoff Pin";
        pin.host_face_tag = "PocketFloor:5"; pin.is_circle_profile = true;
        pin.circle_center = {40.0, 25.0}; pin.radius = 3.5; pin.height_or_depth = 5.0;
        doc.features.push_back(pin);
    } else if (idx == 1) {
        doc.name = "TurnedFlange_MVP";
        FeatureNode rev; rev.id = 1; rev.type = FeatureType::BaseRevolve; rev.name = "Stepped Flange";
        rev.profile_pts = {{10, 0}, {32, 0}, {32, 6}, {22, 6}, {18, 22}, {10, 22}};
        doc.features.push_back(rev);
    } else {
        doc.name = "ShelledEnclosure_MVP";
        FeatureNode base; base.id = 1; base.type = FeatureType::BaseExtrude; base.name = "Box 60x40x20";
        base.profile_pts = {{0, 0}, {60, 0}, {60, 40}, {0, 40}}; base.height_or_depth = 20.0;
        doc.features.push_back(base);
        FeatureNode fil; fil.id = 2; fil.type = FeatureType::CornerFillet; fil.name = "Fillets R6";
        fil.corner_radii = {{0, 6.0}, {1, 6.0}, {2, 6.0}, {3, 6.0}};
        doc.features.push_back(fil);
        FeatureNode sh; sh.id = 3; sh.type = FeatureType::Shell; sh.name = "Shell 2.5mm";
        sh.wall_thickness = 2.5;
        doc.features.push_back(sh);
    }
    return doc;
}

int run_smoke_test() {
    for (int preset = 0; preset < 3; ++preset) {
        auto doc = make_preset(preset);
        auto built = build_project(doc, 0.02);
        if (!built.manifold.valid) {
            std::cerr << "[SMOKE FAIL] Preset " << preset << " manifold invalid\n";
            return 2;
        }
        std::cout << "[SMOKE] Preset '" << doc.name << "' manifold=VALID vol="
                  << std::fixed << std::setprecision(2) << built.mesh_volume_mm3
                  << " mm^3 tris=" << (built.mesh.triangle_indices.size() / 3) << "\n";
    }
    const std::pair<double, double> screens[] = {
        {390, 844}, {844, 390}, {717, 768}, {1440, 900}
    };
    for (auto [w, h] : screens) {
        tcad_viewport_env_t env{};
        env.width_px = w; env.height_px = h; env.dpi_x = 160; env.dpi_y = 160; env.font_scale = 1.0;
        tcad_hud_query_t q{}; q.state = 2; q.selection_count = 1; q.primary_topo_kind = 4;
        tcad_hud_layout_t out{};
        if (tcad_solve_hud_layout(&env, &q, &out) != 0 || !out.invariants_valid) {
            std::cerr << "[SMOKE FAIL] HUD LayoutSolver invalid on " << w << "x" << h << "\n";
            return 3;
        }
        std::cout << "[SMOKE] HUD " << static_cast<int>(w) << "x" << static_cast<int>(h)
                  << " canvas=" << std::setprecision(1) << (out.unobstructed_canvas_ratio * 100.0)
                  << "% target=" << out.worst_target_mm << "mm invariants=OK\n";
    }
    std::cout << "NATIVE-GL APP SMOKE TEST PASSED.\n";
    return 0;
}

int run_gpu_test() {
    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        std::cerr << "[GPU FAIL] SDL_Init: " << SDL_GetError() << "\n";
        return 10;
    }
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_Window* win = SDL_CreateWindow("TactileCAD GPU Test", 0, 0, 320, 240, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
    if (!win) {
        std::cerr << "[GPU FAIL] SDL_CreateWindow: " << SDL_GetError() << "\n";
        SDL_Quit();
        return 11;
    }
    SDL_GLContext ctx = SDL_GL_CreateContext(win);
    if (!ctx) {
        std::cerr << "[GPU FAIL] SDL_GL_CreateContext: " << SDL_GetError() << "\n";
        SDL_DestroyWindow(win); SDL_Quit();
        return 12;
    }
    glewExperimental = GL_TRUE;
    if (glewInit() != GLEW_OK) {
        std::cerr << "[GPU FAIL] glewInit failed\n";
        SDL_GL_DeleteContext(ctx); SDL_DestroyWindow(win); SDL_Quit();
        return 13;
    }
    while (glGetError() != GL_NO_ERROR) {}

    // 1. Compile and link all 4 GLSL 330 Core shaders on the live GPU
    GLuint prog_pbr  = link_program(kPbrVert, kPbrFrag);
    GLuint prog_edge = link_program(kEdgeVert, kEdgeFrag);
    GLuint prog_pick = link_program(kPickVert, kPickFrag);
    GLuint prog_hud  = link_program(kHudVert, kHudFrag);

    // 2. Build real SensorHousing_MVP B-Rep and upload VAO/VBO/EBO
    auto doc = make_preset(0);
    auto built = build_project(doc, 0.02);
    GLuint vao = 0, vbo = 0, ebo = 0;
    glGenVertexArrays(1, &vao); glGenBuffers(1, &vbo); glGenBuffers(1, &ebo);
    glBindVertexArray(vao);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(built.mesh.vertices.size() * sizeof(GpuVertex)), built.mesh.vertices.data(), GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ebo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(built.mesh.triangle_indices.size() * sizeof(uint32_t)), built.mesh.triangle_indices.data(), GL_STATIC_DRAW);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(GpuVertex), reinterpret_cast<void*>(offsetof(GpuVertex, position)));
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(GpuVertex), reinterpret_cast<void*>(offsetof(GpuVertex, normal)));
    glEnableVertexAttribArray(1);
    glVertexAttribIPointer(2, 1, GL_UNSIGNED_INT, sizeof(GpuVertex), reinterpret_cast<void*>(offsetof(GpuVertex, pick_id)));
    glEnableVertexAttribArray(2);

    // 3. Offscreen GL_R32UI Pick-ID FBO render + glReadPixels + tcad_resolve_pick_patch
    const int W = 320, H = 240;
    GLuint fbo = 0, ptex = 0, rbo = 0;
    glGenFramebuffers(1, &fbo); glGenTextures(1, &ptex); glGenRenderbuffers(1, &rbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glBindTexture(GL_TEXTURE_2D, ptex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R32UI, W, H, 0, GL_RED_INTEGER, GL_UNSIGNED_INT, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, ptex, 0);
    glBindRenderbuffer(GL_RENDERBUFFER, rbo);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, W, H);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, rbo);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        std::cerr << "[GPU FAIL] Pick FBO incomplete\n";
        return 14;
    }

    glDrawBuffer(GL_COLOR_ATTACHMENT0);
    glReadBuffer(GL_COLOR_ATTACHMENT0);
    glViewport(0, 0, W, H);
    const GLuint zero = 0;
    glClearBufferuiv(GL_COLOR, 0, &zero);
    glClearDepth(1.0);
    glClear(GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    Vec3 target{40.0, 25.0, 9.0};
    Vec3 eye{40.0 + 110.0 * std::cos(0.52) * std::cos(0.72),
             25.0 + 110.0 * std::cos(0.52) * std::sin(0.72),
             9.0 + 110.0 * std::sin(0.52)};
    Mat4f vp = mat4_mul(perspective_gl(0.75f, static_cast<float>(W) / H, 0.5f, 1500.f),
                        look_at_gl(eye, target, Vec3{0.0, 0.0, 1.0}));
    glUseProgram(prog_pick);
    glUniformMatrix4fv(glGetUniformLocation(prog_pick, "uViewProj"), 1, GL_FALSE, vp.m);
    glBindVertexArray(vao);
    glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(built.mesh.triangle_indices.size()), GL_UNSIGNED_INT, nullptr);
    glFinish();

    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    std::vector<uint32_t> full(W * H, 0);
    glReadPixels(0, 0, W, H, GL_RED_INTEGER, GL_UNSIGNED_INT, full.data());
    int min_x = W, max_x = -1, min_y = H, max_y = -1;
    uint32_t full_nz = 0;
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            if (full[y * W + x] != 0) {
                ++full_nz;
                min_x = std::min(min_x, x); max_x = std::max(max_x, x);
                min_y = std::min(min_y, y); max_y = std::max(max_y, y);
            }
        }
    }
    constexpr int kPatch = 25;
    const int cx = (full_nz > 0) ? (min_x + max_x) / 2 : W / 2;
    const int cy = (full_nz > 0) ? (min_y + max_y) / 2 : H / 2;
    std::vector<uint32_t> patch(kPatch * kPatch, 0);
    glReadPixels(std::clamp(cx - kPatch / 2, 0, W - kPatch),
                 std::clamp(cy - kPatch / 2, 0, H - kPatch),
                 kPatch, kPatch, GL_RED_INTEGER, GL_UNSIGNED_INT, patch.data());
    const uint32_t resolved = tcad_resolve_pick_patch(patch.data(), kPatch, kPatch, 12.0f);
    std::cout << "[GPU FBO] nonzero_pixels=" << full_nz
              << " bbox=(" << min_x << "," << min_y << ")..(" << max_x << "," << max_y << ")"
              << " center_px=(" << cx << "," << cy << ")\n";

    // 4. Verify PBR shader draw executes cleanly with zero GL errors
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glUseProgram(prog_pbr);
    glUniformMatrix4fv(glGetUniformLocation(prog_pbr, "uViewProj"), 1, GL_FALSE, vp.m);
    glUniform3f(glGetUniformLocation(prog_pbr, "uEyePos"), static_cast<float>(eye.x), static_cast<float>(eye.y), static_cast<float>(eye.z));
    glUniform1ui(glGetUniformLocation(prog_pbr, "uSelectedPickId"), resolved);
    glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(built.mesh.triangle_indices.size()), GL_UNSIGNED_INT, nullptr);

    const GLenum err = glGetError();
    const char* renderer = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
    glDeleteProgram(prog_pbr); glDeleteProgram(prog_edge); glDeleteProgram(prog_pick); glDeleteProgram(prog_hud);
    glDeleteFramebuffers(1, &fbo); glDeleteTextures(1, &ptex); glDeleteRenderbuffers(1, &rbo);
    glDeleteVertexArrays(1, &vao); glDeleteBuffers(1, &vbo); glDeleteBuffers(1, &ebo);
    SDL_GL_DeleteContext(ctx); SDL_DestroyWindow(win); SDL_Quit();

    if (err != GL_NO_ERROR || resolved == 0) {
        std::cerr << "[GPU FAIL] glGetError=" << err << " resolved_pick_id=" << resolved << "\n";
        return 15;
    }
    std::cout << "[GPU PASS] OpenGL 3.3 Core (" << (renderer ? renderer : "unknown")
              << "): 4 GLSL shaders linked, GL_R32UI Pick-ID readback=0x"
              << std::hex << resolved << std::dec << " (kind=" << (resolved >> 28)
              << ", id=" << (resolved & 0x0FFFFFFFu) << "), glGetError=0\n";
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    try {
        std::string load_path;
        for (int i = 1; i < argc; ++i) {
            if (std::string(argv[i]) == "--smoke-test") return run_smoke_test();
            if (std::string(argv[i]) == "--gpu-test") return run_gpu_test();
            load_path = argv[i];
        }

        if (SDL_Init(SDL_INIT_VIDEO) != 0) {
            throw std::runtime_error(std::string("SDL_Init failed: ") + SDL_GetError());
        }
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
        SDL_GL_SetAttribute(SDL_GL_MULTISAMPLEBUFFERS, 1);
        SDL_GL_SetAttribute(SDL_GL_MULTISAMPLESAMPLES, 4);

        int win_w = 1280, win_h = 800;
        SDL_Window* win = SDL_CreateWindow(
            "TactileCAD - Native OpenGL 3.3 + C++20 B-Rep Core",
            SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, win_w, win_h,
            SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI
        );
        if (!win) throw std::runtime_error(std::string("SDL_CreateWindow failed: ") + SDL_GetError());

        SDL_GLContext ctx = SDL_GL_CreateContext(win);
        if (!ctx) throw std::runtime_error(std::string("SDL_GL_CreateContext failed: ") + SDL_GetError());
        SDL_GL_SetSwapInterval(1);

        glewExperimental = GL_TRUE;
        if (glewInit() != GLEW_OK) throw std::runtime_error("GLEW init failed");

        GLuint prog_pbr  = link_program(kPbrVert, kPbrFrag);
        GLuint prog_edge = link_program(kEdgeVert, kEdgeFrag);
        GLuint prog_pick = link_program(kPickVert, kPickFrag);
        GLuint prog_hud  = link_program(kHudVert, kHudFrag);

        // Build metric grid lines on Z=0
        std::vector<float> grid_verts;
        for (int i = -120; i <= 120; i += 10) {
            grid_verts.insert(grid_verts.end(), {static_cast<float>(i), -120.f, -0.05f, static_cast<float>(i), 120.f, -0.05f});
            grid_verts.insert(grid_verts.end(), {-120.f, static_cast<float>(i), -0.05f, 120.f, static_cast<float>(i), -0.05f});
        }
        GLuint grid_vao = 0, grid_vbo = 0;
        glGenVertexArrays(1, &grid_vao);
        glGenBuffers(1, &grid_vbo);
        glBindVertexArray(grid_vao);
        glBindBuffer(GL_ARRAY_BUFFER, grid_vbo);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(grid_verts.size() * sizeof(float)), grid_verts.data(), GL_STATIC_DRAW);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float), nullptr);
        glEnableVertexAttribArray(0);

        GLuint mesh_vao = 0, mesh_vbo = 0, mesh_ebo = 0;
        GLuint edge_vao = 0, edge_vbo = 0;
        GLuint hud_vao = 0, hud_vbo = 0;
        glGenVertexArrays(1, &mesh_vao); glGenBuffers(1, &mesh_vbo); glGenBuffers(1, &mesh_ebo);
        glGenVertexArrays(1, &edge_vao); glGenBuffers(1, &edge_vbo);
        glGenVertexArrays(1, &hud_vao);  glGenBuffers(1, &hud_vbo);

        // Offscreen R32UI GPU Pick FBO
        GLuint pick_fbo = 0, pick_tex = 0, pick_depth = 0;
        int pick_w = 0, pick_h = 0;
        auto resize_pick_fbo = [&](int w, int h) {
            if (w == pick_w && h == pick_h) return;
            pick_w = std::max(1, w); pick_h = std::max(1, h);
            if (!pick_fbo) {
                glGenFramebuffers(1, &pick_fbo);
                glGenTextures(1, &pick_tex);
                glGenRenderbuffers(1, &pick_depth);
            }
            glBindFramebuffer(GL_FRAMEBUFFER, pick_fbo);
            glBindTexture(GL_TEXTURE_2D, pick_tex);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_R32UI, pick_w, pick_h, 0, GL_RED_INTEGER, GL_UNSIGNED_INT, nullptr);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, pick_tex, 0);
            glBindRenderbuffer(GL_RENDERBUFFER, pick_depth);
            glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, pick_w, pick_h);
            glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, pick_depth);
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
        };

        ProjectDocument doc = make_preset(0);
        if (!load_path.empty()) {
            std::ifstream ifs(load_path, std::ios::binary);
            std::ostringstream oss; oss << ifs.rdbuf();
            doc = deserialize_project_tcad(oss.str());
        }
        ProjectBuildResult built;
        GLsizei index_count = 0, edge_vert_count = 0;
        Vec3 target{40.0, 25.0, 9.0};

        auto rebuild_and_upload = [&]() {
            built = build_project(doc, 0.02);
            glBindVertexArray(mesh_vao);
            glBindBuffer(GL_ARRAY_BUFFER, mesh_vbo);
            glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(built.mesh.vertices.size() * sizeof(GpuVertex)),
                         built.mesh.vertices.data(), GL_DYNAMIC_DRAW);
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, mesh_ebo);
            glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(built.mesh.triangle_indices.size() * sizeof(uint32_t)),
                         built.mesh.triangle_indices.data(), GL_DYNAMIC_DRAW);
            glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(GpuVertex), reinterpret_cast<void*>(offsetof(GpuVertex, position)));
            glEnableVertexAttribArray(0);
            glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(GpuVertex), reinterpret_cast<void*>(offsetof(GpuVertex, normal)));
            glEnableVertexAttribArray(1);
            glVertexAttribIPointer(2, 1, GL_UNSIGNED_INT, sizeof(GpuVertex), reinterpret_cast<void*>(offsetof(GpuVertex, pick_id)));
            glEnableVertexAttribArray(2);
            index_count = static_cast<GLsizei>(built.mesh.triangle_indices.size());

            std::vector<float> ev;
            ev.reserve(built.mesh.edge_line_vertices.size() * 3);
            for (const auto& e : built.mesh.edge_line_vertices) {
                ev.push_back(e.position[0]); ev.push_back(e.position[1]); ev.push_back(e.position[2]);
            }
            glBindVertexArray(edge_vao);
            glBindBuffer(GL_ARRAY_BUFFER, edge_vbo);
            glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(ev.size() * sizeof(float)), ev.data(), GL_DYNAMIC_DRAW);
            glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float), nullptr);
            glEnableVertexAttribArray(0);
            edge_vert_count = static_cast<GLsizei>(built.mesh.edge_line_vertices.size());

            std::ostringstream title;
            title << "TactileCAD | " << doc.name << " | Vol=" << std::fixed << std::setprecision(1)
                  << built.mesh_volume_mm3 << " mm^3 | [1/2/3] Presets [Up/Dn] Push/Pull [S] Export STEP/3MF";
            SDL_SetWindowTitle(win, title.str().c_str());
        };
        rebuild_and_upload();

        double yaw = 0.72, pitch = 0.52, dist = 125.0;
        bool dragging = false;
        int last_x = 0, last_y = 0;
        uint32_t selected_pick_id = 0;
        bool running = true;

        auto draw_hud_rect = [&](const tcad_rect_t& r, float cr, float cg, float cb, float ca, int sw, int sh) {
            float verts[12] = {
                static_cast<float>(r.x), static_cast<float>(r.y),
                static_cast<float>(r.x + r.w), static_cast<float>(r.y),
                static_cast<float>(r.x + r.w), static_cast<float>(r.y + r.h),
                static_cast<float>(r.x), static_cast<float>(r.y),
                static_cast<float>(r.x + r.w), static_cast<float>(r.y + r.h),
                static_cast<float>(r.x), static_cast<float>(r.y + r.h)
            };
            glUseProgram(prog_hud);
            glUniform2f(glGetUniformLocation(prog_hud, "uScreenSize"), static_cast<float>(sw), static_cast<float>(sh));
            glUniform4f(glGetUniformLocation(prog_hud, "uColor"), cr, cg, cb, ca);
            glBindVertexArray(hud_vao);
            glBindBuffer(GL_ARRAY_BUFFER, hud_vbo);
            glBufferData(GL_ARRAY_BUFFER, sizeof(verts), verts, GL_STREAM_DRAW);
            glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), nullptr);
            glEnableVertexAttribArray(0);
            glDrawArrays(GL_TRIANGLES, 0, 6);
        };

        while (running) {
            SDL_Event e;
            while (SDL_PollEvent(&e)) {
                if (e.type == SDL_QUIT) running = false;
                else if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_LEFT) {
                    dragging = true; last_x = e.button.x; last_y = e.button.y;
                } else if (e.type == SDL_MOUSEBUTTONUP && e.button.button == SDL_BUTTON_LEFT) {
                    dragging = false;
                } else if (e.type == SDL_MOUSEMOTION && dragging) {
                    yaw   -= (e.motion.x - last_x) * 0.008;
                    pitch = std::clamp(pitch + (e.motion.y - last_y) * 0.008, -1.45, 1.45);
                    last_x = e.motion.x; last_y = e.motion.y;
                } else if (e.type == SDL_MOUSEWHEEL) {
                    dist = std::clamp(dist * (e.wheel.y > 0 ? 0.9 : 1.1), 25.0, 450.0);
                } else if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_RIGHT) {
                    // GPU Pick-ID readback through tcad_resolve_pick_patch
                    int dw = 0, dh = 0;
                    SDL_GL_GetDrawableSize(win, &dw, &dh);
                    resize_pick_fbo(dw, dh);
                    Vec3 eye{target.x + dist * std::cos(pitch) * std::cos(yaw),
                             target.y + dist * std::cos(pitch) * std::sin(yaw),
                             target.z + dist * std::sin(pitch)};
                    Mat4f vp = mat4_mul(perspective_gl(0.75f, static_cast<float>(dw) / std::max(1, dh), 0.5f, 1500.f),
                                        look_at_gl(eye, target, Vec3{0.0, 0.0, 1.0}));
                    glBindFramebuffer(GL_FRAMEBUFFER, pick_fbo);
                    glViewport(0, 0, dw, dh);
                    const GLuint zero = 0;
                    glClearBufferuiv(GL_COLOR, 0, &zero);
                    glClear(GL_DEPTH_BUFFER_BIT);
                    glEnable(GL_DEPTH_TEST);
                    glUseProgram(prog_pick);
                    glUniformMatrix4fv(glGetUniformLocation(prog_pick, "uViewProj"), 1, GL_FALSE, vp.m);
                    glBindVertexArray(mesh_vao);
                    glDrawElements(GL_TRIANGLES, index_count, GL_UNSIGNED_INT, nullptr);
                    constexpr int kPatch = 25;
                    const int px = std::clamp(e.button.x - kPatch / 2, 0, std::max(0, dw - kPatch));
                    const int py = std::clamp(dh - 1 - e.button.y - kPatch / 2, 0, std::max(0, dh - kPatch));
                    std::vector<uint32_t> patch(kPatch * kPatch, 0);
                    glReadPixels(px, py, kPatch, kPatch, GL_RED_INTEGER, GL_UNSIGNED_INT, patch.data());
                    glBindFramebuffer(GL_FRAMEBUFFER, 0);
                    selected_pick_id = tcad_resolve_pick_patch(patch.data(), kPatch, kPatch, 12.0f);
                } else if (e.type == SDL_KEYDOWN) {
                    const auto sym = e.key.keysym.sym;
                    if (sym == SDLK_ESCAPE) running = false;
                    else if (sym == SDLK_1) { doc = make_preset(0); target = {40, 25, 9}; rebuild_and_upload(); }
                    else if (sym == SDLK_2) { doc = make_preset(1); target = {0, 0, 11}; rebuild_and_upload(); }
                    else if (sym == SDLK_3) { doc = make_preset(2); target = {30, 20, 10}; rebuild_and_upload(); }
                    else if (sym == SDLK_UP && !doc.features.empty()) {
                        doc.features[0].height_or_depth = std::min(80.0, doc.features[0].height_or_depth + 2.0);
                        rebuild_and_upload();
                    } else if (sym == SDLK_DOWN && !doc.features.empty()) {
                        doc.features[0].height_or_depth = std::max(6.0, doc.features[0].height_or_depth - 2.0);
                        rebuild_and_upload();
                    } else if (sym == SDLK_s) {
                        const std::string step = export_step_ap242_full(built.solid, doc.name);
                        std::ofstream(doc.name + ".step", std::ios::binary) << step;
                        const auto tmf = export_3mf_bytes(built.mesh, doc.name);
                        std::ofstream(doc.name + ".3mf", std::ios::binary).write(reinterpret_cast<const char*>(tmf.data()), static_cast<std::streamsize>(tmf.size()));
                        std::cout << "Exported " << doc.name << ".step and " << doc.name << ".3mf\n";
                    }
                }
            }

            int dw = 0, dh = 0;
            SDL_GL_GetDrawableSize(win, &dw, &dh);
            glViewport(0, 0, dw, dh);
            glClearColor(0.95f, 0.96f, 0.97f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            glEnable(GL_DEPTH_TEST);

            Vec3 eye{target.x + dist * std::cos(pitch) * std::cos(yaw),
                     target.y + dist * std::cos(pitch) * std::sin(yaw),
                     target.z + dist * std::sin(pitch)};
            Mat4f vp = mat4_mul(perspective_gl(0.75f, static_cast<float>(dw) / std::max(1, dh), 0.5f, 1500.f),
                                look_at_gl(eye, target, Vec3{0.0, 0.0, 1.0}));

            // Metric Grid
            glUseProgram(prog_edge);
            glUniformMatrix4fv(glGetUniformLocation(prog_edge, "uViewProj"), 1, GL_FALSE, vp.m);
            glUniform4f(glGetUniformLocation(prog_edge, "uColor"), 0.80f, 0.83f, 0.87f, 1.0f);
            glBindVertexArray(grid_vao);
            glDrawArrays(GL_LINES, 0, static_cast<GLsizei>(grid_verts.size() / 3));

            // Studio PBR Solid
            glUseProgram(prog_pbr);
            glUniformMatrix4fv(glGetUniformLocation(prog_pbr, "uViewProj"), 1, GL_FALSE, vp.m);
            glUniform3f(glGetUniformLocation(prog_pbr, "uEyePos"), static_cast<float>(eye.x), static_cast<float>(eye.y), static_cast<float>(eye.z));
            glUniform1ui(glGetUniformLocation(prog_pbr, "uSelectedPickId"), selected_pick_id);
            glBindVertexArray(mesh_vao);
            glDrawElements(GL_TRIANGLES, index_count, GL_UNSIGNED_INT, nullptr);

            // Analytical B-Rep Edges
            glUseProgram(prog_edge);
            glUniformMatrix4fv(glGetUniformLocation(prog_edge, "uViewProj"), 1, GL_FALSE, vp.m);
            glUniform4f(glGetUniformLocation(prog_edge, "uColor"), 0.12f, 0.16f, 0.22f, 1.0f);
            glBindVertexArray(edge_vao);
            glDrawArrays(GL_LINES, 0, edge_vert_count);

            // Responsive HUD rectangles driven by canonical C99 tcad_solve_hud_layout()
            tcad_viewport_env_t env{};
            env.width_px = dw; env.height_px = dh; env.dpi_x = 120; env.dpi_y = 120; env.font_scale = 1.0;
            tcad_hud_query_t q{};
            q.state = selected_pick_id ? 2 : 0;
            q.selection_count = selected_pick_id ? 1 : 0;
            q.primary_topo_kind = selected_pick_id ? 4 : 0;
            tcad_hud_layout_t hud{};
            if (tcad_solve_hud_layout(&env, &q, &hud) == 0) {
                glDisable(GL_DEPTH_TEST);
                glEnable(GL_BLEND);
                glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
                if (hud.top_bar_visible) draw_hud_rect(hud.top_bar, 0.10f, 0.15f, 0.22f, 0.78f, dw, dh);
                if (hud.context_bar_visible) draw_hud_rect(hud.context_bar, 0.10f, 0.35f, 0.62f, 0.85f, dw, dh);
                if (hud.dimension_pill_visible) draw_hud_rect(hud.dimension_pill, 0.08f, 0.48f, 0.42f, 0.88f, dw, dh);
                glDisable(GL_BLEND);
            }

            SDL_GL_SwapWindow(win);
        }

        SDL_GL_DeleteContext(ctx);
        SDL_DestroyWindow(win);
        SDL_Quit();
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "ERROR: " << ex.what() << "\n";
        return 1;
    }
}
