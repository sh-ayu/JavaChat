#pragma once
#include "core/ChatHistory.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <string_view>

namespace javachat::android {
// Decides whether the closed-chat HUD may be drawn. The chat screen is an own pass of the
// same frame, so the HUD waits for one whole frame without it. This does not depend on when
// the game destroys the previous chat screen.
class HudGate {
    unsigned passes = 2;
public:
    bool hudPass() { return passes >= 2 || ++passes >= 2; }
    // True when the chat was not on screen in the previous frame.
    bool chatPass() {
        bool const opened = passes >= 2;
        passes = 0;
        return opened;
    }
};

// The core estimate plus what the game's font adds: one unit per bold glyph, '@' and '~'.
inline float textWidth(std::string_view s, float fontScale) {
    int extra = 0;
    bool bold = false;
    for (std::size_t i = 0; i < s.size(); ++i) {
        auto const c = static_cast<unsigned char>(s[i]);
        if (c == 0xC2 && i + 2 < s.size() && static_cast<unsigned char>(s[i + 1]) == 0xA7) {
            i += 2;
            if (s[i] == 'l') bold = true;
            else if (s[i] == 'r') bold = false;
            continue;
        }
        if ((c & 0xC0) == 0x80) continue; // rest of a UTF-8 sequence
        extra += bold + (c == '@' || c == '~');
    }
    return estimateTextWidth(s, fontScale) + static_cast<float>(extra) * fontScale;
}

// Right edge of the black box: just past the longest line on screen, at most the full width.
inline float boxRight(ChatViewLayout const& view, float fontScale) {
    float right = 0;
    for (auto const& line : view.lines)
        right = std::max(right, std::min(line.rect.x1, line.rect.x0 + 2 + textWidth(line.text, fontScale) + 3));
    return right;
}

// Drags on the history. The Android UI thread asks who owns a touch, the render thread
// publishes the rectangles (window pixels) and collects the movement.
class HistoryTouch {
    std::mutex mutex;
    Rect area{}, blocked{};
    double until = 0;
    int owner = -1;
    float lastY = 0, moved = 0;
public:
    enum Action { Down = 0, Up = 1, Move = 2, Cancel = 3, PointerDown = 5, PointerUp = 6 };

