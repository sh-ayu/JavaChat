#include "NativeHooks.h"
#include "ChatTransitions.h"

#include "core/ChatFormatter.h"
#include "core/ChatHistory.h"
#include "core/CommandSuggestions.h"

#include "MinHook.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include "Trace.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <deque>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace standalone {
namespace {

struct PeSection {
    uintptr_t start = 0;
    size_t    size  = 0;
};

struct PeImage {
    uintptr_t base = 0;
    PeSection text{};
    PeSection rdata{};
    PeSection pdata{};
};

bool parseHostPe(PeImage& out) noexcept {
    HMODULE mod = GetModuleHandleW(nullptr);
    if (!mod) return false;
    auto const base = reinterpret_cast<uintptr_t>(mod);
    auto const* dos = reinterpret_cast<IMAGE_DOS_HEADER const*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
    auto const* nt = reinterpret_cast<IMAGE_NT_HEADERS64 const*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return false;

    out.base = base;
    auto const* sec = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
        char name[9]{};
        std::memcpy(name, sec[i].Name, 8);
        uintptr_t const va = base + sec[i].VirtualAddress;
        size_t const    sz = sec[i].Misc.VirtualSize ? sec[i].Misc.VirtualSize : sec[i].SizeOfRawData;
        if (std::strcmp(name, ".text") == 0) out.text = {va, sz};
        else if (std::strcmp(name, ".rdata") == 0) out.rdata = {va, sz};
        else if (std::strcmp(name, ".pdata") == 0) out.pdata = {va, sz};
    }
    return out.text.start != 0 && out.rdata.start != 0 && out.pdata.start != 0;
}

bool inSection(PeSection const& s, uintptr_t addr) noexcept {
    return s.start != 0 && addr >= s.start && addr < s.start + s.size;
}

uintptr_t findFuncStart(PeImage const& pe, uintptr_t addr) noexcept {
    if (addr < pe.base) return 0;
    uint32_t const rva   = static_cast<uint32_t>(addr - pe.base);
    auto const*    table = reinterpret_cast<RUNTIME_FUNCTION const*>(pe.pdata.start);
    size_t const   count = pe.pdata.size / sizeof(RUNTIME_FUNCTION);
    size_t         lo    = 0;
    size_t         hi    = count;
    while (lo < hi) {
        size_t const mid = lo + (hi - lo) / 2;
        if (rva < table[mid].BeginAddress) {
            hi = mid;
        } else if (rva >= table[mid].EndAddress) {
            lo = mid + 1;
        } else {
            return pe.base + table[mid].BeginAddress;
        }
    }
    return 0;
}

uintptr_t findBytes(PeSection const& s, uint8_t const* needle, size_t len, size_t fromOffset = 0) noexcept {
    if (!s.start || len == 0 || fromOffset + len > s.size) return 0;
    auto const* p   = reinterpret_cast<uint8_t const*>(s.start);
    size_t const end = s.size - len;
    for (size_t i = fromOffset; i <= end; ++i) {
        if (p[i] == needle[0] && std::memcmp(p + i, needle, len) == 0) {
            return s.start + i;
        }
    }
    return 0;
}

