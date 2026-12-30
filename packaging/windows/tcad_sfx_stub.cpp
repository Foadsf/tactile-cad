// TactileCAD Portable Single-File Windows Self-Extracting Launcher (MIT / Apache-2.0)
// Appends a standard ZIP payload + 56-byte footer:
//   char     magic[8]   = "TCADSFX1"
//   uint64_t offset     = byte offset of ZIP payload from start of .exe
//   uint64_t size       = byte length of ZIP payload
//   char     tag[32]    = NUL-terminated version tag (e.g. "v0.6.0-win-x64")
// Extracts once into %LOCALAPPDATA%\TactileCAD\<tag>\ using Windows built-in tar.exe
// (fallback: PowerShell Expand-Archive), caches extraction, and launches TactileCAD.exe.

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define WIN32_LEAN_AND_MEAN

#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

#pragma pack(push, 1)
struct SfxFooter {
    char magic[8];
    uint64_t payload_offset;
    uint64_t payload_size;
    char tag[32];
};
#pragma pack(pop)

static_assert(sizeof(SfxFooter) == 56, "SfxFooter must be 56 bytes");

bool file_exists(const std::wstring& path) {
    DWORD attr = GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}

void ensure_dir(const std::wstring& path) {
    CreateDirectoryW(path.c_str(), nullptr);
}

