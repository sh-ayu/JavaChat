// Android 1.26.70 ARM64 ABI and offsets adapted from QYCottage/BedrockTools
// (MIT, Copyright (c) 2026 RadiantByte). See THIRD_PARTY_NOTICES.md.
#include "Signatures.hpp"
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
std::mutex queueLock;
struct Pending { std::string text; double time; int type; };
std::deque<Pending> pending;
ChatHistory history;
ChatConfig const config{};
double seconds() {
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}

// Gate UI passes on the local player's lifetime. Clear history on the UI
// thread so the level destructor never mutates the layout while drawing.
void (*tickOriginal)(void*){};
void (*levelOriginal)(void*){};
std::atomic_bool playing{}, resetHistory{};
void tick(void* player) {
    Guard guard;
    if (active && player) playing = true;
    tickOriginal(player);
}
void leave(void* level) {
    Guard guard;
    playing = false;
    resetHistory = true;
    levelOriginal(level);
}

void add(void* gui, void* message, int filter) {
    Guard guard;
    if (active && playing && message) {
        auto bytes = static_cast<unsigned char const*>(message);
        auto type = *reinterpret_cast<int const*>(bytes);
        if (type >= 1 && type <= 8 && bytes[0xa0] <= 1) {
            auto const& text = *reinterpret_cast<std::string const*>(bytes + (bytes[0xa0] ? 0x88 : 0x70));
            if (!text.empty() && text.size() <= 4096) {
                std::lock_guard lock(queueLock);
                if (pending.size() == 100) pending.pop_front();
                pending.push_back({text,seconds(),type});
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

void render(void* ctx) {
    {
        std::unique_lock lock(queueLock);
        if (!pending.empty()) {
            std::deque<Pending> batch;
            batch.swap(pending);
            lock.unlock();
            for (auto const& p : batch) history.pushMessage(p.text,p.time,config,p.type);
        }
    }
    auto now = seconds();
    if (!history.hasVisibleClosedMessages(now,config)) return;
    auto clip = reinterpret_cast<Area(*)(void*)>(resolve(Id::MinecraftUIRenderContextGetFullClippingRectangle))(ctx);
    if (!(clip.left == 0 && clip.top == 0 && clip.right >= 160 && clip.bottom >= 100 &&
          clip.right <= 16384 && clip.bottom <= 16384)) return;
    auto drawText = reinterpret_cast<DebugText>(resolve(Id::MinecraftUIRenderContextDrawDebugText));
    auto fill = reinterpret_cast<void(*)(void*,Area const&,Color const&,float)>(
        resolve(Id::MinecraftUIRenderContextFillRectangle));
    auto flush = reinterpret_cast<void(*)(void*,float,std::optional<float>)>(
        resolve(Id::MinecraftUIRenderContextFlushText));
    auto view = history.buildView(clip.right,clip.bottom,false,now,config,
        [&](std::string_view s){return estimateTextWidth(s,config.fontScale);});
    for (auto const& line : view.lines) {
        auto r = line.rect;
        Area box{r.x0,r.x1,r.y0,r.y1};
        fill(ctx,box,{0,0,0,1},line.bgAlpha);
        box.left += 2;
        drawText(ctx,box,std::string(line.text),{1,1,1,1},line.textAlpha,0,
                     {config.fontScale,0,true,false,false},{0,false});
    }
    if (!view.lines.empty()) flush(ctx,0,std::nullopt);
}

void finish(void* ctx) {
    Guard guard;
    if (active && ctx) {
        if (resetHistory.exchange(false)) {
            history.clear();
            std::lock_guard lock(queueLock);
            pending.clear();
        }
        if (playing && !typing) render(ctx);
    }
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

bool stop() {
    active = false;
    while (inFlight.load()) std::this_thread::yield();
    bool ok = true;
    for (auto& h : hooks) {
        if (!h.installed) continue;
        if (pl::memory::unhook(reinterpret_cast<void*>(resolve(h.id)),h.callback)) h.installed = false;
        else ok = false;
    }
    while (inFlight.load()) std::this_thread::yield();
    history.clear();
    pending.clear();
    playing = resetHistory = false;
    typing = false;
    return ok;
}
} // namespace

class Mod {
public:
    static Mod& instance() { static Mod m; return m; }
    bool load(pl::mod::ModContext&) { return true; }
    bool enable(pl::mod::ModContext& ctx) {
        if (active) return true;
        for (auto& h : hooks) if (h.installed) return false;
        auto path = ctx.configDir() / "enable-1.26.70.txt";
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(),ec);
        if (!std::filesystem::exists(path,ec)) std::ofstream(path) << "off\n";
        std::string value;
        std::ifstream(path) >> value;
        if (value != "on") {
            __android_log_print(ANDROID_LOG_INFO,"JavaChat","Disabled: %s",path.c_str());
            return true;
        }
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
                stop();
                return false;
            }
            h.installed = true;
        }
        active = true;
        __android_log_print(ANDROID_LOG_INFO,"JavaChat","HUD enabled");
        return true;
    }
    bool disable(pl::mod::ModContext&) { return stop(); }
    bool unload(pl::mod::ModContext&) { return stop(); }
};
} // namespace javachat::android
using JavaChatMod = javachat::android::Mod;
PL_REGISTER_MOD(JavaChatMod, JavaChatMod::instance())
