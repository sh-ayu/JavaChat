#pragma once
#include <cstddef>
#include <cstdint>

namespace javachat::android::packs {
// ResourcePackStack / PackInstance of 1.26.71.1 arm64 (see NOTES.md, 0.2.10).
struct Stack {
    void*      vtable;
    std::byte* begin; // std::vector<PackInstance>
    std::byte* end;
    std::byte* capacity;
};
static_assert(offsetof(Stack, begin) == 8 && offsetof(Stack, end) == 16);
constexpr std::size_t InstanceSize = 0x108;

struct Id {
    std::uint64_t high, low;
    bool operator==(Id const&) const = default;
};
// header.uuid of resource_pack/JavaChatHud/manifest.json (checked by tests/mobile_ui_test.py)
constexpr Id UiPack{0x10eb0fb0cc974944, 0xbd02b7e9f8529e9f};

// The order in which the game stores the 16 bytes was not proven, so every order counts.
constexpr bool isUiPack(Id id) {
    Id const flipped{__builtin_bswap64(UiPack.high), __builtin_bswap64(UiPack.low)};
    return id == UiPack || id == Id{UiPack.low, UiPack.high} || id == flipped || id == Id{flipped.low, flipped.high};
}

inline std::size_t count(Stack const& s) {
    auto const bytes = s.end - s.begin;
    return s.begin && bytes > 0 && bytes % static_cast<std::ptrdiff_t>(InstanceSize) == 0 ? static_cast<std::size_t>(bytes) / InstanceSize : 0;
}
template<class GetId>
int indexOf(Stack const& s, GetId getId) {
    for (std::size_t i = 0, n = count(s); i < n; ++i)
        if (isUiPack(getId(s.begin + i * InstanceSize))) return static_cast<int>(i);
    return -1;
}
// The game puts a server's packs above the player's own. Moves the UI pack to the front with
// the game's own copy (`insertFront`) and duplicate removal (`removeDuplicates`, keeps the
// first). When the server switched the player's packs off, the pack is not in `full` and
// nothing is changed. Returns the previous index, -1 when absent.
template<class GetId, class InsertFront, class RemoveDuplicates>
int pin(Stack& full, Stack const& global, GetId getId, InsertFront insertFront, RemoveDuplicates removeDuplicates) {
    int const index = indexOf(full, getId);
    if (index <= 0) return index;
    int const own = indexOf(global, getId);
    if (own < 0) return -1;
    insertFront(full, global.begin + static_cast<std::size_t>(own) * InstanceSize);
    removeDuplicates(full);
    return index;
}

// Target of an arm64 `bl` at `address`, 0 for any other instruction.
inline std::uintptr_t callTarget(std::uintptr_t address) {
    auto const word = *reinterpret_cast<std::uint32_t const*>(address);
    if ((word & 0xFC000000u) != 0x94000000u) return 0;
    auto const offset = static_cast<std::int32_t>(word << 6) >> 4;
    return address + static_cast<std::intptr_t>(offset);
}
}