    void publish(Rect history, Rect candidates, double validUntil) {
        std::lock_guard lock(mutex);
        area = history;
        blocked = candidates;
        until = validUntil;
    }
    void reset() {
        std::lock_guard lock(mutex);
        until = 0;
        owner = -1;
        moved = 0;
    }
    bool offer(int action, int pointer, float x, float y, double now) {
        std::lock_guard lock(mutex);
        switch (action) {
        case Down: owner = -1; [[fallthrough]];
        case PointerDown:
            if (owner >= 0 || now > until || !area.contains(x, y)) return false;
            if (blocked.width() > 0 && blocked.contains(x, y)) return false;
            owner = pointer;
            lastY = y;
            return true;
        case Move:
            if (owner < 0 || pointer != owner) return false;
            if (std::isfinite(y)) { moved += y - lastY; lastY = y; }
            return true;
        case Up: case PointerUp: case Cancel:
            if (owner < 0 || pointer != owner) return false;
            owner = -1;
            return true;
        default: return false;
        }
    }
    // Whole lines to scroll (> 0: older messages). The rest stays for the next frame.
    int takeLines(float linePixels) {
        std::lock_guard lock(mutex);
        if (!(linePixels > 0)) return 0;
        int const lines = static_cast<int>(moved / linePixels);
        moved -= static_cast<float>(lines) * linePixels;
        return lines;
    }
};

// ScreenView / UIControl of 1.26.71.1 arm64. Checked in the library: ScreenView::render reads
// the tree at 0x50, UIControl::getPosition tests bit 0 of 0x18 and returns 0x10.
namespace tree {
struct Point { float x, y; };
struct Control {
    std::byte      weakThis[0x10];
    Point          position;       // absolute, GUI units
    std::uint16_t  flags;          // bit 0: position is stale, bits 2-3: visible
    std::byte      pad[6];
    std::byte      name[0x18];     // std::string
    Point          parentPosition;
    Point          size;
    std::byte      rest[0x48];
    std::byte*     childrenBegin;  // std::vector<std::shared_ptr<UIControl>>
    std::byte*     childrenEnd;
};
static_assert(offsetof(Control, position) == 0x10 && offsetof(Control, flags) == 0x18
              && offsetof(Control, name) == 0x20 && offsetof(Control, size) == 0x40
              && offsetof(Control, childrenBegin) == 0x90);

// libc++ std::string (also readable from the host test).
inline std::string_view text(std::byte const* s) {
    if (!(std::to_integer<unsigned>(s[0]) & 1)) return {reinterpret_cast<char const*>(s) + 1, std::to_integer<std::size_t>(s[0]) >> 1};
    std::size_t size;
    char const* data;
    std::memcpy(&size, s + 8, 8);
    std::memcpy(&data, s + 16, 8);
    return {data, size};
}
inline bool visible(Control const& c) { return (c.flags & 0xC) == 0xC; }

// Depth first, visible controls only.
inline Control const* find(Control const* c, std::string_view name, int depth = 0) {
    if (!c || depth > 32 || !visible(*c)) return nullptr;
    if (text(c->name) == name) return c;
    for (auto* p = c->childrenBegin; p && p < c->childrenEnd; p += 16) {
        Control const* child;
        std::memcpy(&child, p, sizeof(child));
        if (auto* hit = find(child, name, depth + 1)) return hit;
    }
    return nullptr;
}
inline Control const* root(void* view) {
    void* tree;
    std::memcpy(&tree, static_cast<std::byte*>(view) + 0x50, sizeof(tree));
    Control const* control = nullptr;
    if (tree) std::memcpy(&control, static_cast<std::byte*>(tree) + 8, sizeof(control));
    return control;
}
inline bool rect(Control const* c, Rect& out) {
    if (!c || (c->flags & 1)) return false;
    Rect const r{c->position.x, c->position.y, c->position.x + c->size.x, c->position.y + c->size.y};
    if (!std::isfinite(r.x0) || !std::isfinite(r.y0) || !(r.width() > 0 && r.width() < 16384)
        || !(r.height() > 0 && r.height() < 16384)) return false;
    out = r;
    return true;
}
inline std::string_view screenName(Control const* root) {
    if (!root) return {};
    auto const name = text(root->name);
    return name.substr(name.rfind('.') + 1); // "chat.chat_screen" or "chat_screen"
}
// Only span visible text backgrounds. Keep the grid's leading padding transparent
// and leave the game's hit targets and collection indices untouched.
inline void candidateBounds(Control const* c, Rect& bounds, int depth = 0) {
    if (!c || depth > 32 || !visible(*c)) return;
    if (text(c->name) == "bg") {
        Rect r;
        if (rect(c,r) && find(c,"word")) {
            if (bounds.width() <= 0) bounds = r;
            else {
                bounds.x0 = std::min(bounds.x0,r.x0);
                bounds.y0 = std::min(bounds.y0,r.y0);
                bounds.x1 = std::max(bounds.x1,r.x1);
                bounds.y1 = std::max(bounds.y1,r.y1);
            }
        }
        return;
    }
    for (auto* p = c->childrenBegin; p && p < c->childrenEnd; p += 16) {
        Control const* child;
        std::memcpy(&child,p,sizeof(child));
        candidateBounds(child,bounds,depth+1);
    }
}
// The command list has at least one row with text (blank rows hide their button).
inline bool candidatesShown(Control const* root) {
    return find(find(root, "autocomplete_commands_panel"), "autocomplete_button") != nullptr;
}
} // namespace tree
}
