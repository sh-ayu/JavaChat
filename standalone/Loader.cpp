#include "NativeHooks.h"
#include "core/ChatConfig.h"
#include <windows.h>
#include <filesystem>
#include <fstream>
#include "Trace.h"
#include <stdexcept>
#include <string>
#include <vector>

namespace standalone {
namespace fs = std::filesystem;
std::string hud(javachat::ChatConfig const&);
std::string chat(javachat::ChatConfig const&);

constexpr char kPackUuid[] = "caa83a1f-a899-4a9f-9ce5-8aac631106ba";

// Keep manifest version fixed at [0, 1, 0] so Minecraft never auto-deactivates the pack across DLL updates.
constexpr char manifest[] = R"({
 "format_version":2,
 "header":{"name":"JavaChat Standalone","description":"Windows chat HUD. Disable this pack to restore vanilla chat.",
 "uuid":"caa83a1f-a899-4a9f-9ce5-8aac631106ba","version":[0,1,0],"min_engine_version":[1,26,60]},
 "modules":[{"type":"resources","uuid":"460e29ae-e222-481e-bcf8-e49d6c6abe64","version":[0,1,0]}]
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
    if (fs::file_size(path)>262144) throw std::runtime_error("oversize");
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

// Extract top-level JSON object strings `{...}` from a JSON array `[...]`, preserving untouched packs verbatim.
bool parseTopLevelObjects(std::string const& json, std::vector<std::string>& objects) {
    size_t i = 0;
    auto skipWs = [&]() {
        while (i < json.size() && (json[i] == ' ' || json[i] == '\t' || json[i] == '\r' || json[i] == '\n')) ++i;
    };
    skipWs();
    if (i >= json.size() || json[i] != '[') return false;
    ++i;
    skipWs();
    if (i < json.size() && json[i] == ']') return true;

    while (i < json.size()) {
        skipWs();
        if (i >= json.size() || json[i] != '{') return false;
        size_t const start = i;
        int          depth = 0;
        bool         inStr = false;
        bool         esc   = false;
        for (; i < json.size(); ++i) {
            char const ch = json[i];
            if (inStr) {
                if (esc) esc = false;
                else if (ch == '\\') esc = true;
                else if (ch == '"') inStr = false;
            } else {
                if (ch == '"') inStr = true;
                else if (ch == '{') ++depth;
                else if (ch == '}') {
                    if (--depth == 0) {
                        ++i;
                        break;
                    }
                }
            }
        }
        if (depth != 0) return false;
        objects.push_back(json.substr(start, i - start));
        skipWs();
        if (i < json.size() && json[i] == ',') {
            ++i;
            continue;
        }
        if (i < json.size() && json[i] == ']') return true;
        return false;
    }
    return false;
}

// Automatically register (at top priority) or unregister JavaChatStandalone in each user's global_resource_packs.json
// so the player does not need to activate the pack manually in Global Resources.
int syncGlobalResourcePacks(fs::path const& root, bool enable) noexcept {
    int updated = 0;
    try {
        auto usersDir = root / L"Minecraft Bedrock" / L"Users";
        if (!fs::is_directory(usersDir)) return 0;
        std::string const selfEntry =
            std::string(R"({"pack_id":")") + kPackUuid + R"(","version":[0,1,0]})";

        for (auto const& entry : fs::directory_iterator(usersDir)) {
            if (!entry.is_directory()) continue;
            auto fname = entry.path().filename().wstring();
            if (_wcsicmp(fname.c_str(), L"Shared") == 0) continue;

            auto mcpeDir = entry.path() / L"games" / L"com.mojang" / L"minecraftpe";
            if (!fs::is_directory(mcpeDir)) continue;

            auto grpFile = mcpeDir / L"global_resource_packs.json";
            std::vector<std::string> objs;
            if (fs::is_regular_file(grpFile)) {
                if (!parseTopLevelObjects(read(grpFile), objs)) continue; // Leave malformed user JSON untouched
            } else if (!enable) {
                continue;
            }

            std::vector<std::string> filtered;
            filtered.reserve(objs.size() + 1);
            if (enable) filtered.push_back(selfEntry);
            for (auto const& o : objs) {
                if (o.find(kPackUuid) != std::string::npos) continue;
                filtered.push_back(o);
            }

            std::string out = "[";
            for (size_t idx = 0; idx < filtered.size(); ++idx) {
                if (idx > 0) out += ",";
                out += "\n  ";
                out += filtered[idx];
            }
            if (!filtered.empty()) out += "\n";
            out += "]\n";

            write(grpFile, out);
            ++updated;
        }
    } catch (...) {
    }
    return updated;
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
                             read(pack/L"manifest.json").find(kPackUuid) == std::string::npos))
        return "Existing unrelated pack or modified manifest. No changes.";
    fs::create_directories(pack/L"ui");
    write(pack/L"ui/hud_screen.json",hud(cfg));
    write(pack/L"ui/chat_screen.json",chat(cfg));
    write(pack/L"manifest.json",manifest);
    int const syncedUsers = syncGlobalResourcePacks(root, cfg.enabled);
    if (!cfg.enabled) return "Disabled";
    auto hooks = installNativeHooks(cfg);
    return "Ready. Auto-activated pack for " + std::to_string(syncedUsers) + " profile(s). [" + hooks.summary + "]";
}

DWORD WINAPI run(void* self) noexcept {
    try {
        auto exe = modulePath(nullptr);
        auto mod = modulePath(static_cast<HMODULE>(self)).parent_path();
        if (_wcsicmp(exe.filename().c_str(),L"Minecraft.Windows.exe") ||
            !fs::equivalent(mod.parent_path(),exe.parent_path()/L"mods")) return 0;
        std::ofstream log;
        std::error_code ec;
        if (fs::exists(mod/L"trace.enabled",ec)) {
            log.open(mod/("trace-"+std::to_string(GetCurrentProcessId())+".log"),std::ios::app);
            if (log) {
                log << "us thread event a b c\n";
                trace::start=trace::Clock::now();
                trace::enabled=true;
                trace::record("start",GetCurrentProcessId());
            }
        }
        std::string status;
        try { status = prepare(mod,exe); }
        catch (...) { status = "Failed to generate UI. Check config and folder permissions."; }
        std::ofstream(mod/L"standalone.log") << status << '\n';
        if (trace::enabled) trace::collect(log);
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
