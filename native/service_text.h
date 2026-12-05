#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <string>
#include <string_view>

namespace scanner {
// FFmpeg 7.1.x built with CONFIG_ICONV=0 leaves DVB service descriptor bytes
// in service_name/service_provider. Decode ONLY those fields, not other UTF-8.
// Untagged valid UTF-8 wins; GB18030 is a compatibility fallback for Chinese IPTV.
// This is not a universal ISO-6937/DVB decoder: unsupported selectors are unknown.
inline std::wstring decodeServiceText(std::string_view bytes) {
    // Reject rather than cut through a multibyte character. SDT strings are <=255
    // bytes; allow up to the existing 1024-byte metadata ceiling for callers.
    if (bytes.empty() || bytes.size() > 1024) return {};
    const auto decode = [](std::string_view value, UINT codePage) -> std::wstring {
        if (value.empty()) return {};
        const auto length = static_cast<int>(value.size());
        const int count = MultiByteToWideChar(codePage, MB_ERR_INVALID_CHARS,
            value.data(), length, nullptr, 0);
        if (!count) return {};
        std::wstring result(static_cast<std::size_t>(count), L'\0');
        if (MultiByteToWideChar(codePage, MB_ERR_INVALID_CHARS,
            value.data(), length, result.data(), count) != count) return {};
        return result;
    };
    std::wstring text;
    const auto selector = static_cast<unsigned char>(bytes.front());
    if (selector == 0x13 || selector == 0x15) {
        // DVB 0x13: GB2312 (accept GBK/GB18030 extensions); 0x15: UTF-8.
        // An explicit UTF-8 tag must never fall back to a different code page.
        bytes.remove_prefix(1);
        text = decode(bytes, selector == 0x15 ? CP_UTF8 : 54936);
    } else if (selector < 0x20) {
        // Other DVB tables (including NUL-containing UCS-2) are not recoverable
        // reliably through this C-string metadata path. Do not guess a name.
        return {};
    } else {
        text = decode(bytes, CP_UTF8);
        if (text.empty()) text = decode(bytes, 54936);
    }
    // Controls must not inject playlist lines; filter after decoding so bytes
    // within GB multibyte characters are never mistaken for DVB control codes.
    for (auto& c : text) if (c < 0x20 || (c >= 0x7f && c <= 0x9f)) c = L' ';
    return text;
}
} // namespace scanner
