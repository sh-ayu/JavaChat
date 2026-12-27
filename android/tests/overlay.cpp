#include "../src/ChatOverlay.hpp"
#include "../src/Outbox.hpp"
#include <array>
#include <cstdio>
#include <cstdlib>
#include "../src/PackPin.hpp"
#include <memory>
#include <vector>
#define CHECK(x) do { if (!(x)) { std::printf("FAIL line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)
using namespace javachat::android;
using javachat::Rect;
using Touch = HistoryTouch;

struct Node {
    std::array<std::byte, 0xC0> raw{};
    std::vector<std::array<void*, 2>> kids;
    std::string longName;
    tree::Control* c() { return reinterpret_cast<tree::Control*>(raw.data()); }
    Node(std::string name, tree::Point at, tree::Point size, std::uint16_t flags = 0xC) {
        c()->position = at; c()->size = size; c()->flags = flags;
        auto* n = c()->name;
        if (name.size() <= 22) {
            n[0] = std::byte(name.size() << 1);
            std::memcpy(n + 1, name.data(), name.size());
        } else {
            longName = name;
            std::size_t cap = 33, len = name.size(); auto* p = longName.data();
            std::memcpy(n, &cap, 8); std::memcpy(n + 8, &len, 8); std::memcpy(n + 16, &p, 8);
        }
    }
    void add(Node& k) {
        kids.push_back({k.raw.data(), nullptr});
        c()->childrenBegin = reinterpret_cast<std::byte*>(kids.data());
        c()->childrenEnd = c()->childrenBegin + kids.size() * 16;
    }
};

