#pragma once
#include "core.h"
#include <algorithm>
#include <cwchar>
#include <cwctype>

namespace scanner {
enum class SelectionMode { All, None, Resolution, Manual };
inline std::wstring channelName(const Channel& channel) {
    const auto& name = channel.userName.empty() ? channel.media.name : channel.userName;
    return name.empty() ? address(channel) : name;
}
inline std::wstring manualName(std::wstring name) {
    for (auto& ch : name) if (ch < 32 || (ch >= 127 && ch <= 159)) ch = L' ';
    const auto first = name.find_first_not_of(L" \t\r\n");
    return first == std::wstring::npos ? L"" : name.substr(first, name.find_last_not_of(L" \t\r\n") - first + 1);
}
inline unsigned resolutionBit(const std::wstring& text) {
    const auto separator = text.find_first_of(L"xX×");
    if (separator == std::wstring::npos) return 0;
    size_t widthEnd = 0;
    while (widthEnd < separator && iswspace(text[widthEnd])) ++widthEnd;
    unsigned width = 0; bool widthDigit = false;
    while (widthEnd < separator && text[widthEnd] >= L'0' && text[widthEnd] <= L'9') {
        widthDigit = true; width = width * 10 + text[widthEnd++] - L'0';
        if (width > 32768) return 0;
    }
    while (widthEnd < separator && iswspace(text[widthEnd])) ++widthEnd;
    if (!widthDigit || !width || widthEnd != separator) return 0;
    size_t start = separator + 1;
    while (start < text.size() && iswspace(text[start])) ++start;
    unsigned height = 0; bool digit = false;
    while (start < text.size() && text[start] >= L'0' && text[start] <= L'9') {
        digit = true; height = height * 10 + text[start++] - L'0';
        if (height > 10000) return 0;
    }
    if (!digit) return 0;
    if (start < text.size() && (text[start] == L'i' || text[start] == L'p' || text[start] == L'I' || text[start] == L'P')) ++start;
    while (start < text.size() && iswspace(text[start])) ++start;
    if (start != text.size()) return 0;
    return height == 576 ? 1 : height == 720 ? 2 : height == 1080 ? 4 : height == 2160 ? 8 : 0;
}
inline bool resolutionMatches(const Channel& channel, unsigned mask) { return (resolutionBit(channel.media.resolution) & mask) != 0; }
inline std::wstring elapsedText(std::uint64_t milliseconds) {
    const auto seconds = milliseconds / 1000;
    wchar_t value[64]{};
    swprintf_s(value, L"%02llu:%02llu:%02llu", seconds / 3600, seconds / 60 % 60, seconds % 60);
    return value;
}
inline std::wstring bitrateText(const std::wstring& source) {
    // This is presentation only. Never change the measured value in Metadata.
    auto text = source;
    text.erase(std::remove_if(text.begin(), text.end(), [](wchar_t c) { return iswspace(c) != 0; }), text.end());
    for (const auto annotation : {L"（TS接收）", L"(TS接收)"}) {
        const auto at = text.find(annotation);
        if (at != std::wstring::npos) text.erase(at, wcslen(annotation));
    }
    return text;
}
} // namespace scanner
