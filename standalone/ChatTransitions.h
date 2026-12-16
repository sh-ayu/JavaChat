#pragma once
#include "core/ChatFormatter.h"
#include "core/CommandSuggestions.h"

namespace standalone {
inline bool isDisconnectNotice(int type, std::string_view raw) {
    if (type != 6) return false;
    auto text = javachat::stripFormatting(raw);
    return text == "接続が終了しました" || text == "Disconnected" ||
           text == "Disconnected from server" || text == "disconnectionScreen.disconnected";
}

inline bool hideVanillaHint(std::string_view input, std::string_view row) {
    if (!input.starts_with('/') || row.empty()) return false;
    auto plain = javachat::stripFormatting(row);
    std::string_view label = plain;
    auto first = label.find_first_not_of(" \t");
    if (first == std::string_view::npos) return false;
    label.remove_prefix(first);
    auto command = input.substr(0,input.find_first_of(" \t"));
    if (command.size() > 1 && label.starts_with(command) && label.size() > command.size()
        && label[command.size()] == ' ') return true;
    if (input.size() == command.size()) return false;
    // Vanilla lists argument names as individual labels (e.g. a, adventure).
    return label.find_first_of(" \t\n") == std::string_view::npos ||
           label.find(" - ") != std::string_view::npos;
}

// Only accept tokens actually offered by Bedrock. Do not copy usage lines
// or stale suggestions for the previous token into the Java popup.
inline std::string argumentCandidate(std::string_view input, std::string_view row) {
    if (!input.starts_with('/') || input.find_first_of(" \t")==std::string_view::npos) return {};
    auto token=javachat::extractSuggestionToken(row);
    if (token.empty() || token.find_first_not_of(
        "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_:-.@")!=std::string::npos) return {};
    auto prefix=input.substr(input.find_last_of(" \t")+1);
    if (!token.starts_with(prefix) || token==prefix) return {};
    return token;
}

inline std::string completionSuffix(std::string_view input, std::string_view token) {
    auto applied=javachat::applySuggestionToInput(input,token);
    if (!applied.starts_with(input) || applied.size()<=input.size() || applied.size()>128) return {};
    auto suffix=applied.substr(input.size());
    if (suffix.find_first_not_of(
        "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_:-.@")!=std::string::npos) return {};
    return suffix;
}

inline bool exactCommandRow(std::string_view input, std::string_view row) {
    if (input.size() < 2 || input.front() != '/') return false;
    auto token = javachat::extractSuggestionToken(row);
    return token == input.substr(1) || token == input;
}
}
