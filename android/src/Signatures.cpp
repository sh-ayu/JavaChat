// Adapted from BedrockTools (MIT, Copyright (c) 2026 RadiantByte). See THIRD_PARTY_NOTICES.md.
#include "Signatures.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstring>
#include <link.h>
#include <string_view>
#include <vector>

namespace javachat::android {
namespace {

struct SignatureDefinition {
    SignatureId      id;
    std::string_view name;
    std::string_view pattern;
};

constexpr std::array<SignatureDefinition, SignatureCount> definitions{{
    {SignatureId::NormalTick, "NormalTick", "? ? ? FC ? ? ? A9 ? ? ? A9 ? ? ? A9 ? ? ? A9 ? ? ? A9 ? ? ? A9 ? ? ? 91 ? ? ? D1 54 D0 3B D5 F3 03 00 AA ? ? ? F9 ? ? ? F8 ? ? ? 39"},
    {SignatureId::LevelDtor, "LevelDtor", "? ? ? D1 ? ? ? A9 ? ? ? A9 ? ? ? A9 ? ? ? A9 ? ? ? 91 56 D0 3B D5 ? ? ? ? ? ? ? 91 ? ? ? F9 F3 03 00 AA ? ? ? 91"},
    {SignatureId::ScreenViewRender, "ScreenViewRender", "? ? ? FC ? ? ? 6D ? ? ? 6D ? ? ? A9 ? ? ? A9 ? ? ? A9 ? ? ? A9 ? ? ? A9 ? ? ? A9 ? ? ? 91 ? ? ? D1 48 D0 3B D5 F3 03 00 AA ? ? ? F9"},
    {SignatureId::ClientInstanceGetGuiScale, "ClientInstanceGetGuiScale", "? ? ? D1 ? ? ? FD ? ? ? A9 ? ? ? A9 ? ? ? 91 54 D0 3B D5 88 16 40 F9 ? ? ? F9 08 00 40 F9 ? ? ? F9"},
    {SignatureId::MinecraftUIRenderContextDrawDebugText, "MinecraftUIRenderContextDrawDebugText", "? ? ? D1 ? ? ? FD ? ? ? A9 ? ? ? A9 ? ? ? A9 ? ? ? A9 ? ? ? A9 ? ? ? 91 5A D0 3B D5 F3 03 00 AA ? ? ? 91 ? ? ? F9 F6 03 06 AA F5 03 05 AA"},
    {SignatureId::GuiDataAddMessage, "GuiDataAddMessage", "? ? ? A9 ? ? ? A9 ? ? ? A9 ? ? ? A9 FD 03 00 91 ? ? ? A9 F4 03 02 2A F3 03 00 AA 1F 01 09 EB ? ? ? 54"},
    {SignatureId::MinecraftUIRenderContextFlushText, "MinecraftUIRenderContextFlushText", "? ? ? D1 ? ? ? 6D ? ? ? 6D ? ? ? 6D ? ? ? 6D ? ? ? A9 ? ? ? A9 ? ? ? A9 ? ? ? A9 ? ? ? A9 ? ? ? A9 ? ? ? 91 54 D0 3B D5 08 40 20 1E"},
    {SignatureId::MinecraftUIRenderContextFillRectangle, "MinecraftUIRenderContextFillRectangle", "? ? ? D1 ? ? ? FD ? ? ? A9 ? ? ? A9 ? ? ? A9 ? ? ? 91 56 D0 3B D5 08 40 20 1E F3 03 02 AA ? ? ? F9 F4 03 01 AA F5 03 00 AA"},
    {SignatureId::MinecraftUIRenderContextGetFullClippingRectangle, "MinecraftUIRenderContextGetFullClippingRectangle", "? ? ? D1 ? ? ? A9 ? ? ? F9 ? ? ? 91 53 D0 3B D5 ? ? ? F9 ? ? ? F8 ? ? ? F9 ? ? ? F9 ? ? ? B4 ? ? ? 39 ? ? ? 36"},
    {SignatureId::MinecraftUIRenderContextFinish, "MinecraftUIRenderContextFinish", "? ? ? A9 ? ? ? A9 ? ? ? A9 ? ? ? A9 ? ? ? A9 FD 03 00 91 ? ? ? F9 ? ? ? 1E"},
    {SignatureId::HudAddChatItem, "HudAddChatItem", "FF 43 02 D1 E8 33 00 FD FD FB 06 A9 F5 3F 00 F9 F4 4F 08 A9 FD A3 01 91 55 D0 3B D5 F3 03 00 AA E0 83 00 91 A8 16 40 F9 08 40 20 1E F4 03 01 AA A8 03 1F F8 ? ? ? 97 ? ? ? ? ? ? ? 91 ? ? ? ? ? ? ? 91 E0 83 00 91 82 00 80 52 ? ? ? 97 ? ? ? ? ? ? ? 91 ? ? ? ? ? ? ? 91 E0 83 00 91 42 01 80 52 ? ? ? 97 62 6E 44 F9 E0 83 00 91"},
    {SignatureId::ComposeFullStack, "ComposeFullStack", "FD 7B BB A9 FA 67 01 A9 F8 5F 02 A9 F6 57 03 A9 F4 4F 04 A9 FD 03 00 91 F4 03 01 AA F9 03 03 AA F8 03 02 AA 96 DE C0 A9 F3 03 01 AA F5 03 00 AA FF 02 16 EB ? ? ? 54 ? ? ? ? F7 22 04 D1 E0 03 17 AA ? ? ? 96 FF 02 16 EB ? ? ? 54 FA 02 5E F8 ? ? ? B4 41 23 00 91 00 00 80 92 ? ? ? 96 ? ? ? B5 48 03 40 F9 E0 03 1A AA 08 09 40 F9 00 01 3F D6 E0 03 1A AA ? ? ? 95 ? ? ? ? 97 02 40 F9 76 0A 00 F9 E0 03 14 AA E1 03 16 AA 22 8F 40 A9 39 7C 90 D2 F9 C1 A7 F2 19 1F DC F2 68 00 02 CB 79 F0 E1 F2 08 FD 43 93 04 7D 19 9B ? ? ? 94 A8 AA 45 39 ? ? ? 34 02 8F 40 A9 E0 03 14 AA"},
    {SignatureId::PackInstanceGetId, "PackInstanceGetId", "FD 7B BF A9 FD 03 00 91 08 70 40 F9 08 01 40 F9 00 05 40 F9 ? ? ? 94 ? ? ? 94 08 04 40 A9 E0 03 08 AA FD 7B C1 A8 C0 03 5F D6"},
    {SignatureId::ChatSend, "ChatSend", "FF 83 02 D1 FD 7B 07 A9 F6 57 08 A9 F4 4F 09 A9 FD C3 01 91 54 D0 3B D5 29 00 80 52 F3 03 00 AA 88 16 40 F9 A8 83 1F F8 E8 C3 00 91 09 A8 28 39 00 E0 27 91"},
    {SignatureId::ChatChoice, "ChatChoice", "FF 83 01 D1 FD 7B 03 A9 F5 23 00 F9 F4 4F 05 A9 FD C3 00 91 54 D0 3B D5 88 16 40 F9 A8 83 1F F8 33 00 40 F9 15 04 40 F9 60 22 00 91"},
    {SignatureId::ChatRefresh, "ChatRefresh", "88 56 6C 39 08 01 00 34 80 F2 44 F9 81 E2 27 91 9F 56 2C 39 3D E3 21 94 28 00 80 52 88 F6 28 39 03 00 00 14"},
}};

constexpr std::size_t instructionSize = sizeof(std::uint32_t);
constexpr std::size_t bucketCount     = 1u << 16;

std::array<std::uintptr_t, SignatureCount> addresses{};

struct FixedByte {
    std::size_t  offset;
    std::uint8_t value;
};

struct Pattern {
    SignatureDefinition const* definition = nullptr;
    std::size_t                size         = 0;
    bool hasAnchor = false;
    std::size_t                anchorOffset = 0;
    std::uint32_t              anchor       = 0;
    std::vector<FixedByte>     fixedBytes;
};

std::uint16_t bucket(std::uint32_t word) { return static_cast<std::uint16_t>(word ^ (word >> 16)); }

// The anchor is the first fully fixed 4-byte instruction; matches are looked up by it.
Pattern compile(SignatureDefinition const& definition) {
    Pattern result{};
    result.definition = &definition;
    std::uint32_t word       = 0;
    unsigned      fixedCount = 0;
    for (auto pattern = definition.pattern; !pattern.empty();) {
        auto const end   = pattern.find(' ');
        auto const token = pattern.substr(0, end);
        if (token != "?") {
            unsigned   value  = 0;
            auto const parsed = std::from_chars(token.data(), token.data() + token.size(), value, 16);
            if (parsed.ec != std::errc{} || parsed.ptr != token.data() + token.size() || value > 0xff) return {};
            result.fixedBytes.push_back({result.size, static_cast<std::uint8_t>(value)});
            word |= value << (8 * (result.size % instructionSize));
            ++fixedCount;
        }
        ++result.size;
        if (result.size % instructionSize == 0) {
            if (fixedCount == instructionSize && !result.hasAnchor) {
                result.hasAnchor = true;
                result.anchor       = word;
                result.anchorOffset = result.size - instructionSize;
            }
            word       = 0;
            fixedCount = 0;
        }
        if (end == std::string_view::npos) break;
        pattern.remove_prefix(end + 1);
    }
    if (result.size % instructionSize != 0) return {};
    return result;
}

struct Scan {
    explicit Scan(std::string_view name) : library(name), buckets(bucketCount) {
        for (auto const& definition : definitions) {
            auto pattern = compile(definition);
            if (pattern.hasAnchor) buckets[bucket(pattern.anchor)].push_back(std::move(pattern));
        }
    }

