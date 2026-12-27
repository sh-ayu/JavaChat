#pragma once
#include <atomic>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <utility>
#include <string_view>

namespace javachat::android {
struct Pending { std::string text; double time; int type; std::string localName{}; };

class WorldQueue {
    // Odd tokens are live worlds. Leaving invalidates every outstanding producer.
    std::atomic<std::uint64_t> token{0};
    std::mutex mutex;
    std::deque<Pending> messages;
    std::string localName;
    std::atomic<std::uint64_t> namedWorld{0};
public:
    void enter() {
        auto value = token.load();
        if (!(value & 1)) token.compare_exchange_strong(value, value + 1);
    }
    void leave() {
        std::lock_guard lock(mutex);
        auto value = current();
        while (!token.compare_exchange_weak(value, (value | 1) + 1)) {}
        messages.clear();
        localName.clear();
        namedWorld = 0;
    }
    bool needsName(std::uint64_t world) const {
        return (world & 1) && namedWorld.load() != world;
    }
    bool setName(std::uint64_t world, std::string_view name) {
        if (name.empty() || name.size() > 64 || name.find_first_not_of(' ') == name.npos ||
            name.find_first_of("<>") != name.npos || name.find("\xc2\xa7") != name.npos) return false;
        for (unsigned char c : name) if (c < 32 || c == 127) return false;
        std::lock_guard lock(mutex);
        if (world != current() || !needsName(world)) return false;
        localName.assign(name);
        namedWorld = world;
        return true;
    }
    std::uint64_t current() const { return token.load(); }
    void push(std::uint64_t captured, Pending message) {
        std::lock_guard lock(mutex);
        if (!(captured & 1) || captured != current()) return;
        if (messages.size() == 100) messages.pop_front();
        if (message.type == -1) message.localName = localName;
        messages.push_back(std::move(message));
    }
    bool take(std::uint64_t captured, std::deque<Pending>& batch) {
        std::lock_guard lock(mutex);
        if (!(captured & 1) || captured != current()) return false;
        if (!messages.empty()) batch.swap(messages);
        return true;
    }
};
}
