#pragma once
#include <atomic>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <utility>

namespace javachat::android {
struct Pending { std::string text; double time; int type; };

class WorldQueue {
    // Odd tokens are live worlds. Leaving invalidates every outstanding producer.
    std::atomic<std::uint64_t> token{0};
    std::mutex mutex;
    std::deque<Pending> messages;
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
    }
    std::uint64_t current() const { return token.load(); }
    void push(std::uint64_t captured, Pending message) {
        std::lock_guard lock(mutex);
        if (!(captured & 1) || captured != current()) return;
        if (messages.size() == 100) messages.pop_front();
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
