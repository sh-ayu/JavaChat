#include "mod/ChatBehaviorHooks.h"

#include "core/ChatFormatter.h"
#include "core/CommandSuggestions.h"
#include "mod/LLCompat.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <string_view>
#include <utility>
#include <variant>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <ll/api/io/Logger.h>
#include <ll/api/memory/Hook.h>
#include <ll/api/memory/Memory.h>
#include <ll/api/memory/Symbol.h>
#include <ll/api/service/TargetedBedrock.h>

#include <mc/client/game/ClientInstance.h>
#include <mc/client/gui/CaretMeasureData.h>
#include <mc/client/gui/Font.h>
#include <mc/client/gui/GuiData.h>
#include <mc/client/gui/TextAlignment.h>
#include <mc/client/gui/TextMeasureData.h>
#include <mc/client/gui/ViewRequest.h>
#include <mc/client/gui/controls/TextCharEventResult.h>
#include <mc/client/gui/controls/TextComponent.h>
#include <mc/client/gui/controls/UIRenderContext.h>
#include <mc/client/gui/screens/AbstractScene.h>
#include <mc/client/gui/screens/ButtonScreenEventData.h>
#include <mc/client/gui/screens/SceneFactory.h>
#include <mc/client/gui/screens/ScreenController.h>
#include <mc/client/gui/screens/ScreenEvent.h>
#include <mc/client/gui/screens/ScreenEventData.h>
#include <mc/client/gui/screens/ScreenEventType.h>
#include <mc/client/gui/screens/ScreenView.h>
#include <mc/client/gui/screens/TextEditScreenEventData.h>
#include <mc/client/gui/screens/UIScene.h>
#include <mc/client/gui/screens/controllers/ChatScreenController.h>
#include <mc/client/gui/screens/controllers/HudScreenController.h>
#include <mc/client/gui/screens/interfaces/ISceneStack.h>
#include <mc/client/renderer/screen/MinecraftUIRenderContext.h>
#include <mc/deps/core/math/Color.h>
#include <mc/deps/core/string/StringHash.h>
#include <mc/deps/input/RectangleArea.h>
#include <mc/deps/input/enums/ButtonState.h>
#include <mc/deps/json/Value.h>