    void segment(std::uintptr_t start, std::size_t size) {
        auto const* bytes     = reinterpret_cast<std::uint8_t const*>(start);
        auto const  alignment = (instructionSize - start % instructionSize) % instructionSize;
        for (std::size_t offset = alignment; offset + instructionSize <= size; offset += instructionSize) {
            std::uint32_t word;
            std::memcpy(&word, bytes + offset, instructionSize);
            for (auto const& pattern : buckets[bucket(word)]) {
                auto const id = static_cast<std::size_t>(pattern.definition->id);
                if (duplicates[id] || word != pattern.anchor || offset < pattern.anchorOffset) continue;
                auto const first = offset - pattern.anchorOffset;
                if (pattern.size > size - first) continue;
                bool const hits = std::all_of(pattern.fixedBytes.begin(), pattern.fixedBytes.end(), [&](FixedByte const& byte) {
                    return bytes[first + byte.offset] == byte.value;
                });
                if (!hits) continue;
                if (found[id]) {
                    // Ambiguous: refuse to guess between two matches.
                    duplicates[id] = true;
                    found[id]      = 0;
                    continue;
                }
                found[id] = start + first;
            }
        }
    }

    static int module(dl_phdr_info* info, std::size_t, void* data) {
        auto&                  scan     = *static_cast<Scan*>(data);
        std::string_view const path     = info->dlpi_name ? info->dlpi_name : "";
        auto const             filename = path.substr(path.find_last_of('/') + 1);
        if (path != scan.library && filename != scan.library) return 0;
        for (ElfW(Half) index = 0; index < info->dlpi_phnum; ++index) {
            auto const& header = info->dlpi_phdr[index];
            if (header.p_type != PT_LOAD || (header.p_flags & (PF_X | PF_R)) != (PF_X | PF_R)) continue;
            scan.segment(info->dlpi_addr + header.p_vaddr, header.p_filesz);
        }
        return 1;
    }

    std::string_view                             library;
    std::vector<std::vector<Pattern>>            buckets;
    std::array<std::uintptr_t, SignatureCount>   found{};
    std::array<bool, SignatureCount>             duplicates{};
};

} // namespace

bool resolveAll(std::string_view libraryName) {
    Scan scan(libraryName);
    dl_iterate_phdr(Scan::module, &scan);
    addresses = scan.found;
    return std::all_of(addresses.begin(), addresses.end(), [](std::uintptr_t address) { return address != 0; });
}

std::uintptr_t resolve(SignatureId id) noexcept {
    auto const index = static_cast<std::size_t>(id);
    return index < addresses.size() ? addresses[index] : 0;
}

std::string_view signatureName(SignatureId id) noexcept {
    auto const index = static_cast<std::size_t>(id);
    return index < definitions.size() ? definitions[index].name : std::string_view{"?"};
}

} // namespace javachat::android
