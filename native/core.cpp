#define NOMINMAX
#include <windows.h>
#include <winhttp.h>
#include <atomic>
#include "core.h"
#include <algorithm>
#include <cwctype>
#include <ctime>
#include <filesystem>
#include <limits>
#include <system_error>

namespace scanner {
namespace {
std::wstring trim(const std::wstring& text) {
    const auto first = text.find_first_not_of(L" \t\r\n");
    return first == std::wstring::npos ? L"" : text.substr(first, text.find_last_not_of(L" \t\r\n") - first + 1);
}
std::wstring lower(std::wstring text) {
    std::transform(text.begin(), text.end(), text.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
    return text;
}
std::wstring filename(const OutputOptions& options) {
    auto name = trim(options.filename);
    if (name.empty()) name = automaticFilename();
    if (name.size() < 4 || lower(name.substr(name.size() - 4)) != L".m3u") name += L".m3u";
    return name;
}
std::wstring cleanName(std::wstring text) {
    for (auto& c : text) if (c < 32 || c == 127) c = L' ';
    return trim(text);
}
std::wstring winError(DWORD code) {
    wchar_t* message = nullptr;
    const DWORD length = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr, code, 0, reinterpret_cast<wchar_t*>(&message), 0, nullptr);
    std::wstring result = length && message ? trim(message) : L"Windows 错误 " + std::to_wstring(code);
    if (message) LocalFree(message);
    return result;
}
}

bool parseIpv4(const std::wstring& input, std::uint32_t& result) {
    const auto text = trim(input);
    std::uint32_t number = 0;
    std::size_t pos = 0;
    for (unsigned part = 0; part < 4; ++part) {
        unsigned value = 0, digits = 0;
        while (pos < text.size() && text[pos] >= L'0' && text[pos] <= L'9') {
            value = value * 10 + static_cast<unsigned>(text[pos++] - L'0');
            if (++digits > 3 || value > 255) return false;
        }
        if (!digits) return false;
        number = (number << 8) | value;
        if (part < 3 && (pos >= text.size() || text[pos++] != L'.')) return false;
    }
    if (pos != text.size()) return false;
    result = number;
    return true;
}
std::wstring ipText(std::uint32_t ip) {
    return std::to_wstring(ip >> 24) + L"." + std::to_wstring((ip >> 16) & 255) + L"." +
        std::to_wstring((ip >> 8) & 255) + L"." + std::to_wstring(ip & 255);
}
std::wstring address(const Channel& channel) { return ipText(channel.group) + L":" + std::to_wstring(channel.port); }
std::wstring stateText(ProbeState state) {
    switch (state) {
    case ProbeState::Waiting: return L"等待中";
    case ProbeState::Active: return L"探测中";
    case ProbeState::Complete: return L"完成";
    case ProbeState::Partial: return L"部分信息";
    case ProbeState::TimedOut: return L"超时";
    case ProbeState::Cancelled: return L"已取消";
    case ProbeState::Failed: return L"探测失败";
    default: return L"未探测";
    }
}
std::wstring validateScan(const ScanOptions& o) {
    if ((o.first & 0xf0000000u) != 0xe0000000u || (o.last & 0xf0000000u) != 0xe0000000u)
        return L"地址须为 224.0.0.0–239.255.255.255 范围内的 IPv4 组播地址。";
    if (o.last < o.first) return L"结束地址不能小于开始地址。";
    if (o.adapter.captureName.empty() || !o.adapter.ipv4) return L"请选择带 IPv4 地址的有效网络接口。";
    if (o.port > 65535) return L"端口须为 1–65535；留空自动发现。";
    if (o.intervalMs < 150 || o.intervalMs > 60000) return L"观察时间须为 150–60000 毫秒。";
    if (o.threads < 1 || o.threads > 32) return L"扫描线程数须为 1–32。";
    if (o.probeEnabled && (o.probeConcurrency < 1 || o.probeConcurrency > 4)) return L"探测并发数须为 1–4。";
    if (o.probeEnabled && (o.probeTimeoutSeconds < 1 || o.probeTimeoutSeconds > 30)) return L"单频道超时须为 1–30 秒。";
    return L"";
}
std::wstring validateOutput(const OutputOptions& o) {
    const auto rawName = trim(o.filename), name = filename(o);
    if (name.size() > 255) return L"输出文件名过长（最多 255 个字符）。";
    if ((!rawName.empty() && (rawName.back() == L'.' || rawName.back() == L' ')) ||
        name.find_first_of(L"<>:\"/\\|?*") != std::wstring::npos ||
        std::any_of(name.begin(), name.end(), [](wchar_t c) { return c < 32; }))
        return L"文件名不能包含路径、Windows 禁用字符或结尾句点。";
    auto stem = lower(name.substr(0, name.find(L'.')));
    while (!stem.empty() && stem.back() == L' ') stem.pop_back();
    if (stem == L"con" || stem == L"prn" || stem == L"aux" || stem == L"nul" ||
        (stem.size() == 4 && (stem.substr(0, 3) == L"com" || stem.substr(0, 3) == L"lpt") &&
            (stem[3] >= L'1' && stem[3] <= L'9')))
        return L"文件名不能使用 CON、PRN、AUX、NUL、COM1–9、LPT1–9 等保留设备名。";
    const auto dir = trim(o.directory);
    if (dir.find_first_of(L"<>\"|?*") != std::wstring::npos ||
        std::any_of(dir.begin(), dir.end(), [](wchar_t c) { return c < 32; }))
        return L"输出目录包含 Windows 禁用字符。";
    for (std::size_t i = 0; i < dir.size(); ++i) {
        if (dir[i] == L':' && !(i == 1 && std::iswalpha(dir[0]))) return L"输出目录中的冒号仅能用于盘符。";
    }
    if (dir.size() >= 2 && dir[1] == L':' && (dir.size() < 3 || (dir[2] != L'\\' && dir[2] != L'/')))
        return L"请使用完整盘符路径，例如 D:\\IPTV，而非盘符相对路径。";
    const auto prefix = trim(o.prefix);
    if (!prefix.empty()) {
        if (prefix.size() > 8192 || prefix.find_first_of(L"?#") != std::wstring::npos ||
            std::any_of(prefix.begin(), prefix.end(), [](wchar_t c) { return c <= 32 || std::iswspace(c); }))
            return L"前置地址不能包含空白、查询参数或片段。";
        URL_COMPONENTS parts = {};
        parts.dwStructSize = sizeof(parts);
        parts.dwHostNameLength = parts.dwUserNameLength = parts.dwPasswordLength = static_cast<DWORD>(-1);
        if (!WinHttpCrackUrl(prefix.c_str(), static_cast<DWORD>(prefix.size()), 0, &parts) ||
            (parts.nScheme != INTERNET_SCHEME_HTTP && parts.nScheme != INTERNET_SCHEME_HTTPS) ||
            !parts.dwHostNameLength || parts.dwUserNameLength || parts.dwPasswordLength)
            return L"前置地址须为有效 http:// 或 https:// 地址，不含账号；也可留空使用原始组播地址。";
    }
    return L"";
}
std::wstring automaticFilename() {
    std::time_t now = std::time(nullptr);
    std::tm local = {};
    localtime_s(&local, &now);
    wchar_t name[80] = {};
    std::wcsftime(name, 80, L"IPTV-%Y-%m-%d_%H-%M-%S.m3u", &local);
    return name;
}
std::wstring playlist(const std::vector<Channel>& selected, const OutputOptions& options) {
    auto prefix = trim(options.prefix);
    while (!prefix.empty() && prefix.back() == L'/') prefix.pop_back();
    std::wstring result = L"#EXTM3U\r\n";
    for (const auto& channel : selected) {
        auto name = options.useChannelName ? cleanName(channel.userName.empty() ? channel.media.name : channel.userName) : L"";
        if (name.empty()) name = address(channel);
        const std::wstring transport = channel.transport == Transport::Rtp ? L"rtp" : L"udp";
        result += L"#EXTINF:-1," + name + L"\r\n";
        result += (prefix.empty() ? transport + L"://" : prefix + L"/" + transport + L"/") + address(channel) + L"\r\n";
    }
    return result;
}
std::wstring executableDirectory() {
    std::vector<wchar_t> buffer(32768);
    const DWORD length = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    if (!length || length >= buffer.size()) throw std::runtime_error("Cannot resolve program directory");
    return std::filesystem::path(std::wstring(buffer.data(), length)).parent_path().wstring();
}
std::wstring outputPath(const OutputOptions& options) {
    auto dir = std::filesystem::path(trim(options.directory));
    if (dir.empty()) dir = L".";
    if (!dir.is_absolute()) dir = std::filesystem::path(executableDirectory()) / dir;
    return (dir / filename(options)).lexically_normal().wstring();
}
std::string utf8(const std::wstring& text) {
    if (text.empty()) return {};
    if (text.size() > static_cast<std::size_t>(INT_MAX)) throw std::length_error("Text too large");
    const int count = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    if (!count) throw std::runtime_error("Invalid Unicode text");
    std::string result(static_cast<std::size_t>(count), '\0');
    WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()), &result[0], count, nullptr, nullptr);
    return result;
}
std::wstring fromUtf8(const std::string& text) {
    if (text.empty()) return {};
    if (text.size() > static_cast<std::size_t>(INT_MAX)) return L"";
    const int count = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (!count) return L"";
    std::wstring result(static_cast<std::size_t>(count), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), &result[0], count);
    return result;
}
bool savePlaylist(const std::wstring& path, const std::wstring& text, bool allowOverwrite, std::wstring& error) {
    std::wstring temporary;
    HANDLE file = INVALID_HANDLE_VALUE;
    try {
        const auto bytes = utf8(text);
        if (bytes.size() > MAXDWORD) { error = L"播放列表过大。"; return false; }
        static std::atomic<unsigned long long> sequence{0};
        const auto shortName = L".iptv.tmp-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
            std::to_wstring(GetTickCount64()) + L"-" + std::to_wstring(++sequence);
        temporary = (std::filesystem::path(path).parent_path() / shortName).wstring();
        file = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) { error = L"无法创建输出文件：" + winError(GetLastError()); return false; }
        DWORD written = 0;
        const bool success = WriteFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) && written == bytes.size() && FlushFileBuffers(file);
        const DWORD writeError = success ? ERROR_SUCCESS : GetLastError();
        CloseHandle(file); file = INVALID_HANDLE_VALUE;
        if (!success) {
            DeleteFileW(temporary.c_str()); error = L"写入失败：" + winError(writeError); return false;
        }
        if (!MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_WRITE_THROUGH | (allowOverwrite ? MOVEFILE_REPLACE_EXISTING : 0))) {
            const DWORD moveError = GetLastError();
            DeleteFileW(temporary.c_str()); error = L"保存失败（检查目录权限或文件是否已存在）：" + winError(moveError); return false;
        }
        error.clear();
        return true;
    } catch (const std::exception& ex) {
        if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
        if (!temporary.empty()) DeleteFileW(temporary.c_str());
        error = L"保存失败：" + fromUtf8(ex.what());
        return false;
    }
}
void mergeMetadata(Metadata& destination, const Metadata& incoming) {
    for (auto member : { &Metadata::name, &Metadata::provider, &Metadata::video, &Metadata::resolution,
        &Metadata::fps, &Metadata::audio, &Metadata::bitrate, &Metadata::serviceId }) {
        if (!(incoming.*member).empty()) destination.*member = incoming.*member;
    }
}
} // namespace scanner