bool run_hidden_wait(std::wstring cmdline) {
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> buf(cmdline.begin(), cmdline.end());
    buf.push_back(L'\0');
    if (!CreateProcessW(nullptr, buf.data(), nullptr, nullptr, FALSE,
                        CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        return false;
    }
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD exit_code = 1;
    GetExitCodeProcess(pi.hProcess, &exit_code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return exit_code == 0;
}

bool extract_payload_zip(const std::wstring& exe_path, const SfxFooter& footer,
                         const std::wstring& dest_dir) {
    HANDLE in_h = CreateFileW(exe_path.c_str(), GENERIC_READ, FILE_SHARE_READ,
                              nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (in_h == INVALID_HANDLE_VALUE) return false;

    LARGE_INTEGER pos{};
    pos.QuadPart = static_cast<LONGLONG>(footer.payload_offset);
    if (!SetFilePointerEx(in_h, pos, nullptr, FILE_BEGIN)) {
        CloseHandle(in_h);
        return false;
    }

    const std::wstring tmp_zip = dest_dir + L"\\_tcad_payload.zip";
    HANDLE out_h = CreateFileW(tmp_zip.c_str(), GENERIC_WRITE, 0, nullptr,
                               CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (out_h == INVALID_HANDLE_VALUE) {
        CloseHandle(in_h);
        return false;
    }

    std::vector<char> chunk(1024 * 1024);
    uint64_t remaining = footer.payload_size;
    bool ok = true;
    while (remaining > 0) {
        DWORD to_read = static_cast<DWORD>(remaining > chunk.size() ? chunk.size() : remaining);
        DWORD got = 0;
        if (!ReadFile(in_h, chunk.data(), to_read, &got, nullptr) || got == 0) {
            ok = false;
            break;
        }
        DWORD written = 0;
        if (!WriteFile(out_h, chunk.data(), got, &written, nullptr) || written != got) {
            ok = false;
            break;
        }
        remaining -= got;
    }
    CloseHandle(out_h);
    CloseHandle(in_h);
    if (!ok) {
        DeleteFileW(tmp_zip.c_str());
        return false;
    }

    // Prefer Windows 10/11 built-in bsdtar (fast, native ZIP support, zero console flash)
    wchar_t sysdir[MAX_PATH] = {0};
    GetSystemDirectoryW(sysdir, MAX_PATH);
    std::wstring tar_exe = std::wstring(sysdir) + L"\\tar.exe";
    bool extracted = false;
    if (file_exists(tar_exe)) {
        std::wstring cmd = L"\"" + tar_exe + L"\" -xf \"" + tmp_zip + L"\" -C \"" + dest_dir + L"\"";
        extracted = run_hidden_wait(cmd);
    }
    if (!extracted) {
        std::wstring ps_cmd =
            L"powershell.exe -NoProfile -NonInteractive -WindowStyle Hidden -Command "
            L"\"Expand-Archive -LiteralPath '" + tmp_zip + L"' -DestinationPath '" + dest_dir + L"' -Force\"";
        extracted = run_hidden_wait(ps_cmd);
    }
    DeleteFileW(tmp_zip.c_str());
    return extracted;
}

} // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR cmd_args, int) {
    wchar_t exe_buf[4096] = {0};
    DWORD exe_len = GetModuleFileNameW(nullptr, exe_buf, 4096);
    if (exe_len == 0) return 1;
    std::wstring exe_path(exe_buf, exe_len);

    // Read trailing 56-byte footer
    HANDLE fh = CreateFileW(exe_path.c_str(), GENERIC_READ, FILE_SHARE_READ,
                            nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (fh == INVALID_HANDLE_VALUE) return 2;

    LARGE_INTEGER fsize{};
    GetFileSizeEx(fh, &fsize);
    if (fsize.QuadPart < static_cast<LONGLONG>(sizeof(SfxFooter))) {
        CloseHandle(fh);
        MessageBoxW(nullptr, L"TactileCAD portable payload missing.", L"TactileCAD", MB_ICONERROR);
        return 3;
    }

    LARGE_INTEGER fpos{};
    fpos.QuadPart = fsize.QuadPart - static_cast<LONGLONG>(sizeof(SfxFooter));
    SetFilePointerEx(fh, fpos, nullptr, FILE_BEGIN);
    SfxFooter footer{};
    DWORD got = 0;
    ReadFile(fh, &footer, sizeof(footer), &got, nullptr);
    CloseHandle(fh);

    if (got != sizeof(footer) || std::memcmp(footer.magic, "TCADSFX1", 8) != 0) {
        MessageBoxW(nullptr, L"Invalid TactileCAD SFX package footer.", L"TactileCAD", MB_ICONERROR);
        return 4;
    }

    std::wstring tag_w;
    for (int i = 0; i < 32 && footer.tag[i] != '\0'; ++i) {
        char c = footer.tag[i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_') {
            tag_w.push_back(static_cast<wchar_t>(c));
        }
    }
    if (tag_w.empty()) tag_w = L"latest";

    wchar_t appdata[MAX_PATH] = {0};
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", appdata, MAX_PATH);
    std::wstring root_dir = (n > 0 && n < MAX_PATH) ? std::wstring(appdata) : L".";
    root_dir += L"\\TactileCAD";
    ensure_dir(root_dir);
    std::wstring dest_dir = root_dir + L"\\" + tag_w;
    ensure_dir(dest_dir);

    const std::wstring app_exe = dest_dir + L"\\TactileCAD.exe";
    const std::wstring ready_marker = dest_dir + L"\\.sfx_ready";
    if (!file_exists(ready_marker) || !file_exists(app_exe)) {
        if (!extract_payload_zip(exe_path, footer, dest_dir)) {
            MessageBoxW(nullptr,
                        L"Failed to extract TactileCAD portable runtime. Check free disk space in %LOCALAPPDATA%.",
                        L"TactileCAD", MB_ICONERROR);
            return 5;
        }
        HANDLE mh = CreateFileW(ready_marker.c_str(), GENERIC_WRITE, 0, nullptr,
                                CREATE_ALWAYS, FILE_ATTRIBUTE_HIDDEN, nullptr);
        if (mh != INVALID_HANDLE_VALUE) {
            DWORD w = 0;
            WriteFile(mh, footer.tag, static_cast<DWORD>(std::strlen(footer.tag)), &w, nullptr);
            CloseHandle(mh);
        }
    }

    std::wstring launch_cmd = L"\"" + app_exe + L"\"";
    if (cmd_args && cmd_args[0] != L'\0') {
        launch_cmd += L" ";
        launch_cmd += cmd_args;
    }

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> buf(launch_cmd.begin(), launch_cmd.end());
    buf.push_back(L'\0');
    if (!CreateProcessW(app_exe.c_str(), buf.data(), nullptr, nullptr, FALSE,
                        0, nullptr, dest_dir.c_str(), &si, &pi)) {
        MessageBoxW(nullptr, L"Failed to launch TactileCAD.exe.", L"TactileCAD", MB_ICONERROR);
        return 6;
    }
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return 0;
}
