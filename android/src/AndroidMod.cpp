// Android 1.26.70 ARM64 ABI and offsets adapted from QYCottage/BedrockTools
// (MIT, Copyright (c) 2026 RadiantByte). See THIRD_PARTY_NOTICES.md.
#include "Signatures.hpp"
#include "Drain.hpp"
#include "Target.hpp"
#include "HudLifecycle.hpp"
#include "Outbox.hpp"
#include "DeleteRepeat.hpp"
#include "ChatOverlay.hpp"
#include "PackPin.hpp"
#include <nlohmann/json.hpp>
#include <cmath>
#include "core/ChatHistory.h"
#include <pl/Input.hpp>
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
void (*addOriginal)(void*,void*,int){};
using DebugText = void (*)(void*,Area const&,std::string&&,Color const&,float,
                            uint8_t,Measure const&,Caret const&);
void (*viewOriginal)(void*,void*){};
std::atomic_bool active{};
HudGate gate;           // render thread
HistoryTouch touch;
DeleteRepeat deletion;
std::atomic_uint inFlight{};
struct Guard {
    Guard() { ++inFlight; }
    ~Guard() { --inFlight; }
};
WorldQueue worlds;
std::uint64_t historyWorld{}; // guarded by historyLock
ChatHistory confirmed;
Outbox outbox;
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
    if (active && player) {
        worlds.enter();
        auto world = worlds.current();
        // 1.26.71.1 ARM64 Player::mName, same layout as Neat Android.
        // Copy on the game thread only. Never retain the game-owned buffer.
        if (worlds.needsName(world) && reinterpret_cast<uintptr_t>(player) % alignof(std::string) == 0) {
            constexpr size_t nameOffset = 0xb40;
            auto const& name = *reinterpret_cast<std::string const*>(
                static_cast<std::byte const*>(player) + nameOffset);
            auto address = reinterpret_cast<uintptr_t>(name.data());
            if (name.size() > 0 && name.size() <= 64 && name.size() <= name.capacity() &&
                name.capacity() <= 4096 && address >= 0x10000 &&
                (name.capacity() == std::string{}.capacity() || address % alignof(void*) == 0) &&
                worlds.setName(world,name)) {
                __android_log_print(ANDROID_LOG_INFO,"JavaChat","Local player name ready");
            }
        }
    }
    tickOriginal(player);
}
void leave(void* level) {
    Guard guard;
    if (active) {
        deletion.cancel();
        worlds.leave();
        touch.reset();
    }
    levelOriginal(level);
}

