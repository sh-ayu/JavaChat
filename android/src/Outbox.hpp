#pragma once
#include "WorldQueue.hpp"
#include "core/ChatHistory.h"
#include "core/ChatFormatter.h"
#include <algorithm>
namespace javachat::android {
inline bool needsArgument(std::string_view before, std::string_view after) {
    return after == "/gamemode" && !before.empty() && after.starts_with(before);
}
inline bool previewable(std::string_view s) {
    auto pos = s.find_first_not_of(" \t\r\n");
    return pos != s.npos && s[pos] != '/' && s.size() <= 4096;
}
// Only the authoritative history is retained. A preview never counts as an accepted message.
class Outbox {
    std::deque<Pending> waiting;
    ChatHistory combined;
    std::string sender;
    int chatType = 1;
    bool dirty = false;
public:
    void clear() { waiting.clear(); sender.clear(); chatType = 1; combined.clear(); dirty = false; }
    void sent(Pending const& msg) {
        if (!msg.localName.empty()) sender = "<" + msg.localName + "> ";
        if (waiting.size() == 8) waiting.pop_front();
        waiting.push_back(msg);
        dirty = true;
    }
    void received(std::string_view raw, int type = 1) {
        if (waiting.empty()) return;
        auto text = stripFormatting(raw);
        auto it = std::find_if(waiting.begin(),waiting.end(),[&](auto const& p) {
            auto body = stripFormatting(p.text);
            return !body.empty() && text.ends_with(body) &&
                (text.size() == body.size() || text[text.size()-body.size()-1] == ' ');
        });
        if (it != waiting.end()) {
            // Reuse only standard <name> echoes, never a server announcement or rank prefix.
            auto body = stripFormatting(it->text);
            auto prefix = text.substr(0,text.size()-body.size());
            if (prefix.starts_with("<") && prefix.ends_with("> ") && prefix.size() >= 4 &&
                prefix.size() <= 67 && prefix.find_first_of("<>\r\n",1) == prefix.size()-2) {
                if (!sender.empty() && sender != prefix) return;
                sender = prefix;
                chatType = type;
            }
            waiting.erase(it);
        }
        dirty = true;
    }
    ChatHistory& view(ChatHistory& history, double now, ChatConfig const& config) {
        while (!waiting.empty() && now - waiting.front().time >= 2.0) {
            waiting.pop_front();
            dirty = true;
        }
        if (waiting.empty()) {
            if (dirty) { combined.clear(); dirty = false; }
            return history;
        }
        if (dirty) {
            combined = history;
            combined.scrollToBottom();
            for (auto const& p : waiting) combined.pushMessage(sender + p.text,p.time,config,chatType);
            dirty = false;
        }
        return combined;
    }
};
}
