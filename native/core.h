#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace scanner {
enum class Transport { Rtp, Udp };
enum class ProbeState { Unprobed, Waiting, Active, Complete, Partial, TimedOut, Cancelled, Failed };
struct Adapter {
    std::string captureName;
    std::wstring label;
    std::uint32_t ipv4 = 0; // host byte order
};
struct Metadata {
    std::wstring name, provider, video, resolution, fps, audio, bitrate, serviceId;
};
struct Channel {
    std::uint32_t group = 0;
    std::uint16_t port = 0;
    Transport transport = Transport::Rtp;
    Metadata media;
    ProbeState state = ProbeState::Unprobed;
    std::wstring note;
    std::wstring userName; // Manual UI override; late service metadata never replaces it.
    std::uint64_t key() const { return (static_cast<std::uint64_t>(group) << 17) | (static_cast<std::uint64_t>(port) << 1) | (transport == Transport::Udp ? 1 : 0); }
};
struct ScanOptions {
    Adapter adapter;
    std::uint32_t first = 0xef310000u, last = 0xef3100ffu;
    unsigned port = 0, intervalMs = 3000, threads = 4;
    bool probeEnabled = true;
    unsigned probeConcurrency = 2, probeTimeoutSeconds = 8;
};
struct OutputOptions {
    std::wstring directory = L".\\", filename;
    std::wstring prefix = L"http://192.168.10.1:5140";
    bool useChannelName = true;
};
struct Statistics {
    bool busy = false, scanning = false, stopped = false;
    std::uint64_t scanned = 0, total = 0, scanElapsedMs = 0;
    unsigned waiting = 0, active = 0, complete = 0, partial = 0, timedOut = 0, cancelled = 0, failed = 0;
    std::wstring error;
};
bool parseIpv4(const std::wstring& text, std::uint32_t& result);
std::wstring ipText(std::uint32_t ip);
std::wstring address(const Channel& channel);
std::wstring stateText(ProbeState state);
std::wstring validateScan(const ScanOptions& options);
std::wstring validateOutput(const OutputOptions& options);
std::wstring automaticFilename();
std::wstring playlist(const std::vector<Channel>& selected, const OutputOptions& options);
std::wstring executableDirectory();
std::wstring outputPath(const OutputOptions& options);
// Never overwrite silently: caller confirms when target exists, then allowOverwrite=true.
bool savePlaylist(const std::wstring& path, const std::wstring& text, bool allowOverwrite, std::wstring& error);
std::string utf8(const std::wstring& text);
std::wstring fromUtf8(const std::string& text);
void mergeMetadata(Metadata& destination, const Metadata& incoming);
} // namespace scanner