// ARM64 1.26.71.1: ChatSend reads the controller string at 0x9f8.
// ChatChoice loads its controller from the callback object. ChatRefresh validates
// the next-tick text sync flag and the same input offset before hooks are installed.
constexpr size_t inputOffset = 0x9f8, refreshOffset = 0xb15;
void (*sendOriginal)(void*){};
void sendChat(void* controller) {
    Guard guard;
    auto world = worlds.current();
    if (active && (world & 1) && controller) {
        auto const& text = *reinterpret_cast<std::string const*>(static_cast<std::byte*>(controller)+inputOffset);
        if (previewable(text)) worlds.push(world,{text,seconds(),-1});
    }
    sendOriginal(controller);
}
int (*choiceOriginal)(void*,void*){};
int choose(void* callback, void* event) {
    Guard guard;
    if (!active || !callback || !(worlds.current() & 1)) return choiceOriginal(callback,event);
    auto* controller = *reinterpret_cast<std::byte**>(static_cast<std::byte*>(callback)+8);
    if (!controller) return choiceOriginal(callback,event);
    auto& input = *reinterpret_cast<std::string*>(controller+inputOffset);
    auto const before = input.substr(0,10);
    int result = choiceOriginal(callback,event);
    if (result && needsArgument(before,input) && input.capacity() > input.size()
        && controller[refreshOffset] <= std::byte{1}) {
        input.push_back(' '); // no allocation across the game's libc++ boundary
        controller[refreshOffset] = std::byte{1};
    }
    return result;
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

// The game creates one control per HUD chat line here, whatever UI pack is in use. JavaChat
// draws those lines itself.
void (*hudItemOriginal)(void*,void*,float){};
void hudItem(void* screen, void* text, float duration) {
    Guard guard;
    if (!active) hudItemOriginal(screen,text,duration);
}

// Keeps the bundled UI pack above the packs of a server.
int (*composeOriginal)(void*,packs::Stack*,packs::Stack const*,packs::Stack const*){};
void (*insertPacks)(void*,std::byte*,std::byte const*,std::byte const*,long){};
void (*removeDuplicatePacks)(packs::Stack*){};
bool resolvePackCalls() {
    auto const compose = resolve(Id::ComposeFullStack);
    insertPacks = reinterpret_cast<decltype(insertPacks)>(packs::callTarget(compose + 0xb4));
    removeDuplicatePacks = reinterpret_cast<decltype(removeDuplicatePacks)>(packs::callTarget(compose + 0x134));
    return insertPacks && removeDuplicatePacks;
}
int compose(void* manager, packs::Stack* output, packs::Stack const* global, packs::Stack const* level) {
    Guard guard;
    int const result = composeOriginal(manager,output,global,level);
    // Other callers compose temporary stacks for checks; only the one in use matters.
    if (!active || !output || !global || *reinterpret_cast<packs::Stack**>(static_cast<std::byte*>(manager) + 0x50) != output)
        return result;
    auto const getId = [](std::byte const* pack) {
        return reinterpret_cast<packs::Id(*)(void const*)>(resolve(Id::PackInstanceGetId))(pack);
    };
    int const index = packs::pin(*output,*global,getId,
        [](packs::Stack& full, std::byte const* pack) { insertPacks(&full.begin,full.begin,pack,pack + packs::InstanceSize,1); },
        [](packs::Stack& full) { removeDuplicatePacks(&full); });
    __android_log_print(ANDROID_LOG_INFO,"JavaChat","UI pack was at %d of %zu packs (own list: %d of %zu)%s",index,packs::count(*output),
                        packs::indexOf(*global,getId),packs::count(*global),index > 0 ? ", moved to the top" : index < 0 ? ", not in use" : "");
    return result;
}

// Slots of the MinecraftUIRenderContext and ClientInstance vtables (1.26.71.1).
namespace slot {
constexpr size_t GetTextAlpha = 3, SetTextAlpha = 4, FillRectangle = 17, SetFullClip = 25,
                 SaveClip = 26, RestoreClip = 27, GetFullClip = 28, Finish = 31, GetGuiScale = 186;
}
uintptr_t slotAddress(void* object, size_t index) { return (*reinterpret_cast<uintptr_t**>(object))[index]; }
template<class R, class... A> R call(void* object, size_t index, A... args) {
    return reinterpret_cast<R(*)(void*,A...)>(slotAddress(object,index))(object,args...);
}
bool contextOk(void* ctx) {
    static bool logged = false;
    bool const ok = slotAddress(ctx,slot::FillRectangle) == resolve(Id::MinecraftUIRenderContextFillRectangle)
        && slotAddress(ctx,slot::GetFullClip) == resolve(Id::MinecraftUIRenderContextGetFullClippingRectangle)
        && slotAddress(ctx,slot::Finish) == resolve(Id::MinecraftUIRenderContextFinish);
    if (!ok && !logged) {
        logged = true;
        __android_log_print(ANDROID_LOG_ERROR,"JavaChat","Unexpected render context; chat is not drawn");
    }
    return ok;
}
// Window pixels per GUI unit; 0 when unknown (history cannot be dragged then).
float readGuiScale(void* ctx) {
    auto client = *reinterpret_cast<void**>(static_cast<std::byte*>(ctx) + 8);
    if (!client || slotAddress(client,slot::GetGuiScale) != resolve(Id::ClientInstanceGetGuiScale)) return 0;
    auto const scale = call<float>(client,slot::GetGuiScale);
    return scale >= 0.5f && scale <= 32 ? scale : 0;
}

// The box ends at `right`; the text keeps the full width so an estimate never cuts it.
void draw(void* ctx, ChatViewLayout const& view, Area const& clip, float right) {
    if (view.lines.empty()) return;
    auto drawText = reinterpret_cast<DebugText>(resolve(Id::MinecraftUIRenderContextDrawDebugText));
    auto fill = reinterpret_cast<void(*)(void*,Area const&,Color const&,float)>(
        resolve(Id::MinecraftUIRenderContextFillRectangle));
    auto flush = reinterpret_cast<void(*)(void*,float,std::optional<float>)>(
        resolve(Id::MinecraftUIRenderContextFlushText));
    auto area = [&](Rect const& r) { return Area{r.x0+clip.left,r.x1+clip.left,r.y0+clip.top,r.y1+clip.top}; };
    // Text the game queued before belongs to its own clip and alpha.
    flush(ctx,0,std::nullopt);
    auto const alpha = call<float>(ctx,slot::GetTextAlpha);
    call<void>(ctx,slot::SetTextAlpha,1.0f);
    call<void>(ctx,slot::SaveClip);
    call<void>(ctx,slot::SetFullClip);
    for (auto const& line : view.lines) {
        auto box = area(line.rect);
        auto back = line.rect;
        back.x1 = right;
        fill(ctx,area(back),{0,0,0,1},line.bgAlpha);
        box.left += 2;
        drawText(ctx,box,std::string(line.text),{1,1,1,1},line.textAlpha,0,
                     {config.fontScale,0,config.textShadow,false,false},{0,false});
    }
    if (view.showScrollbar) {
        auto const beside = [&](Rect r) { // keeps the bar next to the box
            float const shift = right - view.lines.front().rect.x1;
            r.x0 += shift; r.x1 += shift;
            return area(r);
        };
        fill(ctx,beside(view.scrollbarTrackRect),{0,0,0,1},config.backgroundOpacity);
        fill(ctx,beside(view.scrollbarThumbRect),{1,1,1,1},0.6f);
    }
    flush(ctx,0,std::nullopt);
    call<void>(ctx,slot::RestoreClip);
    call<void>(ctx,slot::SetTextAlpha,alpha);
}

struct Bar { float top, bottom; };
// The game moves the input bar above the keyboard, so the history follows the bar.
Bar findBar(tree::Control const* root, bool opened, float w, float h) {
    static Bar bar{};
    constexpr float height = 16;
    if (opened) bar = {h - height, h};
    Rect r;
    if (tree::rect(tree::find(root,"chat_bottom_panel"),r) && r.y0 >= 40 && r.y1 <= h + 1
        && (r.y0 != bar.top || r.y1 != bar.bottom || opened)) {
        bar = {r.y0,r.y1};
        __android_log_print(ANDROID_LOG_INFO,"JavaChat","chat bar %.0f..%.0f of %.0fx%.0f",bar.top,bar.bottom,w,h);
    }
    return bar;
}

// Both states use the same renderer; the game's own history is hidden by the UI pack.
void render(void* ctx, tree::Control const* root, bool chat, bool opened) {
    static std::deque<Pending> batch; // reused under historyLock
    std::unique_lock lock(historyLock, std::try_to_lock);
    if (!lock) return;
    auto const world = worlds.current();
    if (historyWorld != world) {
        confirmed.clear();
        outbox.clear();
        historyWorld = world;
    }
    if (!(world & 1) || !worlds.take(world, batch)) return;
    for (auto const& p : batch) {
        if (p.type == -1) outbox.sent(p);
        else {
            outbox.received(p.text,p.type);
            confirmed.pushMessage(p.text,p.time,config,p.type);
        }
    }
    batch.clear();
    auto const now = seconds();
    auto& history = outbox.view(confirmed,now,config);
    if (!chat && !history.hasVisibleClosedMessages(now,config)) return;
    if (!contextOk(ctx)) return;
    auto clip = reinterpret_cast<Area(*)(void*)>(resolve(Id::MinecraftUIRenderContextGetFullClippingRectangle))(ctx);
    float w = clip.right - clip.left, h = clip.bottom - clip.top;
    if (!(std::abs(clip.left) <= 16384 && std::abs(clip.top) <= 16384 &&
          w >= 160 && h >= 100 && w <= 16384 && h <= 16384)) return;
    auto const measure = [](std::string_view s){return textWidth(s,config.fontScale);};
    if (!chat) {
        auto const view = history.buildView(w,h,false,now,config,measure);
        draw(ctx,view,clip,boxRight(view,config.fontScale));
        return;
    }
    static double candidatesUntil = 0;
    static float openRight = 0; // only grows while the chat is open, so scrolling does not move the edge
    if (opened) {
        history.scrollToBottom();
        touch.reset();
        candidatesUntil = openRight = 0;
    }
    // Like the game's chat, the command list replaces the history. The list may be empty for a
    // moment while it is refilled; the short delay keeps the history from flashing up then.
    if (tree::candidatesShown(root)) {
        if (candidatesUntil == 0) __android_log_print(ANDROID_LOG_INFO,"JavaChat","candidates shown, history hidden");
        auto panel = tree::find(root,"autocomplete_commands_panel");
        Rect bounds{}, limit{};
        tree::candidateBounds(panel,bounds);
        if (bounds.width() > 0 && tree::rect(panel,limit)) {
            Area area{std::max(bounds.x0,limit.x0),std::min(bounds.x1,limit.x1),
                      std::max(bounds.y0,limit.y0),std::min(bounds.y1,limit.y1)};
            if (area.right > area.left && area.bottom > area.top) {
                auto fill = reinterpret_cast<void(*)(void*,Area const&,Color const&,float)>(
                    resolve(Id::MinecraftUIRenderContextFillRectangle));
                fill(ctx,area,{0,0,0,1},1);
            }
        }
        candidatesUntil = now + 0.15;
    }
    if (now < candidatesUntil) {
        touch.reset();
        return;
    }
    candidatesUntil = 0;
    auto const scale = readGuiScale(ctx);
    auto const line = std::max(9.0f, std::round(9.0f * config.fontScale + config.lineSpacing));
    if (int const lines = touch.takeLines(line * scale)) history.scrollBy(lines);
    auto const bar = findBar(root,opened,w,h);
    // Java keeps the history above the hotbar. With the keyboard up there is no room for that gap.
    auto open = config;
    float const gap = bar.bottom - bar.top + 2;
    open.bottomOffset = bar.bottom < 200 ? gap : std::max(config.bottomOffset,gap);
    auto const view = history.buildView(w,bar.bottom,true,now,open,measure);
    openRight = std::max(openRight,boxRight(view,config.fontScale));
    draw(ctx,view,clip,openRight);
    // The input box reaches above the visible bar; taps there are the game's.
    Rect input{};
    tree::rect(tree::find(tree::find(root,"chat_bottom_panel"),"text_box"),input);
    auto const pixels = [&](Rect r) { return Rect{r.x0*scale,r.y0*scale,r.x1*scale,r.y1*scale}; };
    // Only a history that can scroll takes touches; everything else stays with the game.
    touch.publish(pixels(view.panelRect),pixels(input),view.showScrollbar && scale > 0 ? now + 0.25 : 0);
}

void renderView(void* view, void* ctx) {
    Guard guard;
    if (!active || !view || !ctx) return viewOriginal(view,ctx);
    auto const root = tree::root(view);
    auto const name = tree::screenName(root);
    if (name == "chat_screen") {
        bool const opened = gate.chatPass();
        // Without the UI pack the game shows its own history: never draw a second one.
        if (tree::find(root,"messages_panel")) {
            if (opened) __android_log_print(ANDROID_LOG_WARN,"JavaChat","The game's chat screen is in use");
            return viewOriginal(view,ctx);
        }
        if (opened) __android_log_print(ANDROID_LOG_INFO,"JavaChat","chat screen shown");
        deletion.chatFrame();
        render(ctx,root,true,opened); // below the candidates and the input bar
        return viewOriginal(view,ctx);
    }
    bool const isHud = name == "hud_screen"; // the name may not outlive the original call
    viewOriginal(view,ctx);
    if (isHud && gate.hudPass()) {
        deletion.cancel();
        render(ctx,nullptr,false,false);
    }
}

struct Hook { Id id; void* callback; void** original; bool installed{}; };
template<typename T> Hook binding(Id id,T fn,T& original) {
    return {id,reinterpret_cast<void*>(fn),reinterpret_cast<void**>(&original)};
}
Hook hooks[]{
    binding(Id::ChatSend,sendChat,sendOriginal),
    binding(Id::ChatChoice,choose,choiceOriginal),
    binding(Id::NormalTick,tick,tickOriginal),
    binding(Id::LevelDtor,leave,levelOriginal),
    binding(Id::GuiDataAddMessage,add,addOriginal),
    binding(Id::ScreenViewRender,renderView,viewOriginal),
    binding(Id::HudAddChatItem,hudItem,hudItemOriginal),
    binding(Id::ComposeFullStack,compose,composeOriginal)
};

HudLifecycle hud;
bool stopImpl() {
    hud.reset();
    active = false;
    deletion.cancel();
    if (!drainHooks(hooks,inFlight,[](Hook& hook) {
        if (pl::memory::unhook(reinterpret_cast<void*>(resolve(hook.id)),hook.callback)) return true;
        __android_log_print(ANDROID_LOG_ERROR,"JavaChat","Cannot detach %s",signatureName(hook.id).data());
        return false;
    })) {
        __android_log_print(ANDROID_LOG_ERROR,"JavaChat","Shutdown incomplete; refusing unload");
        return false;
    }
    std::lock_guard lock(historyLock);
    confirmed.clear();
    outbox.clear();
    worlds.leave();
    touch.reset();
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
        if (!result.existed) config.leftOffset = 0; // no gap at the screen edge unless configured
        if (!resolveAll()) {
            for (size_t i=0;i<SignatureCount;++i) {
                auto id = static_cast<Id>(i);
                if (!resolve(id)) __android_log_print(ANDROID_LOG_ERROR,"JavaChat","Unresolved %s",signatureName(id).data());
            }
            return false;
        }
        if (!resolvePackCalls()) {
            __android_log_print(ANDROID_LOG_ERROR,"JavaChat","Unexpected ComposeFullStack");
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
        deletion.init(ctx.javaVm());
        return op.acquired && hud.enable([&] { return prepare(ctx); }, [] {
            // Callbacks cannot be removed; the library stays mapped (nodelete) and they check `active`.
            static bool const registered = [] {
                pl::input::registerKeyCallback([](pl::input::KeyEvent const& e) {
                    if (active) deletion.key(e.keyCode,e.isKeyDown);
                    return false;
                });
                pl::input::registerTouchCallback([](pl::input::TouchEvent const& e) {
                    return active && touch.offer(e.action,e.pointerId,e.x,e.y,seconds());
                });
                return true;
            }();
            (void)registered;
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