namespace javachat {
namespace {

constexpr uint32_t fnv1a32(std::string_view sv) noexcept {
    uint32_t hash = 0x811C9DC5u;
    for (char c : sv) {
        hash = (hash ^ static_cast<uint8_t>(c)) * 0x01000193u;
    }
    return hash;
}

constexpr uint32_t kButtonSendId                 = fnv1a32("button.send");
constexpr uint32_t kButtonChatMenuCancelId       = fnv1a32("button.chat_menu_cancel");
constexpr uint32_t kButtonChatAutocompleteId     = fnv1a32("button.chat_autocomplete");
constexpr uint32_t kButtonChatAutocompleteBackId = fnv1a32("button.chat_autocomplete_back");
constexpr uint32_t kButtonChatPrevMsgId          = fnv1a32("button.chat_previous_message");
constexpr uint32_t kButtonChatNextMsgId          = fnv1a32("button.chat_next_message");

long long steadyNowMs() noexcept {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch()
    )
        .count();
}

size_t countUtf8Codepoints(std::string_view sv) noexcept {
    size_t count = 0;
    size_t pos   = 0;
    while (pos < sv.size()) {
        nextUtf8Codepoint(sv, pos);
        ++count;
    }
    return count;
}

std::string_view prefixUtf8Codepoints(std::string_view sv, size_t maxCodepoints) noexcept {
    size_t pos   = 0;
    size_t count = 0;
    while (pos < sv.size() && count < maxCodepoints) {
        nextUtf8Codepoint(sv, pos);
        ++count;
    }
    return sv.substr(0, pos);
}

LL_TYPE_INSTANCE_HOOK(
    ChatEntranceAnimHook,
    ::ll::memory::HookPriority::Normal,
    UIScene,
    &UIScene::$onScreenEntrance,
    void,
    bool isRevisiting,
    bool doScreenTransitions
) {
    ChatBehaviorHooks::instance().onScreenEntranceBefore(this, doScreenTransitions);
    origin(isRevisiting, doScreenTransitions);
}

LL_TYPE_INSTANCE_HOOK(
    ChatExitAnimHook,
    ::ll::memory::HookPriority::Normal,
    UIScene,
    &UIScene::$onScreenExit,
    void,
    bool                               isPopping,
    bool                               doScreenTransitions,
    ::std::shared_ptr<::AbstractScene> pushedScene
) {
    ChatBehaviorHooks::instance().onScreenExitBefore(this, pushedScene.get(), doScreenTransitions);
    origin(isPopping, doScreenTransitions, std::move(pushedScene));
}

LL_TYPE_INSTANCE_HOOK(
    ChatHandleEventHook,
    ::ll::memory::HookPriority::Normal,
    ScreenController,
    &ScreenController::$handleEvent,
    ::ui::ViewRequest,
    ::ScreenEvent& screenEvent
) {
    auto& hooks = ChatBehaviorHooks::instance();
    if (auto searchResult = hooks.onChatSearchEventBefore(this, &screenEvent)) {
        return static_cast<::ui::ViewRequest>(*searchResult);
    }
    if (auto navResult = hooks.onChatNavButtonBefore(this, &screenEvent)) {
        return static_cast<::ui::ViewRequest>(*navResult);
    }
    bool const isTextEdit  = (screenEvent.type == ::ScreenEventType::TextEditChange);
    int const  textEditRes = isTextEdit ? static_cast<int>(raw(raw(screenEvent.data).textEdit).result) : 0;
    bool const sendTrigger = hooks.isSendTriggerEvent(&screenEvent);
    auto       req         = origin(screenEvent);
    if (isTextEdit && !sendTrigger) {
        if (auto extraFlags = hooks.onChatTextEditAfter(this, textEditRes)) {
            req = static_cast<::ui::ViewRequest>(static_cast<unsigned int>(req) | *extraFlags);
        }
    }
    if (sendTrigger) {
        hooks.onAfterSendTrigger(this, static_cast<unsigned int>(req));
    }
    return req;
}

LL_TYPE_INSTANCE_HOOK(
    ChatTextRenderHook,
    ::ll::memory::HookPriority::Normal,
    TextComponent,
    &TextComponent::$render,
    void,
    ::UIRenderContext& context
) {
    auto& hooks = ChatBehaviorHooks::instance();
    if (!hooks.shouldHookDisplayText(this, &context)) {
        origin(context);
        return;
    }

    auto&        mcCtx   = static_cast<::MinecraftUIRenderContext&>(context);
    size_t const beforeN = raw(mcCtx.mTextToDraw).size();
    origin(context);
    hooks.processDisplayTextAfterRender(this, &mcCtx, beforeN, this->mShouldRenderCaret, this->mCaretBlinkVisible);
}

using IgnoreAsTopFn = bool (*)(::UIScene const*);
std::atomic<IgnoreAsTopFn> gOrigIgnoreAsTop{nullptr};
void*                      gOrigIgnoreAsTopRaw = nullptr;

using AddStaticScreenVarsFn = void (*)(::ScreenController*, ::Json::Value&);
std::atomic<AddStaticScreenVarsFn> gOrigChatAddStaticVars{nullptr};
void*                              gOrigChatAddStaticVarsRaw = nullptr;

bool isHudSceneName(std::string_view name) noexcept {
    return name == "hud_screen" || name == "hud.hud_screen" || name.ends_with(".hud_screen");
}

bool isChatSceneName(std::string_view name) noexcept {
    return name == "chat_screen" || name == "chat.chat_screen" || name.ends_with(".chat_screen");
}

LL_TYPE_INSTANCE_HOOK(
    HudScreenControllerCtorHook,
    ::ll::memory::HookPriority::Normal,
    HudScreenController,
    constructorThunk<HudScreenController>(),
    void*,
    ::std::shared_ptr<::ClientInstanceScreenModel> model
) {
    void* res = origin(std::move(model));
    ChatBehaviorHooks::instance().onHudControllerCreated(this, true);
    return res;
}

LL_TYPE_INSTANCE_HOOK(
    CreateUISceneHook,
    ::ll::memory::HookPriority::Normal,
    SceneFactory,
    &SceneFactory::createUIScene,
    ::std::shared_ptr<::UIScene>,
    ::std::string const&                   screenName,
    ::std::shared_ptr<::ScreenController>  controller
) {
    ChatBehaviorHooks::instance().onCreateUISceneBefore(screenName, controller);
    return origin(screenName, std::move(controller));
}

bool isReadableRange(void const* ptr, size_t len) noexcept {
    if (!ptr || len == 0) return false;
    auto const addr = reinterpret_cast<uintptr_t>(ptr);
    if (addr < 0x10000u || addr > (std::numeric_limits<uintptr_t>::max() - len)) return false;

    MEMORY_BASIC_INFORMATION mbi{};
    if (VirtualQuery(ptr, &mbi, sizeof(mbi)) != sizeof(mbi)) return false;
    if (mbi.State != MEM_COMMIT) return false;
    if ((mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0) return false;

    constexpr DWORD kReadableMask = PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READ
                                  | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
    if ((mbi.Protect & kReadableMask) == 0) return false;

    auto const regionEnd = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
    return (addr + len) <= regionEnd;
}

void const* followSimpleJmpThunks(void const* fnPtr, int maxHops = 6) noexcept {
    auto const* cur = reinterpret_cast<uint8_t const*>(fnPtr);
    for (int hop = 0; hop < maxHops && cur != nullptr; ++hop) {
        if (!isReadableRange(cur, 16)) break;

        if (cur[0] == 0xE9) {
            // jmp rel32
            int32_t rel = 0;
            std::memcpy(&rel, cur + 1, sizeof(rel));
            cur = cur + 5 + static_cast<ptrdiff_t>(rel);
            continue;
        }
        if (cur[0] == 0xEB) {
            // jmp rel8
            int8_t rel = static_cast<int8_t>(cur[1]);
            cur        = cur + 2 + static_cast<ptrdiff_t>(rel);
            continue;
        }
        if (cur[0] == 0xFF && cur[1] == 0x25) {
            // jmp qword ptr [rip + disp32]
            int32_t disp = 0;
            std::memcpy(&disp, cur + 2, sizeof(disp));
            auto const* slot = cur + 6 + static_cast<ptrdiff_t>(disp);
            if (!isReadableRange(slot, sizeof(void*))) break;
            void const* next = nullptr;
            std::memcpy(&next, slot, sizeof(next));
            if (!next || next == cur) break;
            cur = reinterpret_cast<uint8_t const*>(next);
            continue;
        }
        if (cur[0] == 0x48 && cur[1] == 0xFF && cur[2] == 0x25) {
            // rex.w jmp qword ptr [rip + disp32]
            int32_t disp = 0;
            std::memcpy(&disp, cur + 3, sizeof(disp));
            auto const* slot = cur + 7 + static_cast<ptrdiff_t>(disp);
            if (!isReadableRange(slot, sizeof(void*))) break;
            void const* next = nullptr;
            std::memcpy(&next, slot, sizeof(next));
            if (!next || next == cur) break;
            cur = reinterpret_cast<uint8_t const*>(next);
            continue;
        }
        if (cur[0] == 0x48 && cur[1] == 0xB8 && cur[10] == 0xFF && cur[11] == 0xE0) {
            // mov rax, imm64; jmp rax
            void const* next = nullptr;
            std::memcpy(&next, cur + 2, sizeof(next));
            if (!next || next == cur) break;
            cur = reinterpret_cast<uint8_t const*>(next);
            continue;
        }
        break;
    }
    return cur;
}

bool codeAddressesMatch(void const* a, void const* b) noexcept {
    if (!a || !b) return false;
    if (a == b) return true;
    void const* const ra = followSimpleJmpThunks(a);
    void const* const rb = followSimpleJmpThunks(b);
    return (ra == b) || (a == rb) || (ra == rb);
}

bool matchesAnyAnchor(void const* actual, std::array<void const*, 3> const& candidates) noexcept {
    for (void const* cand : candidates) {
        if (cand && codeAddressesMatch(actual, cand)) return true;
    }
    return false;
}

template <typename Method>
std::optional<uint> getChatControllerVtableIndex(Method method) noexcept {
    if (auto index = ::ll::memory::getVtableIndex(method)) return index;

    // LeviLamina 26.60.8 recognizes the 32-bit displacement. Clang also emits
    // mov rax, [rcx]; mov rax, [rax + disp8]; jmp rax for lower slots.
    auto const* code = static_cast<uint8_t const*>(followSimpleJmpThunks(::ll::memory::toFuncPtr(method)));
    constexpr uint8_t prefix[]{0x48, 0x8B, 0x01, 0x48, 0x8B, 0x40};
    constexpr uint8_t jump[]{0x48, 0xFF, 0xE0};
    constexpr size_t offset = sizeof(prefix);
    if (!isReadableRange(code, offset + 1 + sizeof(jump))
        || std::memcmp(code, prefix, sizeof(prefix)) != 0
        || std::memcmp(code + offset + 1, jump, sizeof(jump)) != 0) {
        return std::nullopt;
    }
    uint8_t const displacement = code[offset];
    if (displacement > 0x7F || displacement % sizeof(void*) != 0) return std::nullopt;
    return static_cast<uint>(displacement / sizeof(void*));
}

bool ignoreAsTopDetour(::UIScene const* self) noexcept {
    if (ChatBehaviorHooks::instance().shouldTreatAsIgnoreTop(self)) {
        return true;
    }
    auto orig = gOrigIgnoreAsTop.load(std::memory_order_acquire);
    if (!orig) {
        void* raw = std::atomic_ref<void*>(gOrigIgnoreAsTopRaw).load(std::memory_order_acquire);
        orig      = reinterpret_cast<IgnoreAsTopFn>(raw);
    }
    return orig ? orig(self) : false;
}

void chatAddStaticScreenVarsDetour(::ScreenController* self, ::Json::Value& globalVars) noexcept {
    auto orig = gOrigChatAddStaticVars.load(std::memory_order_acquire);
    if (!orig) {
        void* raw = std::atomic_ref<void*>(gOrigChatAddStaticVarsRaw).load(std::memory_order_acquire);
        orig      = reinterpret_cast<AddStaticScreenVarsFn>(raw);
    }
    if (orig) {
        orig(self, globalVars);
    }
    ChatBehaviorHooks::instance().onChatAddStaticScreenVarsAfter(self, globalVars);
}

} // namespace

ChatBehaviorHooks& ChatBehaviorHooks::instance() noexcept {
    static ChatBehaviorHooks inst;
    return inst;
}

bool ChatBehaviorHooks::install(
    ll::io::Logger* logger,
    bool            enabled,
    bool            autoCloseOnSend,
    bool            disableAnimations,
    bool            keepHudVisibleInChat
) noexcept {
    mLogger = logger;
    mShutdown.store(false, std::memory_order_relaxed);
    mEnabled.store(enabled, std::memory_order_relaxed);
    mAutoCloseOnSend.store(autoCloseOnSend, std::memory_order_relaxed);
    mDisableAnimations.store(disableAnimations, std::memory_order_relaxed);
    mKeepHudVisibleInChat.store(keepHudVisibleInChat, std::memory_order_relaxed);
    if (!mIgnoreAsTopHookInstalled.load(std::memory_order_relaxed)) {
        mIgnoreAsTopAttempted.store(false, std::memory_order_relaxed);
    }
    mLoggedAnchorMismatch.store(false, std::memory_order_relaxed);
    if (!mChatStaticVarsHookInstalled.load(std::memory_order_relaxed)) {
        mChatStaticVarsAttempted.store(false, std::memory_order_relaxed);
        mChatStaticVarsVtbl.store(nullptr, std::memory_order_release);
    }
    mLoggedChatStaticVarsMismatch.store(false, std::memory_order_relaxed);
    if (!mHudCtorHookInstalled.load(std::memory_order_relaxed)) {
        mHudBindingReady.store(false, std::memory_order_release);
        mLastBoundHudCtrl.store(nullptr, std::memory_order_release);
    }
    mLoggedHudBindingReady.store(false, std::memory_order_relaxed);
    mLoggedSceneNameDiag.store(false, std::memory_order_relaxed);
    mJustExitedChat.store(false, std::memory_order_relaxed);
    mSuppressedHudExit.store(false, std::memory_order_relaxed);
    mForceCloseOnce.store(false, std::memory_order_relaxed);
    mSearchMode.store(false, std::memory_order_release);
    clearPendingAutoClose();
    clearChatInputState();

    if (!mEntranceHookInstalled.load(std::memory_order_relaxed)) {
        try {
            bool ok = (ChatEntranceAnimHook::hook() == 0);
            mEntranceHookInstalled.store(ok, std::memory_order_relaxed);
        } catch (...) {
            mEntranceHookInstalled.store(false, std::memory_order_relaxed);
        }
    }
    if (!mExitHookInstalled.load(std::memory_order_relaxed)) {
        try {
            bool ok = (ChatExitAnimHook::hook() == 0);
            mExitHookInstalled.store(ok, std::memory_order_relaxed);
        } catch (...) {
            mExitHookInstalled.store(false, std::memory_order_relaxed);
        }
    }
    if (!mHandleEventHookInstalled.load(std::memory_order_relaxed)) {
        try {
            bool ok = (ChatHandleEventHook::hook() == 0);
            mHandleEventHookInstalled.store(ok, std::memory_order_relaxed);
        } catch (...) {
            mHandleEventHookInstalled.store(false, std::memory_order_relaxed);
        }
    }
    if (!mTextRenderHookInstalled.load(std::memory_order_relaxed)) {
        try {
            bool ok = (ChatTextRenderHook::hook() == 0);
            mTextRenderHookInstalled.store(ok, std::memory_order_relaxed);
        } catch (...) {
            mTextRenderHookInstalled.store(false, std::memory_order_relaxed);
        }
    }
    if (!mCreateSceneHookInstalled.load(std::memory_order_relaxed)) {
        try {
            bool ok = (CreateUISceneHook::hook() == 0);
            mCreateSceneHookInstalled.store(ok, std::memory_order_relaxed);
        } catch (...) {
            mCreateSceneHookInstalled.store(false, std::memory_order_relaxed);
        }
    }
    if (!mHudCtorHookInstalled.load(std::memory_order_relaxed)) {
        try {
            bool ok = (HudScreenControllerCtorHook::hook() == 0);
            mHudCtorHookInstalled.store(ok, std::memory_order_relaxed);
        } catch (...) {
            mHudCtorHookInstalled.store(false, std::memory_order_relaxed);
        }
    }

    if (mLogger
        && (!areAnimHooksInstalled() || !isAutoCloseHookInstalled() || !isTextRenderHookInstalled()
            || !isCreateSceneHookInstalled() || !isHudCtorHookInstalled())) {
        mLogger->warn("JavaChat: partial behavior hooks ({})", statusSummary());
    }
    return areAnimHooksInstalled() && isAutoCloseHookInstalled();
}

void ChatBehaviorHooks::uninstall() noexcept {
    mShutdown.store(true, std::memory_order_relaxed);
    mJustExitedChat.store(false, std::memory_order_relaxed);
    mSuppressedHudExit.store(false, std::memory_order_relaxed);
    mForceCloseOnce.store(false, std::memory_order_relaxed);
    mSearchMode.store(false, std::memory_order_release);
    clearPendingAutoClose();
    clearChatInputState();
    setChatNavHandler({});
    setChatTextEditAfterHandler({});
    setChatSearchExitHandler({});

    auto unhookChecked = [this](std::atomic<bool>& flag, auto fn, char const* name) {
        if (!flag.load(std::memory_order_acquire)) return;
        bool ok = false;
        try {
            ok = fn();
        } catch (...) {
            ok = false;
        }
        if (ok) {
            flag.store(false, std::memory_order_release);
        } else if (mLogger) {
            mLogger->warn("JavaChat: failed to unhook {}; keeping installed flag to prevent double-hook", name);
        }
    };

    unhookChecked(mHudCtorHookInstalled, [] { return HudScreenControllerCtorHook::unhook(); }, "HudScreenController::$ctor");
    mHudBindingReady.store(false, std::memory_order_release);
    mLastBoundHudCtrl.store(nullptr, std::memory_order_release);
    mLoggedHudBindingReady.store(false, std::memory_order_relaxed);
    mLoggedSceneNameDiag.store(false, std::memory_order_relaxed);
    unhookChecked(mCreateSceneHookInstalled, [] { return CreateUISceneHook::unhook(); }, "SceneFactory::createUIScene");
    {
        std::lock_guard lock(mChatStaticVarsMutex);
        bool            unhooked = true;
        if (mChatStaticVarsHookInstalled.load(std::memory_order_acquire) && mChatStaticVarsTarget) {
            unhooked = false;
            try {
                unhooked = ::ll::memory::unhook(
                    mChatStaticVarsTarget,
                    reinterpret_cast<::ll::memory::FuncPtr>(&chatAddStaticScreenVarsDetour)
                );
            } catch (...) {
                unhooked = false;
            }
            if (unhooked) {
                mChatStaticVarsHookInstalled.store(false, std::memory_order_release);
            } else if (mLogger) {
                mLogger->warn(
                    "JavaChat: failed to unhook ChatScreenController::addStaticScreenVars; keeping hook state intact"
                );
            }
        }
        if (unhooked) {
            mChatStaticVarsTarget = nullptr;
            mChatStaticVarsVtbl.store(nullptr, std::memory_order_release);
            gOrigChatAddStaticVars.store(nullptr, std::memory_order_release);
            std::atomic_ref<void*>(gOrigChatAddStaticVarsRaw).store(nullptr, std::memory_order_release);
            mChatStaticVarsAttempted.store(false, std::memory_order_relaxed);
            mLoggedChatStaticVarsMismatch.store(false, std::memory_order_relaxed);
        }
    }
    unhookChecked(mTextRenderHookInstalled, [] { return ChatTextRenderHook::unhook(); }, "TextComponent::$render");
    {
        std::lock_guard lock(mIgnoreAsTopMutex);
        bool            unhooked = true;
        if (mIgnoreAsTopHookInstalled.load(std::memory_order_acquire) && mIgnoreAsTopTarget) {
            unhooked = false;
            try {
                unhooked = ::ll::memory::unhook(
                    mIgnoreAsTopTarget,
                    reinterpret_cast<::ll::memory::FuncPtr>(&ignoreAsTopDetour)
                );
            } catch (...) {
                unhooked = false;
            }
            if (unhooked) {
                mIgnoreAsTopHookInstalled.store(false, std::memory_order_release);
            } else if (mLogger) {
                mLogger->warn("JavaChat: failed to unhook UIScene::ignoreAsTop; keeping hook state intact");
            }
        }
        if (unhooked) {
            mIgnoreAsTopTarget = nullptr;
            gOrigIgnoreAsTop.store(nullptr, std::memory_order_release);
            std::atomic_ref<void*>(gOrigIgnoreAsTopRaw).store(nullptr, std::memory_order_release);
            mIgnoreAsTopAttempted.store(false, std::memory_order_relaxed);
            mLoggedAnchorMismatch.store(false, std::memory_order_relaxed);
        }
    }
    unhookChecked(mHandleEventHookInstalled, [] { return ChatHandleEventHook::unhook(); }, "ScreenController::$handleEvent");
    unhookChecked(mExitHookInstalled, [] { return ChatExitAnimHook::unhook(); }, "UIScene::$onScreenExit");
    unhookChecked(mEntranceHookInstalled, [] { return ChatEntranceAnimHook::unhook(); }, "UIScene::$onScreenEntrance");
}

void ChatBehaviorHooks::setEnabled(bool enabled) noexcept {
    mEnabled.store(enabled, std::memory_order_relaxed);
    if (!enabled) {
        mJustExitedChat.store(false, std::memory_order_relaxed);
        mSuppressedHudExit.store(false, std::memory_order_relaxed);
        mSearchMode.store(false, std::memory_order_release);
        clearPendingAutoClose();
        clearChatInputState();
    }
}

void ChatBehaviorHooks::requestCloseCurrentChatOnce() noexcept {
    mForceCloseOnce.store(true, std::memory_order_release);
}

void ChatBehaviorHooks::onHudControllerCreated(::ScreenController* controller, bool fromCtor) noexcept {
    try {
        if (mShutdown.load(std::memory_order_relaxed) || !controller) return;
        if (!fromCtor) {
            if (mLastBoundHudCtrl.exchange(controller, std::memory_order_acq_rel) == controller) {
                return;
            }
        } else {
            mLastBoundHudCtrl.store(controller, std::memory_order_release);
        }
        controller->bindBool(
            ::StringHash("#jchat_vanilla_hud_visible"),
            []() -> bool {
                auto const& hooks = ChatBehaviorHooks::instance();
                return hooks.isShutdown() || !hooks.isEnabled();
            },
            []() -> bool { return true; }
        );
        mHudBindingReady.store(true, std::memory_order_release);
        if (!mLoggedHudBindingReady.exchange(true, std::memory_order_relaxed) && mLogger) {
            mLogger->info("JavaChat: HUD vanilla chat visibility binding ready (HudScreenController)");
        }
    } catch (...) {
        mLastBoundHudCtrl.store(nullptr, std::memory_order_release);
    }
}

void ChatBehaviorHooks::onCreateUISceneBefore(
    std::string const&                           screenName,
    std::shared_ptr<::ScreenController> const&   controller
) noexcept {
    try {
        if (mShutdown.load(std::memory_order_relaxed) || !controller) return;
        if (isHudSceneName(screenName)) {
            if (!mLoggedSceneNameDiag.exchange(true, std::memory_order_relaxed) && mLogger) {
                mLogger->info("JavaChat: CreateUIScene observed HUD screen '{}'", screenName);
            }
            onHudControllerCreated(controller.get());
        } else if (isChatSceneName(screenName)) {
            if (!mLoggedSceneNameDiag.exchange(true, std::memory_order_relaxed) && mLogger) {
                mLogger->info("JavaChat: CreateUIScene observed chat screen '{}'", screenName);
            }
            ensureChatStaticVarsHook(controller.get());
        }
    } catch (...) {
    }
}

void ChatBehaviorHooks::onChatAddStaticScreenVarsAfter(
    ::ScreenController const* ctrl,
    ::Json::Value&            globalVars
) const noexcept {
    try {
        if (mShutdown.load(std::memory_order_relaxed) || !ctrl) return;
        void const* const expectedVtbl = mChatStaticVarsVtbl.load(std::memory_order_acquire);
        if (!expectedVtbl || !isReadableRange(ctrl, sizeof(void*))) return;
        void* const* actualVtbl = *reinterpret_cast<void* const* const*>(ctrl);
        if (actualVtbl != expectedVtbl) return;

        auto const* chatCtrl = static_cast<::ChatScreenController const*>(ctrl);
        bool const  useJchat = !chatCtrl->mIsDevConsole && mEnabled.load(std::memory_order_relaxed);
        globalVars["$jchat_enabled"] = ::Json::Value(useJchat);
        if (useJchat) {
            auto client = ll::service::getClientInstance();
            if (client) {
                auto guiData = client.value().getGuiData();
                if (!guiData.get().get()) return;
                // The JSON-UI layout resolves a size variable as a whole array.
                ::Json::Value size(::Json::ValueType::ArrayValue);
                size.append(::Json::Value("100% - 4px"));
                size.append(::Json::Value(static_cast<int>(chatInputHeight(guiData->getGuiScale()))));
                globalVars["$jchat_input_size"] = std::move(size);
            }
        }
    } catch (...) {
    }
}

void ChatBehaviorHooks::ensureChatStaticVarsHook(::ScreenController const* ctrl) noexcept {
    try {
        if (!ctrl || mShutdown.load(std::memory_order_relaxed)) return;
        if (mChatStaticVarsHookInstalled.load(std::memory_order_acquire)
            || mChatStaticVarsAttempted.load(std::memory_order_acquire)) {
            return;
        }
        std::lock_guard lock(mChatStaticVarsMutex);
        if (mShutdown.load(std::memory_order_relaxed)
            || mChatStaticVarsHookInstalled.load(std::memory_order_relaxed)
            || mChatStaticVarsAttempted.load(std::memory_order_relaxed)) {
            return;
        }

        // Latch before checking so incompatible vtables never retry every chat open.
        mChatStaticVarsAttempted.store(true, std::memory_order_release);

        auto const idxAddStatic  = getChatControllerVtableIndex(&::ScreenController::addStaticScreenVars);
        auto const idxCanExit    = getChatControllerVtableIndex(&::ScreenController::canExit);
        auto const idxOnLeave    = getChatControllerVtableIndex(&::ScreenController::onLeave);
        auto const idxOnCreation = getChatControllerVtableIndex(&::ScreenController::onCreation);
        if (!idxAddStatic || !idxCanExit || !idxOnLeave || !idxOnCreation) {
            if (mLogger) {
                mLogger->warn("JavaChat: failed to resolve ScreenController vtable indices for toggle hook");
            }
            return;
        }

        if (!isReadableRange(ctrl, sizeof(void*))) {
            return;
        }
        void* const* vtbl = *reinterpret_cast<void* const* const*>(ctrl);
        size_t const maxIdx = std::max({*idxAddStatic, *idxCanExit, *idxOnLeave, *idxOnCreation});
        if (!vtbl || !isReadableRange(vtbl, (maxIdx + 1) * sizeof(void*))) {
            return;
        }

        std::array<void const*, 3> const expectedCanExit{
            ::ll::memory::SymbolView("?canExit@ScreenController@@UEAA_NXZ").resolve(true),
            ::ll::memory::SymbolView("?$canExit@ScreenController@@QEAA_NXZ").resolve(true),
            ::ll::memory::toFuncPtr(&::ScreenController::$canExit),
        };
        std::array<void const*, 3> const expectedOnLeave{
            ::ll::memory::SymbolView("?onLeave@ScreenController@@UEAAXXZ").resolve(true),
            ::ll::memory::SymbolView("?$onLeave@ScreenController@@QEAAXXZ").resolve(true),
            ::ll::memory::toFuncPtr(&::ScreenController::$onLeave),
        };
        std::array<void const*, 3> const expectedOnCreation{
            ::ll::memory::SymbolView("?onCreation@ScreenController@@UEAAXXZ").resolve(true),
            ::ll::memory::SymbolView("?$onCreation@ScreenController@@QEAAXXZ").resolve(true),
            ::ll::memory::toFuncPtr(&::ScreenController::$onCreation),
        };

        auto firstNonNull = [](std::array<void const*, 3> const& arr) -> void const* {
            for (void const* p : arr) {
                if (p) return p;
            }
            return nullptr;
        };
        if (!firstNonNull(expectedCanExit) || !firstNonNull(expectedOnLeave)
            || !firstNonNull(expectedOnCreation)) {
            if (mLogger) {
                mLogger->warn("JavaChat: could not resolve ScreenController vtable anchors for toggle hook");
            }
            return;
        }

        if (!matchesAnyAnchor(vtbl[*idxCanExit], expectedCanExit)
            || !matchesAnyAnchor(vtbl[*idxOnLeave], expectedOnLeave)
            || !matchesAnyAnchor(vtbl[*idxOnCreation], expectedOnCreation)) {
            if (!mLoggedChatStaticVarsMismatch.exchange(true, std::memory_order_relaxed) && mLogger) {
                mLogger->warn(
                    "JavaChat: ChatScreenController vtable anchor mismatch (ce=0x{:x}, lv=0x{:x}, cr=0x{:x})",
                    reinterpret_cast<uintptr_t>(vtbl[*idxCanExit]),
                    reinterpret_cast<uintptr_t>(vtbl[*idxOnLeave]),
                    reinterpret_cast<uintptr_t>(vtbl[*idxOnCreation])
                );
            }
            return;
        }

        void* target = const_cast<void*>(vtbl[*idxAddStatic]);
        if (!target || codeAddressesMatch(target, vtbl[*idxCanExit])
            || codeAddressesMatch(target, vtbl[*idxOnLeave])
            || codeAddressesMatch(target, vtbl[*idxOnCreation])) {
            if (mLogger) {
                mLogger->warn("JavaChat: invalid ChatScreenController::addStaticScreenVars target address");
            }
            return;
        }

        mChatStaticVarsVtbl.store(vtbl, std::memory_order_release);
        gOrigChatAddStaticVars.store(nullptr, std::memory_order_release);
        std::atomic_ref<void*>(gOrigChatAddStaticVarsRaw).store(nullptr, std::memory_order_release);

        int const rc = ::ll::memory::hook(
            target,
            reinterpret_cast<::ll::memory::FuncPtr>(&chatAddStaticScreenVarsDetour),
            reinterpret_cast<::ll::memory::FuncPtr*>(&gOrigChatAddStaticVarsRaw),
            ::ll::memory::HookPriority::Normal
        );
        void* const origRaw = std::atomic_ref<void*>(gOrigChatAddStaticVarsRaw).load(std::memory_order_acquire);
        if (rc == 0 && origRaw != nullptr) {
            gOrigChatAddStaticVars.store(reinterpret_cast<AddStaticScreenVarsFn>(origRaw), std::memory_order_release);
            mChatStaticVarsTarget = target;
            mChatStaticVarsHookInstalled.store(true, std::memory_order_release);
            if (mLogger) {
                mLogger->info("JavaChat: dynamic toggle hook ready (ChatScreenController::addStaticScreenVars)");
            }
        } else {
            mChatStaticVarsVtbl.store(nullptr, std::memory_order_release);
            gOrigChatAddStaticVars.store(nullptr, std::memory_order_release);
            std::atomic_ref<void*>(gOrigChatAddStaticVarsRaw).store(nullptr, std::memory_order_release);
            if (mLogger) {
                mLogger->warn("JavaChat: ChatScreenController::addStaticScreenVars hook failed (rc={})", rc);
            }
        }
    } catch (...) {
        mChatStaticVarsAttempted.store(true, std::memory_order_release);
    }
}

void ChatBehaviorHooks::setAutoCloseOnSend(bool enabled) noexcept {
    mAutoCloseOnSend.store(enabled, std::memory_order_relaxed);
    if (!enabled) {
        clearPendingAutoClose();
    }
}

void ChatBehaviorHooks::setDisableAnimations(bool disabled) noexcept {
    mDisableAnimations.store(disabled, std::memory_order_relaxed);
    if (!disabled) {
        mJustExitedChat.store(false, std::memory_order_relaxed);
        mSuppressedHudExit.store(false, std::memory_order_relaxed);
    }
}

void ChatBehaviorHooks::setKeepHudVisibleInChat(bool keep) noexcept {
    mKeepHudVisibleInChat.store(keep, std::memory_order_relaxed);
}

void ChatBehaviorHooks::setSearchMode(bool active) noexcept {
    mSearchMode.store(active, std::memory_order_release);
}

void ChatBehaviorHooks::ensureIgnoreAsTopHook(void const* scenePtr) noexcept {
    try {
        if (!scenePtr) return;
        if (mShutdown.load(std::memory_order_relaxed) || !mEnabled.load(std::memory_order_relaxed)
            || !mKeepHudVisibleInChat.load(std::memory_order_relaxed)) {
            return;
        }
        if (mIgnoreAsTopHookInstalled.load(std::memory_order_acquire)
            || mIgnoreAsTopAttempted.load(std::memory_order_acquire)) {
            return;
        }
        std::lock_guard lock(mIgnoreAsTopMutex);
        if (mShutdown.load(std::memory_order_relaxed) || !mEnabled.load(std::memory_order_relaxed)
            || !mKeepHudVisibleInChat.load(std::memory_order_relaxed)
            || mIgnoreAsTopHookInstalled.load(std::memory_order_relaxed)
            || mIgnoreAsTopAttempted.load(std::memory_order_relaxed)) {
            return;
        }

        // Latch immediately so any failure/mismatch below never retries on subsequent screen transitions.
        mIgnoreAsTopAttempted.store(true, std::memory_order_release);

        auto const idxIgnore   = ::ll::memory::getVtableIndex(&::AbstractScene::ignoreAsTop);
        auto const idxRenderGb = ::ll::memory::getVtableIndex(&::AbstractScene::renderGameBehind);
        auto const idxExit     = ::ll::memory::getVtableIndex(&::AbstractScene::onScreenExit);
        auto const idxEnter    = ::ll::memory::getVtableIndex(&::AbstractScene::onScreenEntrance);
        if (!idxIgnore || !idxRenderGb || !idxExit || !idxEnter) {
            if (mLogger) {
                mLogger->debug("JavaChat: failed to resolve AbstractScene vtable indices; keepHud hook disabled");
            }
            return;
        }

        if (!isReadableRange(scenePtr, sizeof(void*))) {
            return;
        }
        void* const* vtbl = *reinterpret_cast<void* const* const*>(scenePtr);
        size_t const maxIdx = std::max({*idxIgnore, *idxRenderGb, *idxExit, *idxEnter});
        if (!vtbl || !isReadableRange(vtbl, (maxIdx + 1) * sizeof(void*))) {
            return;
        }

        std::array<void const*, 3> const expectedRenderGb{
            ::ll::memory::SymbolView("?renderGameBehind@UIScene@@UEBA_NXZ").resolve(true),
            ::ll::memory::SymbolView("?$renderGameBehind@UIScene@@QEBA_NXZ").resolve(true),
            ::ll::memory::toFuncPtr(&::UIScene::$renderGameBehind),
        };
        std::array<void const*, 3> const expectedExit{
            ::ll::memory::SymbolView("?onScreenExit@UIScene@@UEAAX_N0V?$shared_ptr@VAbstractScene@@@std@@@Z")
                .resolve(true),
            ::ll::memory::SymbolView("?$onScreenExit@UIScene@@QEAAX_N0V?$shared_ptr@VAbstractScene@@@std@@@Z")
                .resolve(true),
            ::ll::memory::toFuncPtr(&::UIScene::$onScreenExit),
        };
        std::array<void const*, 3> const expectedEnter{
            ::ll::memory::SymbolView("?onScreenEntrance@UIScene@@UEAAX_N0@Z").resolve(true),
            ::ll::memory::SymbolView("?$onScreenEntrance@UIScene@@QEAAX_N0@Z").resolve(true),
            ::ll::memory::toFuncPtr(&::UIScene::$onScreenEntrance),
        };

        auto firstNonNull = [](std::array<void const*, 3> const& arr) -> void const* {
            for (void const* p : arr) {
                if (p) return p;
            }
            return nullptr;
        };
        if (!firstNonNull(expectedRenderGb) || !firstNonNull(expectedExit) || !firstNonNull(expectedEnter)) {
            if (mLogger) {
                mLogger->debug("JavaChat: could not resolve UIScene anchors; keepHud hook disabled");
            }
            return;
        }

        if (!matchesAnyAnchor(vtbl[*idxRenderGb], expectedRenderGb)
            || !matchesAnyAnchor(vtbl[*idxExit], expectedExit)
            || !matchesAnyAnchor(vtbl[*idxEnter], expectedEnter)) {
            if (!mLoggedAnchorMismatch.exchange(true, std::memory_order_relaxed) && mLogger) {
                mLogger->debug(
                    "JavaChat: UIScene vtable anchor check did not match (rgb=0x{:x}, exit=0x{:x}, ent=0x{:x}); skipping keepHud hook",
                    reinterpret_cast<uintptr_t>(vtbl[*idxRenderGb]),
                    reinterpret_cast<uintptr_t>(vtbl[*idxExit]),
                    reinterpret_cast<uintptr_t>(vtbl[*idxEnter])
                );
            }
            return;
        }

        void* target = const_cast<void*>(vtbl[*idxIgnore]);
        if (!target || codeAddressesMatch(target, vtbl[*idxRenderGb])
            || codeAddressesMatch(target, vtbl[*idxEnter])) {
            if (mLogger) {
                mLogger->debug("JavaChat: invalid UIScene::ignoreAsTop target address; skipping keepHud hook");
            }
            return;
        }

        gOrigIgnoreAsTop.store(nullptr, std::memory_order_release);
        std::atomic_ref<void*>(gOrigIgnoreAsTopRaw).store(nullptr, std::memory_order_release);

        int const rc = ::ll::memory::hook(
            target,
            reinterpret_cast<::ll::memory::FuncPtr>(&ignoreAsTopDetour),
            reinterpret_cast<::ll::memory::FuncPtr*>(&gOrigIgnoreAsTopRaw),
            ::ll::memory::HookPriority::Normal
        );
        void* const origRaw = std::atomic_ref<void*>(gOrigIgnoreAsTopRaw).load(std::memory_order_acquire);
        if (rc == 0 && origRaw != nullptr) {
            gOrigIgnoreAsTop.store(reinterpret_cast<IgnoreAsTopFn>(origRaw), std::memory_order_release);
            mIgnoreAsTopTarget = target;
            mIgnoreAsTopHookInstalled.store(true, std::memory_order_release);
            if (mLogger) {
                mLogger->info("JavaChat: keepHud hook ready (UIScene::ignoreAsTop)");
            }
        } else {
            gOrigIgnoreAsTop.store(nullptr, std::memory_order_release);
            std::atomic_ref<void*>(gOrigIgnoreAsTopRaw).store(nullptr, std::memory_order_release);
            if (mLogger) {
                mLogger->debug("JavaChat: UIScene::ignoreAsTop hook unavailable (rc={})", rc);
            }
        }
    } catch (...) {
        mIgnoreAsTopAttempted.store(true, std::memory_order_release);
    }
}

bool ChatBehaviorHooks::shouldTreatAsIgnoreTop(void const* scenePtr) const noexcept {
    try {
        if (mShutdown.load(std::memory_order_relaxed) || !mEnabled.load(std::memory_order_relaxed)
            || !mKeepHudVisibleInChat.load(std::memory_order_relaxed) || !scenePtr) {
            return false;
        }
        return static_cast<::UIScene const*>(scenePtr)->equalsScreenName("chat_screen");
    } catch (...) {
        return false;
    }
}

void ChatBehaviorHooks::setChatNavHandler(ChatNavHandler handler) noexcept {
    std::lock_guard lock(mNavMutex);
    mChatNavHandler = std::move(handler);
}

void ChatBehaviorHooks::setChatTextEditAfterHandler(ChatTextEditAfterHandler handler) noexcept {
    std::lock_guard lock(mNavMutex);
    mChatTextEditAfterHandler = std::move(handler);
}

void ChatBehaviorHooks::setChatSearchExitHandler(ChatSearchExitHandler handler) noexcept {
    std::lock_guard lock(mNavMutex);
    mChatSearchExitHandler = std::move(handler);
}

void ChatBehaviorHooks::updateChatInputState(
    void*            displayTextComp,
    void*            chatController,
    InputVisualState state,
    void const*      expectedRenderCtxVtbl
) noexcept {
    try {
        mTrackedDisplayTextComp.store(displayTextComp, std::memory_order_release);
        mTrackedChatCtrl.store(chatController, std::memory_order_release);
        if (expectedRenderCtxVtbl) {
            mTrackedRenderCtxVtbl.store(expectedRenderCtxVtbl, std::memory_order_release);
        }
        std::lock_guard lock(mInputVisualMutex);
        mInputVisualState = std::move(state);
    } catch (...) {
    }
}

void ChatBehaviorHooks::clearChatInputState() noexcept {
    try {
        mSearchMode.store(false, std::memory_order_release);
        mTrackedDisplayTextComp.store(nullptr, std::memory_order_release);
        mTrackedChatCtrl.store(nullptr, std::memory_order_release);
        mTrackedRenderCtxVtbl.store(nullptr, std::memory_order_release);
        std::lock_guard lock(mInputVisualMutex);
        mInputVisualState       = InputVisualState{};
        mCapturedGeom           = CapturedInputGeometry{};
        mLastObservedCaretAtEnd = true;
        mLastObservedText.clear();
    } catch (...) {
    }
}

CapturedInputGeometry ChatBehaviorHooks::consumeCapturedInputGeometry() noexcept {
    std::lock_guard lock(mInputVisualMutex);
    return mCapturedGeom;
}

void ChatBehaviorHooks::clearPendingAutoClose() noexcept {
    mPendingCloseCtrl.store(nullptr, std::memory_order_release);
    mPendingCloseDeadlineMs.store(0, std::memory_order_release);
}

void ChatBehaviorHooks::onScreenEntranceBefore(void const* scenePtr, bool& doScreenTransitions) noexcept {
    try {
        if (mShutdown.load(std::memory_order_relaxed)) return;
        auto const* scene = static_cast<::UIScene const*>(scenePtr);
        if (!scene) return;

        // Belt-and-suspenders: ensure dynamic toggle hooks & HUD binding exist regardless of mEnabled.
        if (scene->equalsScreenName("chat_screen")) {
            if (!mChatStaticVarsHookInstalled.load(std::memory_order_acquire)
                && !mChatStaticVarsAttempted.load(std::memory_order_acquire)
                && scene->mScreenView) {
                ensureChatStaticVarsHook(scene->mScreenView->mController.get());
            }
        } else if (scene->equalsScreenName("hud_screen")) {
            if (!mHudBindingReady.load(std::memory_order_acquire) && scene->mScreenView) {
                onHudControllerCreated(scene->mScreenView->mController.get());
            }
        }

        if (!mEnabled.load(std::memory_order_relaxed)) return;
        if (mKeepHudVisibleInChat.load(std::memory_order_relaxed)) {
            ensureIgnoreAsTopHook(scenePtr);
        }

        bool const disableAnim = mDisableAnimations.load(std::memory_order_relaxed);
        bool const keepHud     = mKeepHudVisibleInChat.load(std::memory_order_relaxed)
                              && mIgnoreAsTopHookInstalled.load(std::memory_order_acquire);
        if (scene->equalsScreenName("chat_screen")) {
            if (disableAnim) {
                doScreenTransitions = false;
            }
            if (keepHud) {
                mSuppressedHudExit.store(true, std::memory_order_release);
            }
        } else if (scene->equalsScreenName("hud_screen")) {
            bool const exitedChat     = mJustExitedChat.exchange(false, std::memory_order_acq_rel);
            bool const skippedHudExit = mSuppressedHudExit.exchange(false, std::memory_order_acq_rel);
            if (exitedChat && skippedHudExit) {
                doScreenTransitions = false;
            }
        }
    } catch (...) {
    }
}

void ChatBehaviorHooks::onScreenExitBefore(
    void const* scenePtr,
    void const* pushedScenePtr,
    bool&       doScreenTransitions
) noexcept {
    try {
        auto const* scene  = static_cast<::UIScene const*>(scenePtr);
        auto const* pushed = static_cast<::AbstractScene const*>(pushedScenePtr);
        if (!scene) return;

        bool const isChat = scene->equalsScreenName("chat_screen");
        if (isChat) {
            clearPendingAutoClose();
            clearChatInputState();
        }
        if (mShutdown.load(std::memory_order_relaxed) || !mEnabled.load(std::memory_order_relaxed)) return;
        if (mKeepHudVisibleInChat.load(std::memory_order_relaxed)) {
            ensureIgnoreAsTopHook(scenePtr);
        }

        bool const disableAnim = mDisableAnimations.load(std::memory_order_relaxed);
        if (isChat) {
            mJustExitedChat.store(true, std::memory_order_release);
            if (disableAnim) {
                doScreenTransitions = false;
            }
        } else if (scene->equalsScreenName("hud_screen")) {
            if (disableAnim && pushed && pushed->equalsScreenName("chat_screen")) {
                mSuppressedHudExit.store(true, std::memory_order_release);
                doScreenTransitions = false;
            } else {
                mSuppressedHudExit.store(false, std::memory_order_release);
            }
        }
    } catch (...) {
    }
}

std::optional<unsigned int> ChatBehaviorHooks::onChatSearchEventBefore(
    void*       controllerPtr,
    void const* screenEventPtr
) noexcept {
    try {
        if (mShutdown.load(std::memory_order_relaxed) || !mEnabled.load(std::memory_order_relaxed)
            || !mSearchMode.load(std::memory_order_acquire)) {
            return std::nullopt;
        }
        if (!controllerPtr || controllerPtr != mTrackedChatCtrl.load(std::memory_order_acquire)) {
            return std::nullopt;
        }
        auto const& ev = *static_cast<::ScreenEvent const*>(screenEventPtr);
        if (ev.type == ::ScreenEventType::TextEditChange) {
            auto const& te = raw(raw(ev.data).textEdit);
            if (te.result == ::TextCharEventResult::EnterPressed) {
                return static_cast<unsigned int>(::ui::ViewRequest::ConsumeEvent);
            }
            return std::nullopt;
        }
        if (ev.type == ::ScreenEventType::ButtonEvent) {
            auto const& btn = raw(raw(ev.data).button);
            if (btn.id == kButtonSendId) {
                return static_cast<unsigned int>(::ui::ViewRequest::ConsumeEvent);
            }
            if (btn.id == kButtonChatMenuCancelId && btn.state == ::ButtonState::Down
                && btn.previousState != ::ButtonState::Down) {
                ChatSearchExitHandler handlerCopy;
                {
                    std::lock_guard lock(mNavMutex);
                    handlerCopy = mChatSearchExitHandler;
                }
                if (handlerCopy) {
                    auto* chatCtrl = static_cast<::ChatScreenController*>(controllerPtr);
                    handlerCopy(*chatCtrl);
                    return static_cast<unsigned int>(::ui::ViewRequest::ConsumeEvent)
                         | static_cast<unsigned int>(::ui::ViewRequest::Refresh);
                }
            }
        }
    } catch (...) {
    }
    return std::nullopt;
}

std::optional<unsigned int> ChatBehaviorHooks::onChatNavButtonBefore(
    void*       controllerPtr,
    void const* screenEventPtr
) noexcept {
    try {
        if (mShutdown.load(std::memory_order_relaxed) || !mEnabled.load(std::memory_order_relaxed)) {
            return std::nullopt;
        }
        if (!controllerPtr || controllerPtr != mTrackedChatCtrl.load(std::memory_order_acquire)) {
            return std::nullopt;
        }
        auto const& ev = *static_cast<::ScreenEvent const*>(screenEventPtr);
        if (ev.type != ::ScreenEventType::ButtonEvent) return std::nullopt;

        auto const& btn = raw(raw(ev.data).button);
        if (btn.state != ::ButtonState::Down) return std::nullopt;

        bool const isNavBtn = (btn.id == kButtonChatAutocompleteId) || (btn.id == kButtonChatAutocompleteBackId)
                           || (btn.id == kButtonChatPrevMsgId) || (btn.id == kButtonChatNextMsgId);
        if (!isNavBtn) return std::nullopt;

        ChatNavHandler handlerCopy;
        {
            std::lock_guard lock(mNavMutex);
            handlerCopy = mChatNavHandler;
        }
        if (!handlerCopy) return std::nullopt;

        auto*      chatCtrl   = static_cast<::ChatScreenController*>(controllerPtr);
        bool const isNewPress = (btn.previousState != ::ButtonState::Down);
        return handlerCopy(*chatCtrl, btn.id, isNewPress);
    } catch (...) {
        return std::nullopt;
    }
}

std::optional<unsigned int> ChatBehaviorHooks::onChatTextEditAfter(
    void* controllerPtr,
    int   textEditResult
) noexcept {
    try {
        if (mShutdown.load(std::memory_order_relaxed) || !mEnabled.load(std::memory_order_relaxed)) {
            return std::nullopt;
        }
        if (!controllerPtr || controllerPtr != mTrackedChatCtrl.load(std::memory_order_acquire)) {
            return std::nullopt;
        }

        ChatTextEditAfterHandler handlerCopy;
        {
            std::lock_guard lock(mNavMutex);
            handlerCopy = mChatTextEditAfterHandler;
        }
        if (!handlerCopy) return std::nullopt;

        auto* chatCtrl = static_cast<::ChatScreenController*>(controllerPtr);
        return handlerCopy(*chatCtrl, textEditResult);
    } catch (...) {
        return std::nullopt;
    }
}

bool ChatBehaviorHooks::shouldHookDisplayText(
    void const* textCompPtr,
    void const* renderContextPtr
) const noexcept {
    if (mShutdown.load(std::memory_order_relaxed) || !mEnabled.load(std::memory_order_relaxed)) return false;
    if (!textCompPtr || textCompPtr != mTrackedDisplayTextComp.load(std::memory_order_acquire)) return false;
    if (renderContextPtr) {
        void const* const expectedVtbl = mTrackedRenderCtxVtbl.load(std::memory_order_acquire);
        if (!expectedVtbl) return false;
        void const* const actualVtbl = *reinterpret_cast<void const* const*>(renderContextPtr);
        if (actualVtbl != expectedVtbl) return false;
    }
    return true;
}

void ChatBehaviorHooks::processDisplayTextAfterRender(
    void*  textCompPtr,
    void*  renderContextPtr,
    size_t beforeCount,
    bool   caretFocused,
    bool   caretBlinkVisible
) noexcept {
    try {
        if (!shouldHookDisplayText(textCompPtr, renderContextPtr) || !renderContextPtr) return;
        auto& mcCtx = *static_cast<::MinecraftUIRenderContext*>(renderContextPtr);
        auto& items = raw(mcCtx.mTextToDraw);
        if (items.empty() || items.size() <= beforeCount || items.size() != beforeCount + 1) return;

        auto& item = items.back();

        std::string_view rawSv;
        auto const&      textVar = raw(item.mText);
        if (auto const* sp = std::get_if<std::string>(&textVar)) {
            rawSv = *sp;
        } else if (auto const* svp = std::get_if<std::string_view>(&textVar)) {
            rawSv = *svp;
        } else {
            return;
        }

        // Copy string & scalar state BEFORE calling mcCtx.drawText (which may reallocate `items`).
        std::string         plainCopy(rawSv);
        RectangleArea const origArea     = raw(item.mArea);
        int const           origCaret    = item.mCaretLocation;
        Font* const         fontPtr      = &item.mFont;
        float const         fontScale    = item.mFontScale;
        mce::Color const    origColor    = raw(item.mColor);
        float const         linePad      = item.mLinePadding;
        ::ui::TextAlignment align        = item.mAlignment;
        bool const          shadow       = item.mShadow;
        bool const          blinkVisible = caretFocused && caretBlinkVisible;

        if (!std::isfinite(fontScale) || fontScale <= 0.0f || fontScale > 16.0f) return;
        if (!std::isfinite(origArea._x0) || !std::isfinite(origArea._y0)
            || !std::isfinite(origArea._x1) || !std::isfinite(origArea._y1)) {
            return;
        }

        size_t const     cpCount = countUtf8Codepoints(plainCopy);
        InputVisualState stateCopy;
        bool             atEnd = true;
        {
            std::lock_guard lock(mInputVisualMutex);
            stateCopy = mInputVisualState;

            size_t const prevCpCount   = countUtf8Codepoints(mLastObservedText);
            bool const   appendedAtEnd =
                mLastObservedCaretAtEnd && !mLastObservedText.empty()
                && plainCopy.size() > mLastObservedText.size()
                && plainCopy.starts_with(mLastObservedText);
            if (plainCopy != mLastObservedText) {
                mLastObservedText       = plainCopy;
                mLastObservedCaretAtEnd = true;
            }
            if (origCaret >= 0) {
                if (appendedAtEnd && static_cast<size_t>(origCaret) == prevCpCount) {
                    mLastObservedCaretAtEnd = true;
                } else {
                    mLastObservedCaretAtEnd = (static_cast<size_t>(origCaret) >= cpCount);
                }
            } else if (blinkVisible) {
                mLastObservedCaretAtEnd = true;
            }
            atEnd = mLastObservedCaretAtEnd;

            mCapturedGeom              = CapturedInputGeometry{};
            mCapturedGeom.valid        = true;
            mCapturedGeom.textOriginX  = origArea._x0;
            mCapturedGeom.textOriginY  = origArea._y0;
            mCapturedGeom.fontScale    = fontScale;
        }

        bool const isSelectAll =
            stateCopy.allSelected && !plainCopy.empty() && (plainCopy == stateCopy.expectedPlainText);
        if (isSelectAll && fontPtr) {
            float const selW  = static_cast<float>(fontPtr->getLineLength(plainCopy, fontScale, false));
            float const selX1 = std::min(origArea._x1, origArea._x0 + selW);
            float const selH  = std::max(9.0f, std::round(10.0f * fontScale));
            float const selY0 = origArea._y0 - 0.5f;
            float const selY1 = std::min(origArea._y1 + 1.0f, selY0 + selH);
            if (selX1 > origArea._x0) {
                std::lock_guard lock(mInputVisualMutex);
                mCapturedGeom.hasSelection  = true;
                mCapturedGeom.selectionRect = Rect{origArea._x0, selY0, selX1, selY1};
            }
            // Hide Bedrock's blinking caret while all text is selected (works for plain text too).
            item.mCaretLocation = -1;
        }

        bool const isSlashPlain =
            !plainCopy.empty() && plainCopy.front() == '/'
            && plainCopy.find("\xC2\xA7") == std::string::npos;
        if (!isSlashPlain || !fontPtr) return;

        std::string coloredToDraw;
        std::string ghostToDraw;
        if (plainCopy == stateCopy.expectedPlainText && stateCopy.enableSyntaxColor
            && !stateCopy.coloredText.empty()) {
            coloredToDraw = stateCopy.coloredText;
            if (stateCopy.enableGhost) {
                ghostToDraw = stateCopy.ghostSuffix;
            }
        } else {
            // 1-frame lag between ChatScreenController::mCurrentMessage and TextComponent::mLabel:
            // compute syntax color & ghost suffix on-the-fly for `plainCopy` so typing fast never flashes white.
            ActiveTokenSpan const plainSpan    = findActiveTokenSpan(plainCopy);
            ActiveTokenSpan const expectedSpan = findActiveTokenSpan(stateCopy.expectedPlainText);
            bool const            sameSlot = !stateCopy.expectedPlainText.empty()
                                          && plainSpan.isSlashCommand == expectedSpan.isSlashCommand
                                          && plainSpan.argIndex == expectedSpan.argIndex
                                          && plainSpan.startByte == expectedSpan.startByte;
            static const std::vector<std::string> kEmptyTokens;
            auto const& tokensForPlain = sameSlot ? stateCopy.suggestionTokens : kEmptyTokens;
            coloredToDraw              = formatJavaCommandSyntax(
                plainCopy, tokensForPlain, stateCopy.hasUsage, stateCopy.knownCommandValid
            );
            if (sameSlot) {
                if (!stateCopy.selectedToken.empty()) {
                    ghostToDraw = computeInlineGhostSuffix(plainCopy, stateCopy.selectedToken);
                }
                if (ghostToDraw.empty()) {
                    for (std::string const& tok : stateCopy.suggestionTokens) {
                        std::string cand = computeInlineGhostSuffix(plainCopy, tok);
                        if (!cand.empty()) {
                            ghostToDraw = std::move(cand);
                            break;
                        }
                    }
                }
            }
        }

        if (!coloredToDraw.empty()) {
            raw(item.mText)     = std::string{};
            item.mCaretLocation = -1;

            mce::Color const baseRgb(origColor.r, origColor.g, origColor.b, 1.0f);
            mcCtx.drawText(
                *fontPtr,
                origArea,
                std::move(coloredToDraw),
                baseRgb,
                origColor.a,
                align,
                TextMeasureData{fontScale, linePad, shadow, false, false, align},
                CaretMeasureData{0, false}
            );

            float const typedW = static_cast<float>(fontPtr->getLineLength(plainCopy, fontScale, false));
            if (!isSelectAll && !ghostToDraw.empty() && caretFocused && atEnd) {
                RectangleArea ghostArea = origArea;
                ghostArea._x0           = origArea._x0 + typedW;
                if (ghostArea._x0 < ghostArea._x1 - 2.0f) {
                    mcCtx.drawText(
                        *fontPtr,
                        ghostArea,
                        std::move(ghostToDraw),
                        mce::Color(128, 128, 128),
                        origColor.a,
                        align,
                        TextMeasureData{fontScale, linePad, shadow, false, false, align},
                        CaretMeasureData{0, false}
                    );
                }
            }

            bool const caretAtEndNow = atEnd || (origCaret < 0) || (static_cast<size_t>(origCaret) >= cpCount);
            if (!isSelectAll && blinkVisible) {
                if (!caretAtEndNow && origCaret >= 0 && static_cast<size_t>(origCaret) < cpCount) {
                    std::string_view prefixSv = prefixUtf8Codepoints(plainCopy, static_cast<size_t>(origCaret));
                    float const      caretX =
                        origArea._x0 + static_cast<float>(fontPtr->getLineLength(prefixSv, fontScale, false));
                    float const caretH = std::max(8.0f, std::round(9.0f * fontScale));
                    std::lock_guard lock(mInputVisualMutex);
                    mCapturedGeom.hasMidCaret  = true;
                    mCapturedGeom.midCaretRect = Rect{caretX, origArea._y0, caretX + 1.0f, origArea._y0 + caretH};
                } else {
                    RectangleArea caretArea = origArea;
                    caretArea._x0           = origArea._x0 + typedW;
                    if (caretArea._x0 < caretArea._x1 - 1.0f) {
                        mcCtx.drawText(
                            *fontPtr,
                            caretArea,
                            std::string("_"),
                            mce::Color(224, 224, 224),
                            origColor.a,
                            align,
                            TextMeasureData{fontScale, linePad, shadow, false, false, align},
                            CaretMeasureData{0, false}
                        );
                    }
                }
            }
        }
    } catch (...) {
    }
}

bool ChatBehaviorHooks::isSendTriggerEvent(void const* screenEventPtr) const noexcept {
    try {
        if (mShutdown.load(std::memory_order_relaxed) || !mEnabled.load(std::memory_order_relaxed)) return false;
        if (!mAutoCloseOnSend.load(std::memory_order_relaxed)) return false;
        auto const& ev = *static_cast<::ScreenEvent const*>(screenEventPtr);
        if (ev.type == ::ScreenEventType::TextEditChange) {
            auto const& te = raw(raw(ev.data).textEdit);
            return te.result == ::TextCharEventResult::EnterPressed;
        }
        if (ev.type == ::ScreenEventType::ButtonEvent) {
            auto const& btn = raw(raw(ev.data).button);
            return btn.id == kButtonSendId && btn.state == ::ButtonState::Down
                && btn.previousState != ::ButtonState::Down;
        }
    } catch (...) {
    }
    return false;
}

void ChatBehaviorHooks::onAfterSendTrigger(void* controllerPtr, unsigned int viewRequestFlags) noexcept {
    try {
        if (mShutdown.load(std::memory_order_relaxed) || !mEnabled.load(std::memory_order_relaxed)) return;
        if (!mAutoCloseOnSend.load(std::memory_order_relaxed)) return;
        if (!controllerPtr) return;
        if ((viewRequestFlags & static_cast<unsigned int>(::ui::ViewRequest::Exit)) != 0) return;

        auto clientRef = ll::service::getClientInstance();
        if (!clientRef) return;
        auto& client = clientRef.value();
        auto  stack  = client.getCurrentSceneStack();
        if (!stack.get().get()) return;
        ::AbstractScene* topScene = stack->getTopScene();
        if (!topScene || !topScene->equalsScreenName("chat_screen")) return;

        auto* uiScene = static_cast<::UIScene*>(topScene);
        if (!uiScene->mScreenView) return;
        if (uiScene->mScreenView->mController.get() != controllerPtr) return;

        auto* chatCtrl = static_cast<::ChatScreenController*>(controllerPtr);
        if (chatCtrl->mIsDevConsole) return;
        if (raw(chatCtrl->mLeaveScreen).mShouldLeave) return;

        if (chatCtrl->mSendMessage) {
            // Bedrock deferred _sendChatMessage() to ChatScreenController::tick(); close once sent.
            mPendingCloseDeadlineMs.store(steadyNowMs() + 1000, std::memory_order_release);
            mPendingCloseCtrl.store(controllerPtr, std::memory_order_release);
        } else {
            chatCtrl->leaveScreen("chat_screen");
        }
    } catch (...) {
    }
}

void ChatBehaviorHooks::pollPendingAutoClose(ScreenView const& screenView) noexcept {
    try {
        if (mForceCloseOnce.exchange(false, std::memory_order_acq_rel)) {
            if (!mShutdown.load(std::memory_order_relaxed)) {
                if (auto* chatCtrl = static_cast<::ChatScreenController*>(screenView.mController.get())) {
                    clearPendingAutoClose();
                    if (!chatCtrl->mIsDevConsole && !raw(chatCtrl->mLeaveScreen).mShouldLeave) {
                        chatCtrl->leaveScreen("chat_screen");
                    }
                }
            }
            return;
        }

        void* pending = mPendingCloseCtrl.load(std::memory_order_acquire);
        if (!pending) return;

        if (mShutdown.load(std::memory_order_relaxed) || !mEnabled.load(std::memory_order_relaxed)
            || !mAutoCloseOnSend.load(std::memory_order_relaxed)) {
            clearPendingAutoClose();
            return;
        }
        if (steadyNowMs() > mPendingCloseDeadlineMs.load(std::memory_order_acquire)) {
            clearPendingAutoClose();
            return;
        }
        if (screenView.mController.get() != pending) {
            clearPendingAutoClose();
            return;
        }

        auto* chatCtrl = static_cast<::ChatScreenController*>(pending);
        if (chatCtrl->mSendMessage) {
            return; // Wait until tick() dispatches _sendChatMessage().
        }
        clearPendingAutoClose();
        if (!chatCtrl->mIsDevConsole && !raw(chatCtrl->mLeaveScreen).mShouldLeave) {
            chatCtrl->leaveScreen("chat_screen");
        }
    } catch (...) {
        clearPendingAutoClose();
    }
}

std::string ChatBehaviorHooks::statusSummary() const {
    char const* keepHudState = isKeepHudHookInstalled()
                                 ? "ready"
                                 : (mIgnoreAsTopAttempted.load(std::memory_order_relaxed) ? "off" : "pending");
    char const* toggleState  = isChatStaticVarsHookInstalled()
                                 ? "ready"
                                 : (mChatStaticVarsAttempted.load(std::memory_order_relaxed)
                                        ? "off"
                                        : (isCreateSceneHookInstalled() ? "pending" : "off"));
    char const* hudBindState = isHudBindingReady()
                                 ? "ready"
                                 : (isHudCtorHookInstalled() ? "pending" : "off");
    return std::string("autoClose=") + (isAutoCloseHookInstalled() ? "ready" : "off")
         + ", noAnim=" + (areAnimHooksInstalled() ? "ready" : "off")
         + ", syntax=" + (isTextRenderHookInstalled() ? "ready" : "off")
         + ", keepHud=" + keepHudState
         + ", toggle=" + toggleState
         + ", hudBind=" + hudBindState;
}

} // namespace javachat
