#pragma once
namespace javachat::android {
// Called under the lifecycle lock. Only a fully prepared mod may be included
// in the launcher's bundled pack sync, which runs between load and enable.
class HudLifecycle {
    bool prepared{};
public:
    template<class Prepare>
    bool load(Prepare prepare) {
        if (!prepared) prepared = prepare();
        return prepared;
    }
    template<class Prepare, class Activate>
    bool enable(Prepare prepare, Activate activate) {
        if (!load(prepare)) return false; // also supports disable -> enable
        activate();
        return true;
    }
    void reset() { prepared = false; }
};
}