int main() {
    // Frames draw the HUD first, then the chat on top of it.
    HudGate gate;
    CHECK(gate.hudPass());
    CHECK(gate.chatPass());
    for (int i = 0; i < 5; ++i) { CHECK(!gate.hudPass()); CHECK(!gate.chatPass()); }
    CHECK(!gate.hudPass());
    CHECK(gate.hudPass() && gate.hudPass()); // one frame after the chat closed
    CHECK(gate.chatPass());                  // reopened at once: hidden again
    CHECK(!gate.hudPass());

    Touch t;
    Rect const history{0, 0, 100, 100}, candidates{0, 60, 50, 100};
    CHECK(!t.offer(Touch::Down, 0, 10, 10, 0));           // nothing published
    t.publish(history, candidates, 1);
    CHECK(!t.offer(Touch::Down, 0, 10, 80, 0));           // candidates get their taps
    CHECK(!t.offer(Touch::Move, 0, 10, 90, 0) && !t.offer(Touch::Up, 0, 10, 90, 0));
    CHECK(!t.offer(Touch::Down, 0, 10, 150, 0));          // input bar
    CHECK(!t.offer(Touch::Down, 0, 10, 10, 2));           // chat closed: stale area
    CHECK(t.offer(Touch::Down, 3, 10, 10, 0));
    CHECK(!t.offer(Touch::PointerDown, 4, 10, 10, 0));
    CHECK(!t.offer(Touch::Move, 4, 10, 99, 0));
    CHECK(t.offer(Touch::Move, 3, 10, 35, 0));
    CHECK(t.takeLines(10) == 2 && t.takeLines(10) == 0);  // finger down: older
    CHECK(t.offer(Touch::Move, 3, 10, 0, 0));
    CHECK(t.takeLines(10) == -3);
    CHECK(t.takeLines(0) == 0);
    CHECK(t.offer(Touch::Up, 3, 10, 0, 5));               // release stays ours after closing
    CHECK(!t.offer(Touch::Up, 3, 10, 0, 5));
    t.publish(history, {}, 1);
    CHECK(t.offer(Touch::Down, 0, 10, 80, 0));

    // Scrolling cannot leave the history at either end.
    javachat::ChatHistory h;
    javachat::ChatConfig cfg;
    CHECK(needsArgument("/g","/gamemode") && needsArgument("/gamemode","/gamemode"));
    CHECK(!needsArgument("/gamemode ","/gamemode creative") && !needsArgument("/g","/gamemode "));
    CHECK(!previewable(" /gamemode") && !previewable("  ") && previewable("hello"));
    Outbox pending;
    WorldQueue wq;
    wq.enter();
    auto token = wq.current();
    CHECK(wq.needsName(token) && !wq.setName(token,"") && !wq.setName(token,"bad\nname"));
    CHECK(wq.setName(token,"My Name") && !wq.needsName(token));
    wq.push(token,{"first",0,-1});
    std::deque<Pending> firstBatch;
    CHECK(wq.take(token,firstBatch) && firstBatch.size()==1);
    pending.sent(firstBatch.front());
    CHECK(pending.view(h,0,cfg).entries().back().rawText=="<My Name> first");
    pending.received("<Other> first");
    CHECK(pending.view(h,0.1,cfg).size()==1);
    pending.received("<My Name> first");
    CHECK(pending.view(h,0.2,cfg).size()==0);
    wq.leave();
    wq.enter();
    CHECK(!wq.setName(token,"stale") && wq.needsName(wq.current()));
    wq.push(wq.current(),{"hello",1,-1});
    firstBatch.clear();
    CHECK(wq.take(wq.current(),firstBatch) && firstBatch.front().localName.empty());
    pending.clear();
    std::puts("PASS first send with player name, echo, world switch");
    pending.sent({"hello",1,-1});
    CHECK(pending.view(h,1,cfg).size()==1 && h.size()==0);
    CHECK(pending.view(h,1,cfg).entries().back().rawText == "hello");
    pending.received("<other> shello");
    CHECK(pending.view(h,1.1,cfg).size()==1);
    pending.received("<me> hello");
    h.pushMessage("<me> hello",1.3,cfg,1);
    CHECK(pending.view(h,1.3,cfg).size()==1 && pending.view(h,1.3,cfg).entries().back().rawText=="<me> hello");
    pending.sent({"not delivered",2,-1});
    CHECK(pending.view(h,2,cfg).entries().back().rawText == "<me> not delivered");
    pending.received("<other> not delivered");
    CHECK(pending.view(h,2,cfg).size()==2 && pending.view(h,4,cfg).size()==1);
    pending.sent({"old world",5,-1});
    pending.clear();
    h.clear();
    CHECK(!pending.view(h,5,cfg).size());
    std::puts("PASS immediate local preview, echo, timeout, world reset, gamemode separator");
    for (int i = 0; i < 60; ++i) h.pushMessage("m" + std::to_string(i), i, cfg, 1);
    auto view = [&] { return h.buildView(543, 127, true, 60, cfg, [](std::string_view s) { return float(s.size()); }); };
    CHECK(view().lines.back().text == "m59");
    h.scrollBy(-500);
    CHECK(view().lines.back().text == "m59" && view().panelRect.y1 <= 127);
    h.scrollBy(5000);
    CHECK(view().lines.front().text == "m0" && view().panelRect.y0 >= 0);
    h.scrollToBottom();
    CHECK(view().showScrollbar && view().lines.back().bgAlpha > 0);

    // The box follows the longest visible line and never exceeds the full width.
    CHECK(textWidth("<rte5tes> test [x2]", 1) == 96); // measured on the device (2026-12-16 screenshot)
    CHECK(textWidth("\xC2\xA7lab\xC2\xA7rc", 1) == javachat::estimateTextWidth("abc", 1) + 2 && textWidth("@~", 1) == 14);
    auto closed = [&](char const* s) {
        javachat::ChatHistory one;
        one.pushMessage(s, 0, cfg, 1);
        return boxRight(one.buildView(543, 244, false, 1, cfg, [](std::string_view t) { return textWidth(t, 1); }), 1);
    };
    CHECK(closed("abc") == 2 + 2 + 18 + 3);
    std::string const longText(200, 'a');
    CHECK(closed(longText.c_str()) > 300 && closed(longText.c_str()) <= 322);

    Node list("autocomplete_commands_panel", {2, 0}, {160, 64}), blank("autocomplete_button", {2, 0}, {160, 16}, 0),
        filled("autocomplete_button", {2, 16}, {160, 16}), empty("autocomplete_commands_panel", {2, 0}, {160, 64});
    empty.add(blank);
    CHECK(!tree::candidatesShown(empty.c()) && !tree::candidatesShown(nullptr));
    list.add(blank); list.add(filled);
    CHECK(tree::candidatesShown(list.c()));
    Node first("bg",{2,16},{50,16}), last("bg",{2,48},{95,16}), label("word",{4,16},{40,10});
    first.add(label); last.add(label); list.add(first); list.add(last);
    Rect bounds{};
    tree::candidateBounds(list.c(),bounds);
    CHECK(bounds.x0==2 && bounds.x1==97 && bounds.y0==16 && bounds.y1==64);

    Node root("chat.chat_screen", {0, 0}, {543, 244}), content("content_with_a_name_over_22", {0, 0}, {543, 244}),
        bar("chat_bottom_panel", {0, 111}, {543, 16}), hidden("messages_panel", {0, 0}, {9, 9}, 0),
        inner("deep", {1, 1}, {1, 1}), stale("stale", {5, 5}, {5, 5}, 0xD);
    hidden.add(inner);
    content.add(hidden); content.add(stale); content.add(bar);
    root.add(content);
    Rect r;
    CHECK(tree::screenName(root.c()) == "chat_screen" && tree::screenName(nullptr).empty());
    CHECK(tree::find(root.c(), "content_with_a_name_over_22") == content.c());
    CHECK(tree::rect(tree::find(root.c(), "chat_bottom_panel"), r) && r.y0 == 111 && r.y1 == 127);
    CHECK(!tree::find(root.c(), "deep") && !tree::find(root.c(), "messages_panel"));
    CHECK(!tree::rect(tree::find(root.c(), "stale"), r) && !tree::rect(nullptr, r));
    // Resource pack order: the server's packs come first, then the player's.
    namespace pk = javachat::android::packs;
    using Item = std::array<std::uint64_t, pk::InstanceSize / 8>;
    auto item = [](pk::Id id) { Item i{}; i[0] = id.high; i[1] = id.low; return i; };
    auto stack = [](std::vector<Item>& v) {
        auto* p = reinterpret_cast<std::byte*>(v.data());
        return pk::Stack{nullptr, p, p + v.size() * sizeof(Item), nullptr};
    };
    auto id = [](std::byte const* p) { pk::Id i; std::memcpy(&i, p, sizeof(i)); return i; };
    std::vector<Item> full, own{item({7, 7}), item(pk::UiPack)};
    int calls = 0;
    auto run = [&] {
        auto f = stack(full); auto const g = stack(own);
        return pk::pin(f, g, id, [&](pk::Stack& s, std::byte const* p) {
            ++calls;
            Item copy; std::memcpy(&copy, p, sizeof(copy));
            full.insert(full.begin(), copy); s = stack(full);
        }, [&](pk::Stack& s) {
            for (std::size_t i = 1; i < full.size(); ++i) if (full[i] == full[0]) { full.erase(full.begin() + i); break; }
            s = stack(full);
        });
    };
    full = {item({1, 1}), item({2, 2}), item({7, 7}), item(pk::UiPack), item({9, 9})};
    CHECK(run() == 3 && calls == 1 && full.size() == 5);
    CHECK(full[0] == item(pk::UiPack) && full[1] == item({1, 1}) && full[4] == item({9, 9}));
    CHECK(pk::isUiPack({0x444997ccb00feb10, 0x9f9e52f8e9b702bd}) && !pk::isUiPack({pk::UiPack.high, 0}));
    CHECK(run() == 0 && calls == 1);              // already on top
    full = {item({1, 1})};
    CHECK(run() == -1 && calls == 1 && full.size() == 1); // switched off by the server
    full.clear();
    CHECK(run() == -1);
    std::uint32_t const code[]{0x9400d1d9u, 0x97fffffeu, 0xd503201fu};
    auto const at = reinterpret_cast<std::uintptr_t>(code);
    CHECK(pk::callTarget(at) == at + 0x34764 && pk::callTarget(at + 4) == at + 4 - 8 && !pk::callTarget(at + 8));
    std::puts("PASS HUD gate, touch ownership, scroll limits, control tree");
}
