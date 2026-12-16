#include "NativeHooks.h"
#include "core/ChatConfig.h"
#include <windows.h>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace standalone {
namespace fs = std::filesystem;
std::string hud(javachat::ChatConfig const&);
std::string chat(javachat::ChatConfig const&);
constexpr char manifest[] = R"({
 "format_version":2,
 "header":{"name":"JavaChat Standalone","description":"Windows chat HUD. Disable this pack to restore vanilla chat.",
 "uuid":"caa83a1f-a899-4a9f-9ce5-8aac631106ba","version":[0,2,0],"min_engine_version":[1,26,60]},
 "modules":[{"type":"resources","uuid":"460e29ae-e222-481e-bcf8-e49d6c6abe64","version":[0,2,0]}]
})";

fs::path modulePath(HMODULE module) {
    std::wstring name(32768,L'\0');
    DWORD n = GetModuleFileNameW(module,name.data(),static_cast<DWORD>(name.size()));
    if (!n || n >= name.size()) throw std::runtime_error("path");
    name.resize(n);
    return name;
}

bool supported(fs::path const& exe) {
    DWORD ignored{};
    DWORD size = GetFileVersionInfoSizeW(exe.c_str(),&ignored);
    if (!size) return false;
    std::vector<BYTE> raw(size);
    VS_FIXEDFILEINFO* v{};
    UINT len{};
    return GetFileVersionInfoW(exe.c_str(),0,size,raw.data()) &&
        VerQueryValueW(raw.data(),L"\\",reinterpret_cast<void**>(&v),&len) &&
        len >= sizeof(*v) && v->dwFileVersionMS == MAKELONG(26,1) &&
        (v->dwFileVersionLS == MAKELONG(5,60) || v->dwFileVersionLS == MAKELONG(3,70));
}

std::string read(fs::path const& path) {
    if (fs::file_size(path)>65536) throw std::runtime_error("oversize");
    std::ifstream f(path,std::ios::binary);
    if (!f) throw std::runtime_error("read");
    return {std::istreambuf_iterator<char>(f),{}};
}

void write(fs::path const& file,std::string const& data) {
    if (fs::exists(file) && read(file)==data) return;
    auto temp = file;
    temp += L".tmp";
    std::ofstream out(temp,std::ios::binary);
    out << data;
    out.close();
    if (!out || !MoveFileExW(temp.c_str(),file.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))
        throw std::runtime_error("write");
}

std::string prepare(fs::path const& mod,fs::path const& exe) {
    auto root = exe.parent_path();
    if (!supported(exe)) return "Unsupported game version. Expected 1.26.60.5 or 1.26.70.3";
    if (fs::exists(root/L"PreLoader.dll") || (mod.filename() != L"JavaChat" && fs::exists(root/L"mods/JavaChat/JavaChat.dll")))
        return "External preloader or JavaChat detected. Use a separate vanilla instance.";
    auto shared = root/L"Minecraft Bedrock/Users/Shared/games/com.mojang";
    if (!fs::is_directory(shared)) return "Missing isolated profile. Enable isolation and start the game once.";
    auto cfgPath = mod/L"standalone.json";
    javachat::ChatConfig cfg;
    if (!fs::exists(cfgPath)) {
        write(cfgPath,R"({"enabled":true,"width":320,"closedHeight":90,"openHeight":180,
 "leftOffset":2,"bottomOffset":40,"fontScale":1,"textShadow":true,"lineSpacing":0,
 "backgroundOpacity":0.5,"fadeDelaySec":9,"fadeDurationSec":1,"autoCloseOnSend":true})");
    }
    std::string warning;
    if (!javachat::parseConfigJson(read(cfgPath),cfg,&warning) || !warning.empty())
        return "Invalid standalone.json. Kept previous UI.";
    auto pack = shared/L"resource_packs/JavaChatStandalone";
    if (fs::exists(pack) && (!fs::is_regular_file(pack/L"manifest.json") ||
                             read(pack/L"manifest.json").find("caa83a1f-a899-4a9f-9ce5-8aac631106ba") == std::string::npos))
        return "Existing unrelated pack or modified manifest. No changes.";
    fs::create_directories(pack/L"ui");
    write(pack/L"ui/hud_screen.json",hud(cfg));
    write(pack/L"ui/chat_screen.json",chat(cfg));
    write(pack/L"manifest.json",manifest);
    if (!cfg.enabled) return "Disabled";
    auto hooks = installNativeHooks(cfg);
    return "Ready. Activate JavaChat Standalone in Global Resources. [" + hooks.summary + "]";
}

DWORD WINAPI run(void* self) noexcept {
    try {
        auto exe = modulePath(nullptr);
        auto mod = modulePath(static_cast<HMODULE>(self)).parent_path();
        if (_wcsicmp(exe.filename().c_str(),L"Minecraft.Windows.exe") ||
            !fs::equivalent(mod.parent_path(),exe.parent_path()/L"mods")) return 0;
        std::string status;
        try { status = prepare(mod,exe); }
        catch (...) { status = "Failed to generate UI. Check config and folder permissions."; }
        std::ofstream(mod/L"standalone.log") << status << '\n';
    } catch (...) { OutputDebugStringW(L"JavaChat Standalone: initialization failed"); }
    return 0;
}
}

// LeviLauncher's native loader retains the module for the process lifetime.
// Do not perform filesystem/version work or wait for a worker under loader lock.
BOOL WINAPI DllMain(HINSTANCE self,DWORD reason,LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(self);
        HANDLE thread = CreateThread(nullptr,0,standalone::run,self,0,nullptr);
        if (!thread) return FALSE;
        CloseHandle(thread);
    } else if (reason == DLL_PROCESS_DETACH) {
        standalone::uninstallNativeHooks();
    }
    return TRUE;
}