bool isReadable(void const* ptr, size_t len) noexcept {
    if (!ptr || len == 0) return false;
    auto const addr = reinterpret_cast<uintptr_t>(ptr);
    if (addr < 0x10000u) return false;
    MEMORY_BASIC_INFORMATION mbi{};
    if (VirtualQuery(ptr, &mbi, sizeof(mbi)) != sizeof(mbi)) return false;
    if (mbi.State != MEM_COMMIT) return false;
    if ((mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0) return false;
    constexpr DWORD kReadable = PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READ
                              | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
    if ((mbi.Protect & kReadable) == 0) return false;
    auto const regionEnd = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
    return (addr + len) <= regionEnd;
}

// ABI-matched MSVC x64 release std::string (32 bytes, SSO threshold 15).
struct MsvcString {
    union {
        char        buf[16];
        char const* ptr;
    };
    size_t size;
    size_t cap;

    static MsvcString makeEmpty() noexcept {
        MsvcString s{};
        s.buf[0] = '\0';
        s.size   = 0;
        s.cap    = 15;
        return s;
    }

    bool readSafe(std::string& out) const noexcept {
        if (size == 0) {
            out.clear();
            return true;
        }
        if (size > 8192 || cap < 15 || size > cap) return false;
        char const* data = (cap >= 16) ? ptr : buf;
        if (!isReadable(data, size)) return false;
        try {
            out.assign(data, size);
            return true;
        } catch (...) {
            return false;
        }
    }
};

struct RectangleArea {
    float x0, x1, y0, y1;
};

struct Color {
    float r, g, b, a;
};

struct TextMeasureData {
    float    fontScale;
    float    linePadding;
    bool     renderShadow;
    bool     showColorSymbol;
    bool     hideHyphen;
    uint32_t alignment;
};

struct CaretMeasureData {
    int  position;
    bool shouldRender;
};

// Resolved native targets
struct ResolvedTargets {
    // ChatScreenController
    uintptr_t sendChatMessageFn          = 0;
    uintptr_t chatTickFn                 = 0;
    uintptr_t chatUpdateTextFn           = 0;
    uintptr_t chatCancelVtbl             = 0;
    uintptr_t chatCancelInvoke           = 0;
    uintptr_t chatAutoCompleteInvoke     = 0;
    uintptr_t chatOnOpenFn               = 0;
    uintptr_t chatDtorFn                 = 0;

    // GuiData::_addMessage(GuiMessage, ProfanityFilterContext)
    uintptr_t guiAddMessageFn          = 0;

    // MinecraftUIRenderContext
    uintptr_t renderCtxVtbl            = 0;
    uintptr_t renderCleanupFn          = 0;
    uintptr_t renderDrawTextSvFn       = 0;
    uintptr_t renderDrawTextStrFn      = 0;
    uintptr_t renderFlushTextFn        = 0;
    uintptr_t renderFillRectFn         = 0;
    uintptr_t renderGetFullClipFn      = 0;
};

// Locate MinecraftUIRenderContext vtable via getTextAlpha / setTextAlpha pair.
bool resolveRenderContext(PeImage const& pe, ResolvedTargets& out) noexcept {
    uint8_t const getPat[4] = {0xF3, 0x0F, 0x10, 0x41}; // movss xmm0, [rcx + off]
    size_t        off       = 0;
    uintptr_t     foundVtbl = 0;
    int           matches   = 0;

    while (true) {
        uintptr_t const hit = findBytes(pe.text, getPat, sizeof(getPat), off);
        if (!hit) break;
        off = static_cast<size_t>(hit - pe.text.start) + 1;
        if (hit + 6 > pe.text.start + pe.text.size) break;
        auto const* bytes = reinterpret_cast<uint8_t const*>(hit);
        if (bytes[5] != 0xC3) continue;
        uint8_t const fieldOff = bytes[4];
        if (fieldOff < 0x20 || fieldOff > 0x60) continue;

        uint8_t fnBytes[8];
        std::memcpy(fnBytes, &hit, 8);
        size_t roff = 0;
        while (true) {
            uintptr_t const rhit = findBytes(pe.rdata, fnBytes, 8, roff);
            if (!rhit) break;
            roff = static_cast<size_t>(rhit - pe.rdata.start) + 8;
            if (rhit < pe.rdata.start + 16 || rhit + 16 > pe.rdata.start + pe.rdata.size) continue;
            uintptr_t const nextFn = *reinterpret_cast<uintptr_t const*>(rhit + 8);
            if (!inSection(pe.text, nextFn) || nextFn + 6 > pe.text.start + pe.text.size) continue;
            auto const* nb = reinterpret_cast<uint8_t const*>(nextFn);
            if (nb[0] == 0xF3 && nb[1] == 0x0F && nb[2] == 0x11 && nb[3] == 0x49 && nb[4] == fieldOff
                && nb[5] == 0xC3) {
                foundVtbl = rhit - 16;
                ++matches;
            }
        }
    }

    if (matches != 1 || !foundVtbl) return false;
    auto const* vtbl = reinterpret_cast<uintptr_t const*>(foundVtbl);
    if (!inSection(pe.text, vtbl[5]) || !inSection(pe.text, vtbl[6]) || !inSection(pe.text, vtbl[7])
        || !inSection(pe.text, vtbl[16]) || !inSection(pe.text, vtbl[27]) || !inSection(pe.text, vtbl[30])) {
        return false;
    }

    out.renderCtxVtbl       = foundVtbl;
    out.renderDrawTextSvFn  = vtbl[5];
    out.renderDrawTextStrFn = vtbl[6];
    out.renderFlushTextFn   = vtbl[7];
    out.renderFillRectFn    = vtbl[16];
    out.renderGetFullClipFn = vtbl[27];
    out.renderCleanupFn     = vtbl[30];
    return true;
}

// Locate ChatScreenController::_sendChatMessage, leaveScreen offsets, and ChatScreenController vtable.
bool resolveChatController(PeImage const& pe, ResolvedTargets& out) noexcept {
    // button.send FNV-1a 32-bit hash = 0x9c96df27 (preceded by mov edx, imm32 = 0xBA)
    uint8_t const sendImm[5]   = {0xBA, 0x27, 0xDF, 0x96, 0x9C};
    // button.chat_menu_cancel FNV-1a 32-bit hash = 0x5a9ea4de
    uint8_t const cancelImm[5] = {0xBA, 0xDE, 0xA4, 0x9E, 0x5A};

    uintptr_t const sendSite = findBytes(pe.text, sendImm, sizeof(sendImm));
    if (!sendSite || sendSite < pe.text.start + 0x40) return false;

    // Look backwards within 0x40 bytes for `leaq [rip+disp], rax` (48 8d 05 ...) -> button.send lambda vtable
    auto findPrevLeaRax = [&](uintptr_t site) -> uintptr_t {
        for (size_t back = 7; back <= 0x38; ++back) {
            auto const* p = reinterpret_cast<uint8_t const*>(site - back);
            if (p[0] == 0x48 && p[1] == 0x8D && p[2] == 0x05) {
                int32_t disp = 0;
                std::memcpy(&disp, p + 3, 4);
                uintptr_t const target = (site - back) + 7 + disp;
                if (inSection(pe.rdata, target)) return target;
            }
        }
        return 0;
    };

    uintptr_t const sendLambdaVtbl = findPrevLeaRax(sendSite);
    if (!sendLambdaVtbl) return false;
    uintptr_t const sendLambdaInvoke = reinterpret_cast<uintptr_t const*>(sendLambdaVtbl)[2];
    if (!inSection(pe.text, sendLambdaInvoke)) return false;

    // Inside button.send lambda, the first `call rel32` (0xE8) calls ChatScreenController::_sendChatMessage
    uintptr_t sendChatFn = 0;
    auto const* sp = reinterpret_cast<uint8_t const*>(sendLambdaInvoke);
    for (size_t i = 0; i < 0x30; ++i) {
        if (sp[i] == 0xE8) {
            int32_t disp = 0;
            std::memcpy(&disp, sp + i + 1, 4);
            uintptr_t const target = sendLambdaInvoke + i + 5 + disp;
            if (inSection(pe.text, target)) {
                sendChatFn = target;
                break;
            }
        }
    }
    if (!sendChatFn) return false;
    out.sendChatMessageFn = sendChatFn;

    // Resolve button.chat_menu_cancel lambda nearby
    uintptr_t const searchFrom = (sendSite >= pe.text.start + 0x200) ? (sendSite - 0x200) : pe.text.start;
    uintptr_t const cancelSite = findBytes(pe.text, cancelImm, sizeof(cancelImm),
                                           static_cast<size_t>(searchFrom - pe.text.start));
    if (cancelSite && cancelSite < sendSite) {
        uintptr_t const cancelVtbl = findPrevLeaRax(cancelSite);
        if (cancelVtbl) {
            uintptr_t const cancelInvoke = reinterpret_cast<uintptr_t const*>(cancelVtbl)[2];
            if (inSection(pe.text, cancelInvoke)) {
                out.chatCancelVtbl   = cancelVtbl;
                out.chatCancelInvoke = cancelInvoke;
            }
        }
    }

    // Resolve button.chat_autocomplete (0x22f42a30) nearby
    uint8_t const acImm[5]     = {0xBA, 0x30, 0x2A, 0xF4, 0x22};
    uintptr_t const acSite = findBytes(pe.text, acImm, sizeof(acImm), static_cast<size_t>(searchFrom - pe.text.start));
    if (acSite && acSite < sendSite) {
        if (uintptr_t v = findPrevLeaRax(acSite)) {
            uintptr_t fn = reinterpret_cast<uintptr_t const*>(v)[2];
            if (inSection(pe.text, fn)) {
                out.chatAutoCompleteInvoke = fn;
            }
        }
    }
    // Find ChatScreenController::tick() as the caller of _sendChatMessage outside sendLambdaInvoke
    auto const* tbytes = reinterpret_cast<uint8_t const*>(pe.text.start);
    uintptr_t   tickFn = 0;
    for (size_t i = 0; i + 5 <= pe.text.size; ++i) {
        if (tbytes[i] != 0xE8) continue;
        int32_t disp = 0;
        std::memcpy(&disp, tbytes + i + 1, 4);
        if (pe.text.start + i + 5 + disp != sendChatFn) continue;
        uintptr_t const callerStart = findFuncStart(pe, pe.text.start + i);
        if (callerStart && callerStart != sendLambdaInvoke) {
            tickFn = callerStart;
            break;
        }
    }
    if (tickFn) {
        out.chatTickFn = tickFn;
        uint8_t tickBytes[8];
        std::memcpy(tickBytes, &tickFn, 8);
        uintptr_t const tickSlot = findBytes(pe.rdata, tickBytes, 8);
        if (tickSlot && tickSlot >= pe.rdata.start + 16 && tickSlot + 40 <= pe.rdata.start + pe.rdata.size) {
            auto const* vtbl = reinterpret_cast<uintptr_t const*>(tickSlot - 16); // tick is slot[2]
            if (inSection(pe.text, vtbl[0]) && inSection(pe.text, vtbl[6])) {
                out.chatDtorFn   = vtbl[0];
                out.chatOnOpenFn = vtbl[6];
            }
        }
        // Resolve the shared text-box sync helper called by both tick (mChatTextBoxNeedsUpdate)
        // and _sendChatMessage (after clearing input): large non-CRT function in the call intersection.
        auto collectCalls = [&](uintptr_t fn) {
            std::vector<uintptr_t> targets;
            uintptr_t const begin = findFuncStart(pe, fn);
            if (!begin) return targets;
            uint32_t rva = static_cast<uint32_t>(begin - pe.base);
            auto const* table = reinterpret_cast<RUNTIME_FUNCTION const*>(pe.pdata.start);
            size_t const count = pe.pdata.size / sizeof(RUNTIME_FUNCTION);
            uintptr_t end = begin;
            for (size_t i = 0; i < count; ++i) {
                if (table[i].BeginAddress == rva) {
                    end = pe.base + table[i].EndAddress;
                    break;
                }
            }
            if (!end || end <= begin || end - begin > 0x4000) return targets;
            auto const* code = reinterpret_cast<uint8_t const*>(begin);
            for (size_t i = 0; i + 5 <= end - begin; ++i) {
                if (code[i] != 0xE8) continue;
                int32_t disp = 0;
                std::memcpy(&disp, code + i + 1, 4);
                uintptr_t const target = begin + i + 5 + static_cast<intptr_t>(disp);
                if (inSection(pe.text, target)) targets.push_back(target);
            }
            return targets;
        };
        auto const tickCalls = collectCalls(tickFn);
        auto const sendCalls = collectCalls(sendChatFn);
        uintptr_t sharedFn = 0;
        for (uintptr_t target : tickCalls) {
            if (std::find(sendCalls.begin(), sendCalls.end(), target) == sendCalls.end()) continue;
            uintptr_t const fnBegin = findFuncStart(pe, target);
            if (!fnBegin || fnBegin != target) continue;
            uint32_t const rva = static_cast<uint32_t>(fnBegin - pe.base);
            auto const* table = reinterpret_cast<RUNTIME_FUNCTION const*>(pe.pdata.start);
            size_t const count = pe.pdata.size / sizeof(RUNTIME_FUNCTION);
            size_t fnSize = 0;
            for (size_t i = 0; i < count; ++i) {
                if (table[i].BeginAddress != rva) continue;
                fnSize = table[i].EndAddress - table[i].BeginAddress;
                break;
            }
            if (fnSize < 0x180) continue;
            if (sharedFn && sharedFn != target) {
                sharedFn = 0;
                break;
            }
            sharedFn = target;
        }
        if (sharedFn) out.chatUpdateTextFn = sharedFn;
    }

    return true;
}

// Locate GuiData::_addMessage(GuiMessage, ProfanityFilterContext)
bool resolveGuiAddMessage(PeImage const& pe, ResolvedTargets& out) noexcept {
    // Magic multiplier for sizeof(GuiMessage) == 0x118 (280 bytes) followed nearby by `cmp rax, 0x65` (101)
    uint8_t const magic[8]  = {0x8B, 0xAF, 0xF8, 0x8A, 0xAF, 0xF8, 0x8A, 0xAF};
    uint8_t const cmp101[4] = {0x48, 0x83, 0xF8, 0x65};

    size_t    off     = 0;
    uintptr_t foundFn = 0;
    int       matches = 0;
    while (true) {
        uintptr_t const hit = findBytes(pe.text, magic, sizeof(magic), off);
        if (!hit) break;
        off = static_cast<size_t>(hit - pe.text.start) + 1;
        if (hit + 32 > pe.text.start + pe.text.size) break;
        auto const* p = reinterpret_cast<uint8_t const*>(hit);
        for (size_t j = 8; j + 4 <= 28; ++j) {
            if (std::memcmp(p + j, cmp101, 4) == 0) {
                uintptr_t const fn = findFuncStart(pe, hit);
                if (fn) {
                    foundFn = fn;
                    ++matches;
                }
                break;
            }
        }
    }
    if (matches != 1 || !foundFn) return false;
    out.guiAddMessageFn = foundFn;
    return true;
}

// Runtime state
ResolvedTargets          gTargets{};
javachat::ChatConfig     gConfig{};
std::atomic<bool>        gActive{false};
std::atomic<bool>        gChatOpen{false};
std::atomic<void*>       gActiveChatCtrl{nullptr};
std::atomic<uint32_t>    gInFlight{0};
std::atomic<void const*> gLastClosedScene{nullptr};
std::atomic<void const*> gLastOpenScene{nullptr};
PeSection                gTextSection{};
bool                     gMhInitialized = false;

bool isNamedScene(void const* scene, std::string_view name) noexcept {
    if (!scene || !gTextSection.start || !isReadable(scene, sizeof(void*))) return false;
    void const* vtbl = *reinterpret_cast<void const* const*>(scene);
    if (!vtbl || !isReadable(vtbl, 0x1C8)) return false;
    using EqualsSceneNameFn = bool (*)(void const*, void const*);
    auto fn = *reinterpret_cast<EqualsSceneNameFn const*>(reinterpret_cast<uint8_t const*>(vtbl) + 0x1C0);
    if (!fn || !inSection(gTextSection, reinterpret_cast<uintptr_t>(fn))) return false;
    struct RawStringView { char const* data; size_t size; };
    RawStringView sv{name.data(), name.size()};
    return fn(scene, &sv);
}

struct InFlightGuard {
    InFlightGuard() noexcept { gInFlight.fetch_add(1, std::memory_order_acquire); }
    ~InFlightGuard() noexcept { gInFlight.fetch_sub(1, std::memory_order_release); }
};

struct PendingMessage {
    std::string text;
    double      timestampSec = 0.0;
    int         messageType  = 0;
    uint64_t    localSeq     = 0; // >0: optimistic local entry (remember its ChatHistory id)
    uint64_t    replaceSeq   = 0; // >0: echo replacing the optimistic entry with this seq
};
struct PendingEcho {
    uint64_t    seq = 0;
    std::string message;
    double      expires = 0.0;
};

std::mutex                 gQueueMutex;
std::deque<PendingMessage> gPendingQueue;
std::deque<PendingEcho>    gPendingEchoes; // guarded by gQueueMutex
uint64_t                   gNextEchoSeq = 0; // guarded by gQueueMutex
std::string                gLocalChatName;   // guarded by gQueueMutex
javachat::ChatHistory      gHistory;
void* gQueueOwner{}; // guarded by gQueueMutex
constexpr int kResetWorld = -2;
thread_local std::vector<std::pair<uint64_t, uint64_t>> tLocalEchoEntries; // seq -> ChatHistory entry id
bool readInput(void* ctrl, std::string& cur) noexcept {
    if (!ctrl || !isReadable(ctrl, 0xD80)) return false;
    auto const* msg = reinterpret_cast<MsvcString const*>(reinterpret_cast<uint8_t const*>(ctrl) + 0xD60);
    return msg->readSafe(cur);
}

double nowSec() noexcept {
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}

// Original function pointers
using SendChatMessageFn = void (*)(void* self);
using ChatTickFn        = uint32_t (*)(void* self);
using ChatOnOpenFn      = void (*)(void* self);
using ChatDtorFn        = void* (*)(void* self, unsigned int flags);
using GuiAddMessageFn   = void (*)(void* guiData, void* guiMessage, int profanityFilterContext);
using RenderCleanupFn   = void (*)(void* renderCtx);
using DrawTextSvFn      = void (*)(void* ctx, void* font, RectangleArea const& rect, std::string_view text,
                                   Color const& color, float alpha, uint32_t alignment,
                                   TextMeasureData const& textData, CaretMeasureData const& caretData);
using DrawTextStrFn     = void (*)(void* ctx, void* font, RectangleArea const& rect, MsvcString* text,
                                   Color const& color, float alpha, uint32_t alignment,
                                   TextMeasureData const& textData, CaretMeasureData const& caretData);

SendChatMessageFn gOrigSendChatMessage = nullptr;
ChatTickFn        gOrigChatTick        = nullptr;
ChatOnOpenFn      gOrigChatOnOpen      = nullptr;
ChatDtorFn        gOrigChatDtor        = nullptr;
GuiAddMessageFn   gOrigGuiAddMessage   = nullptr;
RenderCleanupFn   gOrigRenderCleanup   = nullptr;
DrawTextSvFn      gOrigDrawTextSv      = nullptr;
DrawTextStrFn     gOrigDrawTextStr     = nullptr;

thread_local bool                    tInOurDraw               = false;
thread_local float                   tInputTextOriginX        = 2.0f;
thread_local void const*             tChatScene               = nullptr;
thread_local std::deque<std::string> tSyntaxPool;

struct ButtonClosure {
    uintptr_t vtbl;
    void*     controller;
};
using ButtonClosureInvokeFn = uint32_t (*)(ButtonClosure* closure, void* propertyBag);

ButtonClosureInvokeFn gOrigAutoComplete     = nullptr;

uint32_t detourAutoComplete(ButtonClosure* closure, void* bag) {
    InFlightGuard guard;
    void* ctrl = closure ? closure->controller : nullptr;
    std::string before;
    if (ctrl && isReadable(ctrl, 0xDC0)) {
        auto const* msg = reinterpret_cast<MsvcString const*>(reinterpret_cast<uint8_t const*>(ctrl) + 0xD60);
        msg->readSafe(before);
    }
    // Let Bedrock's own Tab handler mutate mCurrentMessage (it cycles through all candidates),
    // then push the new text straight into the UI text box WITHOUT requesting an intellisense
    // refresh, so Bedrock's tab-cycle state stays intact across repeated Tab presses.
    auto result = gOrigAutoComplete ? gOrigAutoComplete(closure, bag) : 0u;
    std::string after;
    if (gActive.load(std::memory_order_acquire) && gChatOpen.load(std::memory_order_acquire)
        && ctrl && isReadable(ctrl, 0xDC0)) {
        auto const* base = reinterpret_cast<uint8_t const*>(ctrl);
        auto const* msg = reinterpret_cast<MsvcString const*>(base + 0xD60);
        if (msg->readSafe(after)) {
            void* model = *reinterpret_cast<void* const*>(base + 0xD48);
            if (gTargets.chatUpdateTextFn && model && isReadable(model, 0x60)) {
                using UpdateTextBoxFn = void (*)(void*, void*);
                reinterpret_cast<UpdateTextBoxFn>(gTargets.chatUpdateTextFn)(
                    model, const_cast<uint8_t*>(base + 0xD60)
                );
            }
        }
    }
    trace::record("ui.tab", result, static_cast<long long>(before.size()), static_cast<long long>(after.size()));
    return result;
}

void detourSendChatMessage(void* self) {
    InFlightGuard guard;
    trace::record("send",gChatOpen.load());
    // Slash commands in normal chat: _sendChatMessage itself calls
    // mScreenModel->leaveScreen(), so invoking the cancel handler afterwards
    // would pop a second screen (hiding the HUD / leaving a black screen).
    bool gameCloses = false;
    bool normalChat = false;
    std::string sentText;
    if (self && isReadable(self, 0xDC0)) {
        auto const* base       = reinterpret_cast<uint8_t const*>(self);
        bool const  devConsole = base[0xDB3] != 0;
        auto const* msg = reinterpret_cast<MsvcString const*>(base + 0xD60);
        if (!devConsole && msg->readSafe(sentText) && !sentText.empty()) {
            if (sentText.front() == '/') gameCloses = true;
            else normalChat = true;
        }
    }
    // GuiData is the sole source of displayed messages, including our own.
    if (gOrigSendChatMessage) {
        gOrigSendChatMessage(self);
        trace::record("send.return");
    }
    if (!gActive.load(std::memory_order_acquire) || !self) return;

    // Display normal chat locally right away; the server echo arrives a few hundred ms later
    // and replaces this entry's text in place instead of appending a duplicate line.
    if (normalChat) {
        try {
            std::lock_guard lock(gQueueMutex);
            double const now = nowSec();
            while (!gPendingEchoes.empty() && gPendingEchoes.front().expires < now) gPendingEchoes.pop_front();
            uint64_t const seq = ++gNextEchoSeq;
            std::string display = gLocalChatName.empty() ? sentText
                                                         : ("<" + gLocalChatName + "> " + sentText);
            gPendingEchoes.push_back(PendingEcho{seq, sentText, now + 20.0});
            if (gPendingEchoes.size() > 16) gPendingEchoes.pop_front();
            if (gPendingQueue.size() >= 200 && gPendingQueue.front().messageType != kResetWorld)
                gPendingQueue.pop_front();
            if (gPendingQueue.size() < 200)
                gPendingQueue.push_back(PendingMessage{std::move(display), now, 1, seq, 0});
            trace::record("local.push", static_cast<long long>(sentText.size()), 1);
        } catch (...) {
        }
    }

    if (!gameCloses) {
        if (!gConfig.autoCloseOnSend || !gTargets.chatCancelVtbl || !gTargets.chatCancelInvoke) return;

        // Invoke ChatScreenController's own button.chat_menu_cancel handler (same path as Esc):
        // calls screenModel->leaveScreen, hides keyboard, and fires ScreenController's leave callback.
        ButtonClosure closure{gTargets.chatCancelVtbl, self};
        auto          cancelFn = reinterpret_cast<ButtonClosureInvokeFn>(gTargets.chatCancelInvoke);
        trace::record("cancel.return", cancelFn(&closure, nullptr));
    } else {
        trace::record("game.close", 1);
    }

    // Switch back to HUD rendering immediately without resetting gLastClosedScene,
    // so the pinned hud_screen renders the new message on the very next frame.
    trace::open = false;
    tChatScene = nullptr;
    gChatOpen.store(false, std::memory_order_release);
    if (gActiveChatCtrl.load(std::memory_order_acquire) == self) {
        gActiveChatCtrl.store(nullptr, std::memory_order_release);
    }
}

bool readCommand(std::string& cur) noexcept {
    void* ctrl = gActiveChatCtrl.load(std::memory_order_acquire);
    return readInput(ctrl,cur) && !cur.empty() && cur.front() == '/';
}

bool isChatInputSlashCommand() noexcept {
    std::string cur;
    return readCommand(cur);
}

uint32_t detourChatTick(void* self) {
    InFlightGuard guard;
    if (gActive.load(std::memory_order_acquire) && self) {
        gActiveChatCtrl.store(self, std::memory_order_release);
    }
    uint32_t dirty = gOrigChatTick ? gOrigChatTick(self) : 0u;
    if (!gActive.load(std::memory_order_acquire) || !gChatOpen.load(std::memory_order_acquire) || !self) {
        return dirty;
    }

    // Bedrock dispatches the real button event after tick. Invoking the closure
    // here duplicates Tab and passes a null event bag to the reverse handler.
    if (trace::enabled) {
        static thread_local double nextTick{};
        static thread_local bool prev{};
        bool const down = (GetAsyncKeyState(VK_TAB) & 0x8000) != 0;
        if (down != prev || nowSec() >= nextTick) {
            trace::record("tick",down,dirty,isChatInputSlashCommand());
            nextTick=nowSec()+0.5;
            prev=down;
        }
    }
    return dirty;
}

void detourChatOnOpen(void* self) {
    InFlightGuard guard;
    trace::record("open",gChatOpen.load());
    if (gActive.load(std::memory_order_acquire)) {
        gLastOpenScene.store(nullptr, std::memory_order_release);
        tChatScene = nullptr;
        gActiveChatCtrl.store(self, std::memory_order_release);
        trace::open = true;
        gChatOpen.store(true, std::memory_order_release);
    }
    if (gOrigChatOnOpen) {
        gOrigChatOnOpen(self);
    }
}

void* detourChatDtor(void* self, unsigned int flags) {
    InFlightGuard guard;
    trace::record("destroy",gChatOpen.load());
    if (gActive.load(std::memory_order_acquire)) {
        trace::open = false;
        tChatScene = nullptr;
        gChatOpen.store(false, std::memory_order_release);
        if (gActiveChatCtrl.load(std::memory_order_acquire) == self) {
            gActiveChatCtrl.store(nullptr, std::memory_order_release);
        }
    }
    return gOrigChatDtor ? gOrigChatDtor(self, flags) : self;
}

void detourGuiAddMessage(void* guiData, void* guiMessage, int profanityFilterContext) {
    InFlightGuard guard;
    trace::record("receive",gChatOpen.load());
    if (gActive.load(std::memory_order_acquire) && guiMessage && isReadable(guiMessage, 0xD8)) {
        auto const* bytes = reinterpret_cast<uint8_t const*>(guiMessage);
        int const   type  = *reinterpret_cast<int const*>(bytes + 0x00);
        // Ignore invalid/out-of-range message types
        if (type >= 0 && type <= 16) {
            std::string text;
            bool        ok = false;
            // Prefer filteredFullString (+0xb0, has_value at +0xd0) when present and non-empty
            if (bytes[0xD0] == 1) {
                auto const* filteredFull = reinterpret_cast<MsvcString const*>(bytes + 0xB0);
                if (filteredFull->readSafe(text) && !text.empty()) ok = true;
            }
            if (!ok) {
                auto const* fullStr = reinterpret_cast<MsvcString const*>(bytes + 0x90);
                if (fullStr->readSafe(text) && !text.empty()) ok = true;
            }
            if (!ok) {
                auto const* msgStr = reinterpret_cast<MsvcString const*>(bytes + 0x08);
                if (msgStr->readSafe(text) && !text.empty()) ok = true;
            }
            trace::record("message",type,ok);
            if (ok && !text.empty()) {
                std::lock_guard lock(gQueueMutex);
                double const now = nowSec();
                bool const left = isDisconnectNotice(type,text);
                if (left || (gQueueOwner && guiData != gQueueOwner)) {
                    gPendingQueue.clear();
                    gPendingQueue.push_back({{},now,kResetWorld});
                    gPendingEchoes.clear();
                }
                gQueueOwner = left ? nullptr : guiData;
                if (!left) {
                    bool matched = false;
                    if (type == 1 && !gPendingEchoes.empty()) {
                        while (!gPendingEchoes.empty() && gPendingEchoes.front().expires < now)
                            gPendingEchoes.pop_front();
                        std::string const plain = javachat::stripFormatting(text);
                        for (auto it = gPendingEchoes.begin(); it != gPendingEchoes.end(); ++it) {
                            if (it->expires < now) continue;
                            auto const& msg = it->message;
                            if (msg.empty() || plain.size() < msg.size()) continue;
                            if (plain.compare(plain.size() - msg.size(), msg.size(), msg) != 0) continue;
                            size_t const prefixLen = plain.size() - msg.size();
                            if (prefixLen > 0 && plain[prefixLen - 1] != ' ' && plain[prefixLen - 1] != '>')
                                continue;
                            std::string username;
                            auto const* userStr =
                                reinterpret_cast<MsvcString const*>(bytes + 0x70);
                            if (userStr->readSafe(username) && !username.empty() && username.size() <= 32) {
                                bool validName = true;
                                for (unsigned char ch : username) {
                                    if (ch < 0x20 || ch == 0x7F) { validName = false; break; }
                                }
                                if (validName) gLocalChatName = username;
                            }
                            uint64_t const seq = it->seq;
                            gPendingEchoes.erase(it);
                            if (gPendingQueue.size() >= 200 && gPendingQueue.front().messageType != kResetWorld)
                                gPendingQueue.pop_front();
                            if (gPendingQueue.size() < 200)
                                gPendingQueue.push_back(PendingMessage{std::move(text), now, type, 0, seq});
                            matched = true;
                            trace::record("local.echo", static_cast<long long>(seq), 1);
                            break;
                        }
                    }
                    if (!matched) {
                        if (gPendingQueue.size() >= 200 && gPendingQueue.front().messageType != kResetWorld)
                            gPendingQueue.pop_front();
                        if (gPendingQueue.size()<200)
                            gPendingQueue.push_back(PendingMessage{std::move(text), now, type});
                    }
                }
            }
        }
    }
    if (gOrigGuiAddMessage) {
        gOrigGuiAddMessage(guiData, guiMessage, profanityFilterContext);
    }
}

void* resolveChatFont(void* renderCtx) noexcept {
    if (!isReadable(renderCtx, 0x120)) return nullptr;
    auto const* base = reinterpret_cast<uint8_t const*>(renderCtx);
    void const* repo = *reinterpret_cast<void const* const*>(base + 0xF8);
    if (repo && isReadable(repo, 0xA0)) {
        auto const* rbase = reinterpret_cast<uint8_t const*>(repo);
        auto const  begin = *reinterpret_cast<uintptr_t const*>(rbase + 0x40);
        auto const  end   = *reinterpret_cast<uintptr_t const*>(rbase + 0x48);
        if (begin && end > begin) {
            size_t const count = (end - begin) / 16; // vector<shared_ptr<Font>>
            // Prefer FontRepository::mDefaultFontId (+0x98, true Mojangles pixel font),
            // matching ChatFontManager's "default" selection.
            size_t const defaultId = *reinterpret_cast<size_t const*>(rbase + 0x98);
            if (defaultId < count) {
                auto const* sp = reinterpret_cast<void* const*>(begin + defaultId * 16);
                if (isReadable(sp, 8) && *sp) return *sp;
            }
            size_t const debugId = *reinterpret_cast<size_t const*>(base + 0x110);
            if (debugId < count) {
                auto const* sp = reinterpret_cast<void* const*>(begin + debugId * 16);
                if (isReadable(sp, 8) && *sp) return *sp;
            }
        }
    }
    // Fallback to mDefaultFont (+0x100)
    return *reinterpret_cast<void* const*>(base + 0x100);
}

struct Popup {
    std::string input;
    std::vector<std::string> raw;
    javachat::CommandSuggestionState state;
    javachat::SuggestionPopupLayout layout;
    bool hasState = false;
};
thread_local Popup popup;
void renderPopup(void* ctx) noexcept;

void clearPopup() noexcept {
    if (popup.hasState) {
        popup.state.reset();
        popup.hasState = false;
    }
    popup.input.clear();
    popup.raw.clear();
    popup.layout = {};
}

bool readAutoCompleteRows(void* ctrl, std::string& input, std::vector<std::string>& raw, bool& pending) noexcept {
    raw.clear();
    if (!ctrl || !isReadable(ctrl, 0xE20)) return false;
    auto const* base = reinterpret_cast<uint8_t const*>(ctrl);
    auto const* msg  = reinterpret_cast<MsvcString const*>(base + 0xD60);
    if (!msg->readSafe(input)) return false;
    pending = base[0xDB5] != 0;
    void const* begin = *reinterpret_cast<void const* const*>(base + 0xE08);
    void const* end   = *reinterpret_cast<void const* const*>(base + 0xE10);
    if (!begin || !end || end <= begin) return true;
    auto const diff = reinterpret_cast<uint8_t const*>(end) - reinterpret_cast<uint8_t const*>(begin);
    if (diff <= 0 || (diff % 0xA0) != 0) return false;
    size_t const count = static_cast<size_t>(diff) / 0xA0;
    if (count > 512 || !isReadable(begin, count * 0xA0)) return false;
    auto const* items = reinterpret_cast<uint8_t const*>(begin);
    raw.reserve(count);
    for (size_t i = 0; i < count; ++i) {
        auto const* sc = reinterpret_cast<MsvcString const*>(items + i * 0xA0);
        std::string text;
        if (sc->readSafe(text) && !text.empty()) raw.push_back(std::move(text));
    }
    return true;
}

void refreshPopup() noexcept {
    try {
        void* ctrl = gActiveChatCtrl.load(std::memory_order_acquire);
        std::string input;
        std::vector<std::string> raw;
        bool pending = false;
        if (!readAutoCompleteRows(ctrl, input, raw, pending) ||
            input.empty() || input.front() != '/') {
            clearPopup();
            return;
        }
        popup.hasState = true;
        popup.input = std::move(input);
        popup.raw   = std::move(raw);
        popup.state.syncFromBedrock(popup.input, popup.raw, pending);
        // Follow the token currently present in the input (e.g. after Bedrock's native Tab cycling)
        // so the popup highlight tracks the selected candidate instead of staying at row 0.
        auto const& items = popup.state.items();
        if (!items.empty()) {
            size_t start = 0;
            size_t pos = popup.input.find_last_of(' ');
            if (pos != std::string::npos) start = pos + 1;
            else if (!popup.input.empty() && popup.input[0] == '/') start = 1;
            std::string_view token(popup.input.data() + start, popup.input.size() - start);
            if (!token.empty()) {
                for (size_t i = 0; i < items.size(); ++i) {
                    if (items[i].size() != token.size()) continue;
                    bool same = true;
                    for (size_t k = 0; k < token.size(); ++k) {
                        char a = items[i][k], b = token[k];
                        if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
                        if (b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
                        if (a != b) { same = false; break; }
                    }
                    if (same) { popup.state.setSelectedIndex(static_cast<int>(i)); break; }
                }
            }
        }
    } catch (...) {
        clearPopup();
    }
}

void drawChatHistory(void* renderCtx, double now, bool chatOpen) noexcept {
    using GetFullClipFn = RectangleArea* (*)(void const* ctx, RectangleArea* out);
    using FillRectFn    = void (*)(void* ctx, RectangleArea const& rect, Color const& color, float alpha);
    using FlushTextFn   = void (*)(void* ctx, float deltaTime, std::optional<float> obfuscateSwitchTime);

    auto getClip = reinterpret_cast<GetFullClipFn>(gTargets.renderGetFullClipFn);
    auto fill    = reinterpret_cast<FillRectFn>(gTargets.renderFillRectFn);
    auto drawSv  = gOrigDrawTextSv ? gOrigDrawTextSv : reinterpret_cast<DrawTextSvFn>(gTargets.renderDrawTextSvFn);
    auto flush   = reinterpret_cast<FlushTextFn>(gTargets.renderFlushTextFn);

    RectangleArea clip{};
    getClip(renderCtx, &clip);
    if (!(clip.x0 == 0.0f && clip.y0 == 0.0f && clip.x1 >= 160.0f && clip.y1 >= 100.0f
          && clip.x1 <= 16384.0f && clip.y1 <= 16384.0f)) {
        return;
    }

    void* font = resolveChatFont(renderCtx);
    if (!font) return;

    auto const view = gHistory.buildView(
        clip.x1,
        clip.y1,
        chatOpen,
        now,
        gConfig,
        [](std::string_view sv) { return javachat::estimateTextWidth(sv, gConfig.fontScale); }
    );
    if (view.lines.empty()) return;

    Color const            kBlack{0.0f, 0.0f, 0.0f, 1.0f};
    Color const            kWhite{1.0f, 1.0f, 1.0f, 1.0f};
    TextMeasureData const  measure{gConfig.fontScale, gConfig.lineSpacing, gConfig.textShadow, false, false, 0u};
    CaretMeasureData const caret{0, false};

    bool const prevDraw = tInOurDraw;
    tInOurDraw = true;
    for (auto const& line : view.lines) {
        RectangleArea box{line.rect.x0, line.rect.x1, line.rect.y0, line.rect.y1};
        if (line.bgAlpha > 0.001f) {
            fill(renderCtx, box, kBlack, line.bgAlpha);
        }
        if (line.textAlpha > 0.001f && !line.text.empty()) {
            box.x0 += 2.0f;
            drawSv(renderCtx, font, box, std::string_view(line.text), kWhite, line.textAlpha, 0u, measure, caret);
        }
    }
    flush(renderCtx, 0.0f, std::nullopt);
    tInOurDraw = prevDraw;
}

void renderChatOverlay(void* renderCtx) noexcept {
    try {
        {
            std::deque<PendingMessage> batch;
            {
                std::lock_guard lock(gQueueMutex);
                if (!gPendingQueue.empty()) batch.swap(gPendingQueue);
            }
            for (auto const& m : batch) {
                trace::record("drain",m.messageType,static_cast<long long>((nowSec()-m.timestampSec)*1000));
                if (m.messageType == kResetWorld) {
                    gHistory.clear();
                    gLastClosedScene.store(nullptr);
                    gLastOpenScene.store(nullptr);
                    tChatScene = nullptr;
                    tLocalEchoEntries.clear();
                    clearPopup();
                    trace::record("world.reset");
                } else if (m.replaceSeq != 0) {
                    bool replaced = false;
                    for (auto it = tLocalEchoEntries.begin(); it != tLocalEchoEntries.end(); ++it) {
                        if (it->first == m.replaceSeq) {
                            replaced = gHistory.replaceMessageText(it->second, m.text);
                            tLocalEchoEntries.erase(it);
                            break;
                        }
                    }
                    if (!replaced) gHistory.pushMessage(m.text, m.timestampSec, gConfig, m.messageType);
                } else {
                    uint64_t const id = gHistory.pushMessage(m.text, m.timestampSec, gConfig, m.messageType);
                    if (m.localSeq != 0 && id != 0) tLocalEchoEntries.push_back({m.localSeq, id});
                }
            }
        }

        bool const   chatOpen = gChatOpen.load(std::memory_order_acquire);
        double const now      = nowSec();

        // Draw strictly once per frame by pinning to a single target UIScene pointer per mode.
        // Without this, cleanup() runs for every active overlay scene (toast/debug/hud/chat)
        // in the same frame and overdraws translucent backgrounds until they turn solid black.
        void const* curScene = nullptr;
        if (isReadable(renderCtx, 0x128)) {
            curScene = *reinterpret_cast<void const* const*>(reinterpret_cast<uint8_t const*>(renderCtx) + 0x120);
        }
        if (!curScene) return;

        if (!chatOpen) {
            clearPopup();
            if (!isNamedScene(curScene, "hud_screen")) return;
            if (!gHistory.hasVisibleClosedMessages(now, gConfig)) return;
            drawChatHistory(renderCtx, now, false);
            return;
        }

        bool const isChatScene = isNamedScene(curScene, "chat_screen")
                              || (tChatScene && curScene == tChatScene);
        if (!isChatScene) return;

        refreshPopup();

        // Hide chat history completely while typing a slash command or viewing command suggestions
        // (matching vanilla Java Edition and LeviLamina JavaChat).
        bool const slash = isChatInputSlashCommand();
        if (!slash) drawChatHistory(renderCtx, now, true);
        renderPopup(renderCtx);
    } catch (...) {
        tInOurDraw = false;
    }
}

bool isChatInputRect(void* renderCtx, RectangleArea const& rect) noexcept {
    if (!gTargets.renderGetFullClipFn) return false;
    using GetFullClipFn = RectangleArea* (*)(void const* ctx, RectangleArea* out);
    auto          getClip = reinterpret_cast<GetFullClipFn>(gTargets.renderGetFullClipFn);
    RectangleArea clip{};
    getClip(renderCtx, &clip);
    if (!(clip.y1 >= 100.0f && clip.y1 <= 16384.0f)) return false;
    // Bottom 12px input bar sits within the bottom 24px of the screen.
    return rect.y0 >= (clip.y1 - 24.0f) && rect.y0 <= clip.y1;
}

void renderPopup(void* ctx) noexcept {
    if (!popup.state.active()) return;
    try {
        auto* font = resolveChatFont(ctx);
        RectangleArea clip{};
        using Clip  = RectangleArea* (*)(void const*, RectangleArea*);
        using Fill  = void (*)(void*, RectangleArea const&, Color const&, float);
        using Flush = void (*)(void*, float, std::optional<float>);
        reinterpret_cast<Clip>(gTargets.renderGetFullClipFn)(ctx, &clip);
        if (!font || !(clip.x1 >= 160 && clip.y1 >= 100 && clip.x1 <= 16384 && clip.y1 <= 16384)) return;
        auto scale = gConfig.fontScale;
        auto width = [scale](std::string_view t) { return javachat::estimateTextWidth(t, scale); };
        popup.layout = popup.state.buildLayout(clip.x1, clip.y1, tInputTextOriginX, scale, width);
        auto const& layout = popup.layout;
        if (!layout.visible) return;
        float pageWidth = 0;
        for (auto const& row : layout.rows) pageWidth = (std::max)(pageWidth, width(row.text));
        auto r = layout.popupRect;
        r.x1 = (std::min)(r.x1, r.x0 + pageWidth + javachat::kPopupPadLeft + javachat::kPopupPadRight + scale);
        auto fill = reinterpret_cast<Fill>(gTargets.renderFillRectFn);
        bool const prevDraw = tInOurDraw;
        tInOurDraw = true;
        fill(ctx, {r.x0, r.x1, r.y0, r.y1}, {0, 0, 0, 1}, javachat::kPopupBgAlpha);
        TextMeasureData measure{scale, 0.f, gConfig.textShadow, false, false, 0u};
        CaretMeasureData caret{0, false};
        for (auto const& row : layout.rows) {
            if (row.rect.y1 > r.y1 || row.rect.y0 < 0) continue;
            RectangleArea box{row.rect.x0 + javachat::kPopupPadLeft, r.x1, row.rect.y0 + scale, row.rect.y1};
            auto color = row.selected ? Color{1, 1, 1.f / 3, 1} : Color{2.f / 3, 2.f / 3, 2.f / 3, 1};
            auto text = std::string_view(row.text);
            while (!text.empty() && width(text) > box.x1 - box.x0) {
                text.remove_suffix(1);
                while (!text.empty() && (static_cast<unsigned char>(row.text[text.size()]) & 0xc0) == 0x80)
                    text.remove_suffix(1);
            }
            if (!text.empty()) gOrigDrawTextSv(ctx, font, box, text, color, 1.f, 0u, measure, caret);
        }
        reinterpret_cast<Flush>(gTargets.renderFlushTextFn)(ctx, 0.f, std::nullopt);
        tInOurDraw = prevDraw;
    } catch (...) { trace::record("popup.error"); }
}

void traceCaret(CaretMeasureData const& original, int mapped, bool shouldRender) noexcept {
    if (!trace::enabled) return;
    static thread_local int lastOrig = -9999;
    static thread_local int lastMapped = -9999;
    if (original.position != lastOrig || mapped != lastMapped) {
        lastOrig = original.position;
        lastMapped = mapped;
        trace::record("caret", original.position, mapped, shouldRender ? 1 : 0);
    }
}

std::string_view utf8Prefix(std::string_view text, int codePoints) noexcept {
    if (codePoints <= 0 || text.empty()) return {};
    size_t i = 0;
    int    count = 0;
    while (i < text.size() && count < codePoints) {
        unsigned char c = static_cast<unsigned char>(text[i]);
        size_t len = 1;
        if ((c & 0xF8) == 0xF0) len = 4;
        else if ((c & 0xF0) == 0xE0) len = 3;
        else if ((c & 0xE0) == 0xC0) len = 2;
        if (i + len > text.size()) len = 1;
        i += len;
        ++count;
    }
    return text.substr(0, i);
}

int measureFontLineLength(void* font, std::string_view text, float fontSize) noexcept {
    if (!font || text.empty() || !isReadable(font, sizeof(void*))) return 0;
    void const* vtbl = *reinterpret_cast<void const* const*>(font);
    if (!vtbl || !isReadable(vtbl, 0x38)) return 0;
    // Font::getLineLength(std::string_view, float, bool) is virtual slot 6 (+0x30).
    using GetLineLengthFn = int (*)(void*, std::string_view, float, bool);
    auto fn = *reinterpret_cast<GetLineLengthFn const*>(reinterpret_cast<uint8_t const*>(vtbl) + 0x30);
    if (!fn || (gTextSection.start && !inSection(gTextSection, reinterpret_cast<uintptr_t>(fn)))) return 0;
    int const width = fn(font, text, fontSize, false);
    if (width < 0 || width > 100000) return 0;
    return width;
}

void queueCustomCaret(
    void*                   ctx,
    void*                   font,
    RectangleArea const&    rect,
    std::string_view        plain,
    TextMeasureData const&  textData,
    CaretMeasureData const& caretData,
    uint32_t                alignment
) noexcept {
    if (!ctx || !font || caretData.position < 0) return;
    std::string_view const prefix = utf8Prefix(plain, caretData.position);
    int width = measureFontLineLength(font, prefix, textData.fontScale);
    if (prefix.empty()) width = 0;
    else if (width <= 0) {
        width = static_cast<int>(javachat::estimateTextWidth(prefix, textData.fontScale));
    }
    RectangleArea caretRect = rect;
    caretRect.x0 += static_cast<float>(width);
    if (caretRect.x0 >= caretRect.x1 - 1.0f) return;
    TextMeasureData td = textData;
    td.showColorSymbol = false;
    Color const caretColor{0.88f, 0.88f, 0.88f, 1.0f};
    CaretMeasureData const noCaret{0, false};
    gOrigDrawTextSv(ctx, font, caretRect, std::string_view("_"), caretColor, 1.0f, alignment, td, noCaret);
}

void detourDrawTextSv(
    void*                   ctx,
    void*                   font,
    RectangleArea const&    rect,
    std::string_view        text,
    Color const&            color,
    float                   alpha,
    uint32_t                alignment,
    TextMeasureData const&  textData,
    CaretMeasureData const& caretData
) {
    InFlightGuard guard;
    if (!gOrigDrawTextSv) return;
    if (gActive.load(std::memory_order_acquire) && gChatOpen.load(std::memory_order_acquire) && !tInOurDraw && ctx
        && isChatInputRect(ctx, rect)) {
        if (isReadable(ctx, 0x128)) {
            tChatScene = *reinterpret_cast<void const* const*>(reinterpret_cast<uint8_t const*>(ctx) + 0x120);
        }
        if (void* pixelFont = resolveChatFont(ctx)) {
            font = pixelFont;
        }
        if (!text.empty()) {
            tInputTextOriginX = rect.x0;
            if (trace::enabled) {
                static thread_local long long lastOrigin = -999999;
                long long const ox = static_cast<long long>(rect.x0 * 100.0f);
                if (ox != lastOrigin) {
                    lastOrigin = ox;
                    trace::record("input.x", ox, static_cast<long long>(rect.y0 * 100.0f));
                }
            }
        }
        CaretMeasureData noCaret = caretData;
        noCaret.position = -1;
        noCaret.shouldRender = false;
        if (!text.empty() && text.front() == '/') {
            try {
                std::string colored = javachat::formatJavaCommandSyntax(text, {}, true, true);
                if (!colored.empty()) {
                    if (tSyntaxPool.size() > 64) tSyntaxPool.clear();
                    tSyntaxPool.push_back(std::move(colored));
                    TextMeasureData td = textData;
                    td.showColorSymbol = false;
                    traceCaret(caretData, caretData.position, caretData.shouldRender);
                    gOrigDrawTextSv(ctx, font, rect, std::string_view(tSyntaxPool.back()), color, alpha, alignment,
                                    td, noCaret);
                    queueCustomCaret(ctx, font, rect, text, textData, caretData, alignment);
                    return;
                }
            } catch (...) {
            }
        }
        gOrigDrawTextSv(ctx, font, rect, text, color, alpha, alignment, textData, noCaret);
        queueCustomCaret(ctx, font, rect, text, textData, caretData, alignment);
        return;
    }
    gOrigDrawTextSv(ctx, font, rect, text, color, alpha, alignment, textData, caretData);
}

void detourDrawTextStr(
    void*                   ctx,
    void*                   font,
    RectangleArea const&    rect,
    MsvcString*             text,
    Color const&            color,
    float                   alpha,
    uint32_t                alignment,
    TextMeasureData const&  textData,
    CaretMeasureData const& caretData
) {
    InFlightGuard guard;
    if (!gOrigDrawTextStr) return;
    if (gActive.load(std::memory_order_acquire) && gChatOpen.load(std::memory_order_acquire) && !tInOurDraw && ctx
        && text && isChatInputRect(ctx, rect)) {
        if (isReadable(ctx, 0x128)) {
            tChatScene = *reinterpret_cast<void const* const*>(reinterpret_cast<uint8_t const*>(ctx) + 0x120);
        }
        if (void* pixelFont = resolveChatFont(ctx)) {
            font = pixelFont;
        }
        std::string plain;
        bool const readable = text->readSafe(plain);
        if (readable && !plain.empty()) tInputTextOriginX = rect.x0;
        if (readable) {
            std::string_view const plainView(plain);
            CaretMeasureData noCaret = caretData;
            noCaret.position = -1;
            noCaret.shouldRender = false;
            if (gOrigDrawTextSv && !plain.empty() && plain.front() == '/') {
                try {
                    std::string colored = javachat::formatJavaCommandSyntax(plain, {}, true, true);
                    if (!colored.empty()) {
                        if (tSyntaxPool.size() > 64) tSyntaxPool.clear();
                        tSyntaxPool.push_back(std::move(colored));
                        TextMeasureData td = textData;
                        td.showColorSymbol = false;
                        traceCaret(caretData, caretData.position, caretData.shouldRender);
                        gOrigDrawTextSv(ctx, font, rect, std::string_view(tSyntaxPool.back()), color, alpha, alignment,
                                        td, noCaret);
                        queueCustomCaret(ctx, font, rect, plainView, textData, caretData, alignment);
                        return;
                    }
                } catch (...) {
                }
            }
            gOrigDrawTextStr(ctx, font, rect, text, color, alpha, alignment, textData, noCaret);
            queueCustomCaret(ctx, font, rect, plainView, textData, caretData, alignment);
            return;
        }
    }
    gOrigDrawTextStr(ctx, font, rect, text, color, alpha, alignment, textData, caretData);
}

void detourRenderCleanup(void* renderCtx) {
    InFlightGuard guard;
    if (gActive.load(std::memory_order_acquire) && renderCtx) {
        renderChatOverlay(renderCtx);
    }
    if (gOrigRenderCleanup) {
        gOrigRenderCleanup(renderCtx);
    }
    tSyntaxPool.clear();
}

bool createAndEnable(uintptr_t target, void* detour, void** orig) noexcept {
    if (!target) return false;
    if (MH_CreateHook(reinterpret_cast<LPVOID>(target), detour, orig) != MH_OK) return false;
    if (MH_EnableHook(reinterpret_cast<LPVOID>(target)) != MH_OK) return false;
    return true;
}

} // namespace

HookInstallReport installNativeHooks(javachat::ChatConfig const& cfg) noexcept {
    HookInstallReport report{};
    gConfig = cfg;

    PeImage pe{};
    if (!parseHostPe(pe)) {
        report.summary = "hooks=skipped(pe)";
        return report;
    }
    gTextSection = pe.text;

    ResolvedTargets t{};
    bool const hasChat   = resolveChatController(pe, t);
    bool const hasAddMsg = resolveGuiAddMessage(pe, t);
    bool const hasRender = resolveRenderContext(pe, t);

    if (!hasChat && !hasAddMsg && !hasRender) {
        report.summary = "hooks=skipped(no-signatures)";
        return report;
    }

    if (!gMhInitialized) {
        if (MH_Initialize() != MH_OK) {
            report.summary = "hooks=failed(mh-init)";
            return report;
        }
        gMhInitialized = true;
    }

    gTargets = t;

    if (hasChat && t.sendChatMessageFn && t.chatCancelVtbl && t.chatCancelInvoke) {
        report.autoCloseReady = createAndEnable(
            t.sendChatMessageFn,
            reinterpret_cast<void*>(&detourSendChatMessage),
            reinterpret_cast<void**>(&gOrigSendChatMessage)
        );
    }
    bool tickOk = false;
    bool acOk   = false;
    if (hasChat && t.chatTickFn) {
        tickOk = createAndEnable(
            t.chatTickFn,
            reinterpret_cast<void*>(&detourChatTick),
            reinterpret_cast<void**>(&gOrigChatTick)
        );
    }
    if (hasChat && t.chatAutoCompleteInvoke) {
        acOk = createAndEnable(
            t.chatAutoCompleteInvoke,
            reinterpret_cast<void*>(&detourAutoComplete),
            reinterpret_cast<void**>(&gOrigAutoComplete)
        );
    }
    if (hasChat && t.chatOnOpenFn && t.chatDtorFn) {
        bool const okOpen = createAndEnable(
            t.chatOnOpenFn,
            reinterpret_cast<void*>(&detourChatOnOpen),
            reinterpret_cast<void**>(&gOrigChatOnOpen)
        );
        bool const okDtor = createAndEnable(
            t.chatDtorFn,
            reinterpret_cast<void*>(&detourChatDtor),
            reinterpret_cast<void**>(&gOrigChatDtor)
        );
        report.chatStateReady = okOpen && okDtor;
    }
    if (hasAddMsg && t.guiAddMessageFn) {
        report.addMessageReady = createAndEnable(
            t.guiAddMessageFn,
            reinterpret_cast<void*>(&detourGuiAddMessage),
            reinterpret_cast<void**>(&gOrigGuiAddMessage)
        );
    }
    if (hasRender && t.renderCleanupFn) {
        report.renderReady = createAndEnable(
            t.renderCleanupFn,
            reinterpret_cast<void*>(&detourRenderCleanup),
            reinterpret_cast<void**>(&gOrigRenderCleanup)
        );
        if (t.renderDrawTextSvFn) {
            createAndEnable(
                t.renderDrawTextSvFn,
                reinterpret_cast<void*>(&detourDrawTextSv),
                reinterpret_cast<void**>(&gOrigDrawTextSv)
            );
        }
        if (t.renderDrawTextStrFn) {
            createAndEnable(
                t.renderDrawTextStrFn,
                reinterpret_cast<void*>(&detourDrawTextStr),
                reinterpret_cast<void**>(&gOrigDrawTextStr)
            );
        }
    }

    gActive.store(true, std::memory_order_release);

    std::ostringstream ss;
    ss << "hooks(autoClose=" << (report.autoCloseReady ? "ok" : "off")
       << ",tick=" << (tickOk ? "ok" : "off")
       << ",ac=" << (acOk ? "ok" : "off")
       << ",chatState=" << (report.chatStateReady ? "ok" : "off")
       << ",addMsg=" << (report.addMessageReady ? "ok" : "off")
       << ",render=" << (report.renderReady ? "ok" : "off")
       << ",box=" << (t.chatUpdateTextFn ? "ok" : "off") << ")";
    report.summary = ss.str();
    return report;
}

void uninstallNativeHooks() noexcept {
    gActive.store(false, std::memory_order_release);
    if (!gMhInitialized) return;
    MH_DisableHook(MH_ALL_HOOKS);
    while (gInFlight.load(std::memory_order_acquire) != 0) {
        std::this_thread::yield();
    }
    MH_Uninitialize();
    gMhInitialized = false;
}

} // namespace standalone
