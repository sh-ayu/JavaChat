#pragma once
#include <chrono>
#include <thread>

namespace javachat::android {
// A failed teardown retains installed flags and all callback-owned storage.
// A subsequent disable/unload can retry only the still-attached hooks.
template<class Hooks, class Counter, class Detach>
bool drainHooks(Hooks& hooks, Counter& count, Detach detach,
                std::chrono::milliseconds budget = std::chrono::milliseconds(500)) {
    using namespace std::chrono;
    auto deadline = steady_clock::now() + budget;
    auto drained = [&] {
        while (count.load() != 0) {
            if (steady_clock::now() >= deadline) return false;
            std::this_thread::sleep_for(milliseconds(1));
        }
        return steady_clock::now() < deadline;
    };
    if (!drained()) return false;
    for (int attempt = 0; attempt < 2; ++attempt) {
        bool ok = true;
        for (auto& hook : hooks) {
            if (!hook.installed) continue;
            if (steady_clock::now() >= deadline) return false;
            if (detach(hook)) hook.installed = false;
            else ok = false;
        }
        if (!drained()) return false;
        if (ok) return true;
    }
    return false;
}
}
