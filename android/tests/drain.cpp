#include "../src/Drain.hpp"
#include <atomic>
#include <cassert>
using namespace std::chrono_literals;
int main() {
    struct Hook { bool installed = true; int tries = 0; } hooks[2];
    std::atomic_uint count{1};
    auto retry = [&](Hook& h) { return ++h.tries == 2 || &h == hooks; };
    using javachat::android::drainHooks;
    assert(!drainHooks(hooks,count,retry,2ms));
    assert(!hooks[0].tries && !hooks[1].tries);
    count = 0;
    assert(drainHooks(hooks,count,retry));
    assert(hooks[0].tries == 1 && hooks[1].tries == 2);
    hooks[1].installed = true;
    assert(!drainHooks(hooks,count,[](Hook&){return false;}));
    assert(!hooks[0].installed && hooks[1].installed);
    assert(!drainHooks(hooks,count,[&](Hook&){count = 1; return true;},2ms));
    count = 0;
    assert(drainHooks(hooks,count,[](Hook&){return false;}));
    hooks[0].installed = hooks[1].installed = true;
    int calls = 0;
    assert(!drainHooks(hooks,count,[&](Hook&) {
        ++calls;
        std::this_thread::sleep_for(10ms);
        return true;
    }, 3ms));
    assert(calls == 1 && !hooks[0].installed && hooks[1].installed);
    assert(drainHooks(hooks,count,[](Hook&){return true;}));
}
