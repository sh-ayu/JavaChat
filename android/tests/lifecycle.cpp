#include "../src/HudLifecycle.hpp"
#include <cassert>
int main() {
    javachat::android::HudLifecycle hud;
    int attempts = 0;
    bool active = false;
    auto prepare = [&] { return ++attempts > 1; };
    auto activate = [&] { active = true; };
    assert(!hud.load(prepare)); // launcher must skip the pack on failure
    assert(!active);
    assert(hud.load(prepare));
    assert(!active);
    assert(hud.enable(prepare, activate));
    assert(active && attempts == 2);
    hud.reset();
    active = false;
    assert(!hud.enable([] { return false; }, activate));
    assert(!active);
    assert(hud.enable(prepare, activate));
    assert(active && attempts == 3);
}
