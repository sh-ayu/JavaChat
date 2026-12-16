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
    {SignatureId::ChatScreenDtor, "ChatScreenDtor", "? ? ? A9 ? ? ? F9 ? ? ? A9 FD 03 00 91 ? ? ? ? ? ? ? 91 F3 03 00 AA ? ? ? 91 ? ? ? F9 ? ? ? F9 ? ? ? 91 ? ? ? ? ? ? ? F9 ? ? ? F9"},
    {SignatureId::ChatScreenOpen, "ChatScreenOpen", "? ? ? D1 ? ? ? A9 ? ? ? A9 ? ? ? A9 ? ? ? 91 56 D0 3B D5 F3 03 00 AA ? ? ? F9 ? ? ? F8 ? ? ? F9 ? ? ? ? F5 03 00 AA ? ? ? ? ? ? ? 91 ? ? ? 91 ? ? ? 52 ? ? ? ? ? ? ? A9 ? ? ? F9 ? ? ? F9 ? ? ? 91 ? ? ? 91"},
    {SignatureId::MinecraftUIRenderContextDrawDebugText, "MinecraftUIRenderContextDrawDebugText", "? ? ? D1 ? ? ? FD ? ? ? A9 ? ? ? A9 ? ? ? A9 ? ? ? A9 ? ? ? A9 ? ? ? 91 5A D0 3B D5 F3 03 00 AA ? ? ? 91 ? ? ? F9 F6 03 06 AA F5 03 05 AA"},
    {SignatureId::GuiDataAddMessage, "GuiDataAddMessage", "? ? ? A9 ? ? ? A9 ? ? ? A9 ? ? ? A9 FD 03 00 91 ? ? ? A9 F4 03 02 2A F3 03 00 AA 1F 01 09 EB ? ? ? 54"},
    {SignatureId::MinecraftUIRenderContextFlushText, "MinecraftUIRenderContextFlushText", "? ? ? D1 ? ? ? 6D ? ? ? 6D ? ? ? 6D ? ? ? 6D ? ? ? A9 ? ? ? A9 ? ? ? A9 ? ? ? A9 ? ? ? A9 ? ? ? A9 ? ? ? 91 54 D0 3B D5 08 40 20 1E"},
    {SignatureId::MinecraftUIRenderContextFillRectangle, "MinecraftUIRenderContextFillRectangle", "? ? ? D1 ? ? ? FD ? ? ? A9 ? ? ? A9 ? ? ? A9 ? ? ? 91 56 D0 3B D5 08 40 20 1E F3 03 02 AA ? ? ? F9 F4 03 01 AA F5 03 00 AA"},
    {SignatureId::MinecraftUIRenderContextGetFullClippingRectangle, "MinecraftUIRenderContextGetFullClippingRectangle", "? ? ? D1 ? ? ? A9 ? ? ? F9 ? ? ? 91 53 D0 3B D5 ? ? ? F9 ? ? ? F8 ? ? ? F9 ? ? ? F9 ? ? ? B4 ? ? ? 39 ? ? ? 36"},
    {SignatureId::MinecraftUIRenderContextFinish, "MinecraftUIRenderContextFinish", "? ? ? A9 ? ? ? A9 ? ? ? A9 ? ? ? A9 ? ? ? A9 FD 03 00 91 ? ? ? F9 ? ? ? 1E"},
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
