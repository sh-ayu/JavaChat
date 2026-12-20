// Android 1.26.70 ARM64 ABI and offsets adapted from QYCottage/BedrockTools
// (MIT, Copyright (c) 2026 RadiantByte). See THIRD_PARTY_NOTICES.md.
#include "Signatures.hpp"
#include "Drain.hpp"
#include "Target.hpp"
#include "HudLifecycle.hpp"
#include "WorldQueue.hpp"
#include <nlohmann/json.hpp>
#include <cmath>
#include "core/ChatHistory.h"
#include <pl/Mod.hpp>
#include <pl/memory/Hook.hpp>
#include <android/log.h>
#include <atomic>
#include <chrono>
#include <mutex>
#include <thread>
#include <fstream>

namespace javachat::android {
namespace {
using Id = SignatureId;
struct Area { float left, right, top, bottom; };
struct Color { float r,g,b,a; };
struct Measure { float scale, padding; bool shadow, codes, hideHyphen; };
struct Caret { int position; bool visible; };
using Screen = void* (*)(void*,void*,void*,void*,void*,void*,void*,void*);
Screen openOriginal{}, closeOriginal{};
void (*addOriginal)(void*,void*,int){};
using DebugText = void (*)(void*,Area const&,std::string&&,Color const&,float,
                            uint8_t,Measure const&,Caret const&);
void (*finishOriginal)(void*){};
std::atomic_bool active{}, typing{};
std::atomic_uint inFlight{};
struct Guard {
    Guard() { ++inFlight; }
    ~Guard() { --inFlight; }
};
WorldQueue worlds;
std::uint64_t historyWorld{}; // guarded by historyLock
ChatHistory history;
ChatConfig config{};
std::mutex historyLock;
std::atomic_flag lifecycle = ATOMIC_FLAG_INIT;
struct Operation {
    bool acquired = !lifecycle.test_and_set();
    ~Operation() { if (acquired) lifecycle.clear(); }
};
static_assert(sizeof(std::string) == 24 && sizeof(void*) == 8);
constexpr size_t fullOffset = 0x70, filteredOffset = 0x88, filteredPresent = 0xa0;
bool supported(pl::mod::ModContext& ctx) {
    // <instance>/mods/JavaChat/config -> <instance>/metadata/profile.json
    auto root = ctx.configDir().parent_path().parent_path().parent_path();
    std::ifstream file(root / "metadata/profile.json");
    if (!file) return false;
    auto profile = nlohmann::json::parse(file, nullptr, false);
    return profile.is_object() && profile.contains("versionName") &&
           profile["versionName"] == MinecraftVersion;
}
double seconds() {
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}

// Gate UI passes on the local player's lifetime. Clear history on the UI
// thread so the level destructor never mutates the layout while drawing.
void (*tickOriginal)(void*){};
void (*levelOriginal)(void*){};
void tick(void* player) {
    Guard guard;
    if (active && player) worlds.enter();
    tickOriginal(player);
}
void leave(void* level) {
    Guard guard;
    if (active) worlds.leave();
    levelOriginal(level);
}

void add(void* gui, void* message, int filter) {
    Guard guard;
    auto const world = worlds.current();
    if (active && (world & 1) && message && reinterpret_cast<uintptr_t>(message) % alignof(std::string) == 0) {
        auto bytes = static_cast<unsigned char const*>(message);
        auto type = *reinterpret_cast<int const*>(bytes);
        if (type >= 1 && type <= 8 && bytes[filteredPresent] <= 1) {
            auto const& text = *reinterpret_cast<std::string const*>(bytes + (bytes[filteredPresent] ? filteredOffset : fullOffset));
            if (!text.empty() && text.size() <= 4096) {
                worlds.push(world, {text,seconds(),type});
            }
        }
    }
    addOriginal(gui,message,filter);
}

template<bool opening>
void* screen(void* a,void* b,void* c,void* d,void* e,void* f,void* g,void* h) {
    Guard guard;
    if (active) typing = opening;
    return (opening ? openOriginal : closeOriginal)(a,b,c,d,e,f,g,h);
}

void render(void* ctx, std::uint64_t world) {
    static std::deque<Pending> batch; // reused under historyLock
    if (!worlds.take(world, batch)) return;
    for (auto const& p : batch) history.pushMessage(p.text,p.time,config,p.type);
    batch.clear();
    auto now = seconds();
    if (!history.hasVisibleClosedMessages(now,config)) return;
    auto clip = reinterpret_cast<Area(*)(void*)>(resolve(Id::MinecraftUIRenderContextGetFullClippingRectangle))(ctx);
    float w = clip.right - clip.left, h = clip.bottom - clip.top;
    if (!(std::abs(clip.left) <= 16384 && std::abs(clip.top) <= 16384 &&
          w >= 160 && h >= 100 && w <= 16384 && h <= 16384)) return;
    auto drawText = reinterpret_cast<DebugText>(resolve(Id::MinecraftUIRenderContextDrawDebugText));
    auto fill = reinterpret_cast<void(*)(void*,Area const&,Color const&,float)>(
        resolve(Id::MinecraftUIRenderContextFillRectangle));
    auto flush = reinterpret_cast<void(*)(void*,float,std::optional<float>)>(
        resolve(Id::MinecraftUIRenderContextFlushText));
    auto view = history.buildView(w,h,false,now,config,
        [&](std::string_view s){return estimateTextWidth(s,config.fontScale);});
    if (world != worlds.current()) return;
    for (auto const& line : view.lines) {
        auto r = line.rect;
        Area box{r.x0+clip.left,r.x1+clip.left,r.y0+clip.top,r.y1+clip.top};
        fill(ctx,box,{0,0,0,1},line.bgAlpha);
        box.left += 2;
        drawText(ctx,box,std::string(line.text),{1,1,1,1},line.textAlpha,0,
                     {config.fontScale,0,config.textShadow,false,false},{0,false});
    }
    if (!view.lines.empty()) flush(ctx,0,std::nullopt);
}

void finish(void* ctx) {
    Guard guard;
    std::unique_lock renderLock(historyLock, std::try_to_lock);
    if (renderLock && active && ctx) {
        auto const world = worlds.current();
        if (historyWorld != world) {
            history.clear();
            historyWorld = world;
        }
        if ((world & 1) && !typing) render(ctx, world);
    }
    if (renderLock) renderLock.unlock();
    finishOriginal(ctx);
}

struct Hook { Id id; void* callback; void** original; bool installed{}; };
template<typename T> Hook binding(Id id,T fn,T& original) {
    return {id,reinterpret_cast<void*>(fn),reinterpret_cast<void**>(&original)};
}
Hook hooks[]{
    binding(Id::NormalTick,tick,tickOriginal),
    binding(Id::LevelDtor,leave,levelOriginal),
    binding(Id::ChatScreenOpen,screen<true>,openOriginal),
    binding(Id::ChatScreenDtor,screen<false>,closeOriginal),
    binding(Id::GuiDataAddMessage,add,addOriginal),
    binding(Id::MinecraftUIRenderContextFinish,finish,finishOriginal)
};

HudLifecycle hud;
bool stopImpl() {
    hud.reset();
    active = false;
    if (!drainHooks(hooks,inFlight,[](Hook& hook) {
        if (pl::memory::unhook(reinterpret_cast<void*>(resolve(hook.id)),hook.callback)) return true;
        __android_log_print(ANDROID_LOG_ERROR,"JavaChat","Cannot detach %s",signatureName(hook.id).data());
        return false;
    })) {
        __android_log_print(ANDROID_LOG_ERROR,"JavaChat","Shutdown incomplete; refusing unload");
        return false;
    }
    std::lock_guard lock(historyLock);
    history.clear();
    worlds.leave();
    typing = false;
    return true;
}
bool stop() {
    Operation op;
    return op.acquired && stopImpl();
}
} // namespace

class Mod {
    static bool prepare(pl::mod::ModContext& ctx) {
        if (!stopImpl()) return false;
        if (!supported(ctx)) {
            __android_log_print(ANDROID_LOG_ERROR,"JavaChat","Missing or unsupported profile; disable JavaChat and restart");
            return false;
        }
        auto result = loadConfigFile(ctx.configDir() / "config.json");
        if (result.readError || result.corrupted || !result.config.enabled) {
            __android_log_print(ANDROID_LOG_ERROR,"JavaChat","Disabled or invalid config; disable the mod in LeviLauncher");
            return false;
        }
        config = result.config;
        if (!resolveAll()) {
            for (size_t i=0;i<SignatureCount;++i) {
                auto id = static_cast<Id>(i);
                if (!resolve(id)) __android_log_print(ANDROID_LOG_ERROR,"JavaChat","Unresolved %s",signatureName(id).data());
            }
            return false;
        }
        for (auto& h : hooks) {
            if (pl::memory::hook(reinterpret_cast<void*>(resolve(h.id)),h.callback,h.original,
                                 pl::memory::HookPriority::Normal) != 0) {
                __android_log_print(ANDROID_LOG_ERROR,"JavaChat","Hook failed %s",signatureName(h.id).data());
                stopImpl();
                return false;
            }
            h.installed = true;
        }
        return true;
    }
public:
    static Mod& instance() { static Mod m; return m; }
    bool load(pl::mod::ModContext& ctx) {
        Operation op;
        return op.acquired && hud.load([&] { return prepare(ctx); });
    }
    bool enable(pl::mod::ModContext& ctx) {
        Operation op;
        return op.acquired && hud.enable([&] { return prepare(ctx); }, [] {
            active = true;
            __android_log_print(ANDROID_LOG_INFO,"JavaChat","HUD enabled");
        });
    }
    bool disable(pl::mod::ModContext&) { return stop(); }
    bool unload(pl::mod::ModContext&) { return stop(); }
};
} // namespace javachat::android
using JavaChatMod = javachat::android::Mod;
PL_REGISTER_MOD(JavaChatMod, JavaChatMod::instance())
