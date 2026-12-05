#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <pcap.h> // Include path: iptvscanner/Include; deliberately no wpcap.lib.
#include "engine.h"
#include "media_probe.h"
#include "capture_packet.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <map>
#include <limits>
#include <mutex>
#include <set>
#include <thread>
#include <utility>

#pragma comment(lib, "Ws2_32.lib")
#pragma comment(lib, "Iphlpapi.lib")

namespace scanner {
namespace {
using Clock = std::chrono::steady_clock;
using Milliseconds = std::chrono::milliseconds;
struct Failure { std::wstring message; };

std::wstring diagnostic(const char* text)
{
    return text && *text ? fromUtf8(text) : L"No driver diagnostic available.";
}

[[noreturn]] void socketFailure(const wchar_t* operation)
{
    throw Failure{std::wstring(operation) + L" (Winsock " +
        std::to_wstring(WSAGetLastError()) + L")."};
}

struct Winsock {
    bool started = false;
    ~Winsock() { if (started) WSACleanup(); }
    void initialize()
    {
        if (started) return;
        WSADATA data = {};
        const int code = WSAStartup(MAKEWORD(2, 2), &data);
        if (code != 0)
            throw Failure{L"WSAStartup failed (" + std::to_wstring(code) + L")."};
        started = true;
    }
};

struct PcapApi {
    HMODULE module = nullptr;
    decltype(&pcap_open_live) openLive = nullptr;
    decltype(&pcap_close) close = nullptr;
    decltype(&pcap_next_ex) next = nullptr;
    decltype(&pcap_setnonblock) nonblock = nullptr;
    decltype(&pcap_datalink) datalink = nullptr;
    decltype(&pcap_compile) compile = nullptr;
    decltype(&pcap_setfilter) setfilter = nullptr;
    decltype(&pcap_freecode) freecode = nullptr;
    decltype(&pcap_geterr) geterr = nullptr;
    decltype(&pcap_findalldevs) findDevices = nullptr;
    decltype(&pcap_freealldevs) freeDevices = nullptr;

    ~PcapApi() { if (module) FreeLibrary(module); }
    template<class T> void symbol(T& target, const char* name)
    {
        const FARPROC address = GetProcAddress(module, name);
        if (!address)
            throw Failure{L"Npcap is missing an entry point: " + fromUtf8(name)};
        // Windows function pointers have identical representation. memcpy avoids
        // MSVC C4191 for GetProcAddress casts under /W4 /WX.
        static_assert(sizeof(target) == sizeof(address), "Function pointer size");
        std::memcpy(&target, &address, sizeof(target));
    }
    void initialize()
    {
        if (module) return;
        wchar_t system[MAX_PATH + 1] = {};
        const UINT length = GetSystemDirectoryW(system, MAX_PATH + 1);
        if (!length || length >= MAX_PATH + 1)
            throw Failure{L"Cannot locate the Windows system directory."};
        const std::wstring base(system, length);
        // Absolute trusted paths only, never the executable/current directory.
        module = LoadLibraryExW((base + L"\\Npcap\\wpcap.dll").c_str(), nullptr,
            LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!module)
            module = LoadLibraryExW((base + L"\\wpcap.dll").c_str(), nullptr,
                LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!module)
            throw Failure{L"Npcap could not be loaded from System32\\Npcap or System32. "
                L"Install Npcap (matching this application's architecture). Windows error " +
                std::to_wstring(GetLastError()) + L"."};
        try {
            symbol(openLive, "pcap_open_live");
            symbol(close, "pcap_close");
            symbol(next, "pcap_next_ex");
            symbol(nonblock, "pcap_setnonblock");
            symbol(datalink, "pcap_datalink");
            symbol(compile, "pcap_compile");
            symbol(setfilter, "pcap_setfilter");
            symbol(freecode, "pcap_freecode");
            symbol(geterr, "pcap_geterr");
            symbol(findDevices, "pcap_findalldevs");
            symbol(freeDevices, "pcap_freealldevs");
        } catch (...) {
            FreeLibrary(module);
            module = nullptr;
            throw;
        }
    }
};

std::string guidPart(const char* name)
{
    if (!name) return {};
    const std::string text(name);
    const auto first = text.find('{');
    const auto last = text.find('}', first);
    if (first == std::string::npos || last == std::string::npos) return {};
    std::string result = text.substr(first, last - first + 1);
    for (char& ch : result)
        if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
    return result;
}

bool sameAdapter(const Adapter& a, const Adapter& b)
{
    return a.ipv4 == b.ipv4 && _stricmp(a.captureName.c_str(), b.captureName.c_str()) == 0;
}

std::vector<Adapter> enumerateAdapters(PcapApi& api)
{
    struct DeviceList {
        PcapApi& api;
        pcap_if_t* first = nullptr;
        ~DeviceList() { if (first) api.freeDevices(first); }
    } devices{api};
    char error[PCAP_ERRBUF_SIZE] = {};
    if (api.findDevices(&devices.first, error) != 0)
        throw Failure{L"Npcap adapter enumeration failed: " + diagnostic(error)};

    ULONG size = 16384;
    std::unique_ptr<unsigned char[]> storage;
    IP_ADAPTER_ADDRESSES* first = nullptr;
    ULONG code = ERROR_BUFFER_OVERFLOW;
    for (unsigned attempt = 0; attempt < 4 && code == ERROR_BUFFER_OVERFLOW; ++attempt) {
        storage.reset(new unsigned char[size]);
        first = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(storage.get());
        code = GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST |
            GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER, nullptr, first, &size);
    }
    if (code == ERROR_NO_DATA) return {};
    if (code != NO_ERROR)
        throw Failure{L"GetAdaptersAddresses failed (" + std::to_wstring(code) + L")."};

    std::vector<Adapter> result;
    std::set<std::pair<std::string, std::uint32_t>> seen;
    for (pcap_if_t* device = devices.first; device; device = device->next) {
        if (!device->name || (device->flags & PCAP_IF_LOOPBACK) != 0) continue;
        const std::string guid = guidPart(device->name);
        if (guid.empty()) continue;
        for (auto* adapter = first; adapter; adapter = adapter->Next) {
            if (adapter->IfType == IF_TYPE_SOFTWARE_LOOPBACK ||
                guid != guidPart(adapter->AdapterName)) continue;
            for (auto* unicast = adapter->FirstUnicastAddress; unicast; unicast = unicast->Next) {
                const auto& address = unicast->Address;
                if (!address.lpSockaddr || address.lpSockaddr->sa_family != AF_INET ||
                    address.iSockaddrLength < static_cast<int>(sizeof(sockaddr_in))) continue;
                const auto* ipv4 = reinterpret_cast<const sockaddr_in*>(address.lpSockaddr);
                const std::uint32_t ip = ntohl(ipv4->sin_addr.s_addr);
                if (!ip || (ip >> 24) == 127 || !seen.emplace(guid, ip).second) continue;
                Adapter item;
                item.captureName = device->name;
                item.ipv4 = ip;
                item.label = adapter->FriendlyName ? adapter->FriendlyName : L"Network adapter";
                item.label += L" (" + ipText(ip) + L")";
                result.push_back(std::move(item));
            }
        }
    }
    return result;
}

class Membership {
public:
    Membership() = default;
    Membership(const Membership&) = delete;
    Membership& operator=(const Membership&) = delete;
    ~Membership() { leave(); }
    void leave() noexcept
    {
        if (socket_ != INVALID_SOCKET) {
            if (joined_)
                setsockopt(socket_, IPPROTO_IP, IP_DROP_MEMBERSHIP,
                    reinterpret_cast<const char*>(&request_), static_cast<int>(sizeof(request_)));
            closesocket(socket_);
            socket_ = INVALID_SOCKET;
            joined_ = false;
        }
    }
    void join(const Adapter& adapter, std::uint32_t group)
    {
        socket_ = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (socket_ == INVALID_SOCKET) socketFailure(L"Multicast socket creation failed");
        sockaddr_in local = {};
        local.sin_family = AF_INET;
        local.sin_addr.s_addr = htonl(adapter.ipv4);
        local.sin_port = 0; // Capture receives traffic, not this membership-only socket.
        if (bind(socket_, reinterpret_cast<const sockaddr*>(&local), static_cast<int>(sizeof(local))) == SOCKET_ERROR)
            socketFailure(L"Binding the selected adapter IPv4 failed");
        request_.imr_multiaddr.s_addr = htonl(group);
        request_.imr_interface.s_addr = htonl(adapter.ipv4);
        if (setsockopt(socket_, IPPROTO_IP, IP_ADD_MEMBERSHIP,
            reinterpret_cast<const char*>(&request_), static_cast<int>(sizeof(request_))) == SOCKET_ERROR)
            socketFailure(L"Joining the multicast group on the selected adapter failed");
        joined_ = true;
    }
private:
    SOCKET socket_ = INVALID_SOCKET;
    ip_mreq request_ = {};
    bool joined_ = false;
};

// Explicit offsets avoid libpcap's stateful 'vlan' keyword across OR branches.
// Filter each handle to its current group to avoid N copies of unrelated traffic.
// The exact shared parser additionally checks lengths, fragments, port and TS.
std::string groupFilter(std::uint32_t group)
{
    const auto ipv4 = [group](unsigned offset) {
        const std::string start = std::to_string(offset);
        return "(ether[" + std::to_string(offset + 9) + "] = 17 and ether[" +
            std::to_string(offset + 16) + ":4] = " + std::to_string(group) +
            " and (ether[" + start + "] & 0xf0) = 0x40)";
    };
    return "(ether[12:2] = 0x0800 and " + ipv4(14) + ") or "
        "((ether[12:2] = 0x8100 or ether[12:2] = 0x88a8) and "
        "((ether[16:2] = 0x0800 and " + ipv4(18) + ") or "
        "((ether[16:2] = 0x8100 or ether[16:2] = 0x88a8) and "
        "ether[20:2] = 0x0800 and " + ipv4(22) + ")))";
}

class Capture {
public:
    explicit Capture(PcapApi& api) : api_(api) {}
    Capture(const Capture&) = delete;
    Capture& operator=(const Capture&) = delete;
    ~Capture() { close(); }
    void close() noexcept
    {
        if (handle_) { api_.close(handle_); handle_ = nullptr; }
    }
    void open(const Adapter& adapter)
    {
        if (handle_) return;
        char error[PCAP_ERRBUF_SIZE] = {};
        handle_ = api_.openLive(adapter.captureName.c_str(), 65557, 0, 10, error);
        if (!handle_) throw Failure{L"Opening the selected capture adapter failed: " + diagnostic(error)};
        if (api_.datalink(handle_) != DLT_EN10MB)
            throw Failure{L"The selected adapter does not provide Ethernet (DLT_EN10MB) capture."};
        if (api_.nonblock(handle_, 1, error) != 0)
            throw Failure{L"Npcap nonblocking mode failed: " + diagnostic(error)};
        filter("len = 0");
    }
    void filter(const std::string& expression)
    {
        struct Program {
            PcapApi& api;
            bpf_program code = {};
            bool compiled = false;
            ~Program() { if (compiled) api.freecode(&code); }
        } program{api_};
        if (api_.compile(handle_, &program.code, expression.c_str(), 1, PCAP_NETMASK_UNKNOWN) != 0)
            throw Failure{L"Compiling the capture filter failed: " + diagnostic(api_.geterr(handle_))};
        program.compiled = true;
        if (api_.setfilter(handle_, &program.code) != 0)
            throw Failure{L"Installing the capture filter failed: " + diagnostic(api_.geterr(handle_))};
    }
    int next(pcap_pkthdr*& header, const unsigned char*& data)
    {
        const int status = api_.next(handle_, &header, &data);
        if (status < 0)
            throw Failure{L"Npcap capture stopped unexpectedly: " + diagnostic(api_.geterr(handle_))};
        return status;
    }
    bool prepare(std::uint32_t group, const std::atomic<bool>& cancel, Clock::time_point deadline)
    {
        filter("len = 0");
        // Reject new packets while draining both user and kernel buffers. Bound
        // even a malfunctioning driver; never count stale packets as new evidence.
        const auto flushEnd = std::min(deadline, Clock::now() + Milliseconds(200));
        for (unsigned count = 0; ; ++count) {
            if (cancel.load() || Clock::now() >= deadline) return false;
            pcap_pkthdr* header = nullptr;
            const unsigned char* data = nullptr;
            if (next(header, data) == 0) break;
            if (count >= 65535 || Clock::now() >= flushEnd)
                throw Failure{L"The capture buffer could not be drained safely before joining."};
        }
        if (cancel.load() || Clock::now() >= deadline) return false;
        filter(groupFilter(group));
        return !cancel.load() && Clock::now() < deadline;
    }
private:
    PcapApi& api_;
    pcap_t* handle_ = nullptr;
};

struct ThreadGroup {
    std::vector<std::thread> threads;
    ~ThreadGroup() { join(); }
    void join() { for (auto& thread : threads) if (thread.joinable()) thread.join(); }
};
} // namespace

struct Engine::Impl {
    // Public launch/enumeration calls are serialized separately from snapshots.
    std::mutex control;
    mutable std::mutex mutex;
    std::condition_variable changed;
    Winsock winsock;
    PcapApi pcap;
    std::atomic<bool> cancel{false};
    std::thread supervisor;
    std::atomic<bool> captureCancel{false};
    std::thread captureThread;
    CaptureResult captureResult;
    Clock::time_point scanStarted{};
    bool scanClockRunning = false;
    Statistics statistics;
    std::map<std::uint64_t, Channel> channels;
    Adapter originalAdapter;
    bool hasOriginalAdapter = false;
    bool discoveryDone = true;
    std::uint64_t nextAddress = 0;
    // Only 64 dispatch keys are queued. Overflow remains Waiting in channels;
    // a cursor refills from that existing list without an unbounded second queue.
    static constexpr std::size_t QueueLimit = 64;
    std::deque<std::uint64_t> queue;
    std::uint64_t refillFrom = 0;

    template<class Task>
    static std::thread createCaptureThread(Task&& task) {
#ifdef SCANNER_TEST_CAPTURE_THREAD_FACTORY
        return SCANNER_TEST_CAPTURE_THREAD_FACTORY(std::forward<Task>(task));
#else
        return std::thread(std::forward<Task>(task));
#endif
    }
    ~Impl()
    {
        stop();
        if (supervisor.joinable()) supervisor.join();
        if (captureThread.joinable()) captureThread.join();
        // All capture handles/sockets have now died, before pcap/WSA members.
    }

    std::uint64_t elapsedLocked() const {
        return scanClockRunning ? static_cast<std::uint64_t>(
            std::chrono::duration_cast<Milliseconds>(Clock::now() - scanStarted).count()) : statistics.scanElapsedMs;
    }
    void freezeScanLocked() {
        statistics.scanElapsedMs = elapsedLocked();
        scanClockRunning = false;
    }
    void refillLocked()
    {
        auto it = channels.lower_bound(refillFrom);
        while (queue.size() < QueueLimit && it != channels.end()) {
            if (it->second.state == ProbeState::Waiting &&
                std::find(queue.begin(), queue.end(), it->first) == queue.end())
                queue.push_back(it->first);
            ++it;
        }
        refillFrom = it == channels.end() ? std::numeric_limits<std::uint64_t>::max() : it->first;
    }
    void cancelWaitingLocked() noexcept
    {
        queue.clear();
        refillFrom = std::numeric_limits<std::uint64_t>::max();
        for (auto& entry : channels) {
            if (entry.second.state == ProbeState::Waiting) {
                entry.second.state = ProbeState::Cancelled;
                entry.second.note.clear();
            }
        }
    }
    void stop()
    {
        // Set before taking the short snapshot lock; never wait for a worker.
        cancel.store(true);
        captureCancel.store(true);
        {
            std::lock_guard<std::mutex> lock(mutex);
            cancel.store(true); // Also linearize against a concurrent launch reset.
            captureCancel.store(true);
            freezeScanLocked();
            if (statistics.busy) statistics.stopped = true;
            cancelWaitingLocked();
        }
        changed.notify_all();
    }
    void fail(const std::wstring& message) noexcept
    {
        cancel.store(true);
        try {
            std::lock_guard<std::mutex> lock(mutex);
            freezeScanLocked();
            cancelWaitingLocked();
            if (statistics.error.empty()) statistics.error = message;
        } catch (...) { /* Allocation failure must not escape a worker entry. */ }
        changed.notify_all();
    }
    void emergencyFailure() noexcept
    {
        try { fail(L"An unexpected worker exception occurred; retained channels were not removed."); }
        catch (...) { cancel.store(true); changed.notify_all(); }
    }
    void discover(Channel channel, bool probeEnabled)
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (cancel.load()) return;
        const std::uint64_t key = channel.key();
        if (channels.find(key) != channels.end()) return;
        channel.state = probeEnabled ? ProbeState::Waiting : ProbeState::Unprobed;
        channel.note = L"Validated TS datagrams detected; metadata and playback are not verified.";
        channels.emplace(key, std::move(channel));
        if (probeEnabled) {
            refillFrom = std::min(refillFrom, key);
            refillLocked();
            changed.notify_all();
        }
    }

    void scanWorker(const ScanOptions& options) noexcept
    {
        try {
            if (cancel.load()) return;
            Capture capture(pcap);
            capture.open(options.adapter);
            while (!cancel.load()) {
                std::uint32_t group = 0;
                {
                    std::lock_guard<std::mutex> lock(mutex);
                    if (cancel.load() || nextAddress > options.last) break;
                    group = static_cast<std::uint32_t>(nextAddress++);
                }
                if (!capture.prepare(group, cancel, Clock::time_point::max())) break;
                Membership membership;
                if (cancel.load()) break;
                membership.join(options.adapter, group);
                const auto deadline = Clock::now() + Milliseconds(options.intervalMs);
                std::map<std::pair<std::uint16_t, iptv::Transport>, unsigned> counts;
                while (!cancel.load() && Clock::now() < deadline) {
                    bool idle = false;
                    // Drain continuously, but check deadline/cancel every packet.
                    for (unsigned batch = 0; batch < 256; ++batch) {
                        if (cancel.load() || Clock::now() >= deadline) break;
                        pcap_pkthdr* header = nullptr;
                        const unsigned char* data = nullptr;
                        if (capture.next(header, data) == 0) { idle = true; break; }
                        iptv::Channel parsed = {};
                        if (!header || !iptv::parseMediaPacket(data, header->caplen, group, parsed) ||
                            (options.port && parsed.port != options.port)) continue;
                        unsigned& count = counts[{parsed.port, parsed.transport}];
                        if (count >= iptv::ChannelDetector::MinimumPackets) continue;
                        if (++count == iptv::ChannelDetector::MinimumPackets) {
                            Channel channel;
                            channel.group = group;
                            channel.port = parsed.port;
                            channel.transport = parsed.transport == iptv::RtpTs ? Transport::Rtp : Transport::Udp;
                            discover(std::move(channel), options.probeEnabled);
                        }
                    }
                    if (idle) {
                        std::unique_lock<std::mutex> lock(mutex);
                        changed.wait_until(lock, std::min(deadline, Clock::now() + Milliseconds(5)),
                            [this] { return cancel.load(); });
                    } else std::this_thread::yield();
                }
                if (cancel.load()) break;
                std::lock_guard<std::mutex> lock(mutex);
                ++statistics.scanned; // Only full observation intervals count.
            }
        } catch (const Failure& error) { fail(error.message); }
        catch (...) { emergencyFailure(); }
    }

    ProbeResult probe(const ScanOptions& options, const Channel& channel)
    {
        const auto deadline = Clock::now() + std::chrono::seconds(options.probeTimeoutSeconds);
        const auto cancelled = [] { return ProbeResult{{}, ProbeState::Cancelled, L"Probe cancelled; discovered channel retained."}; };
        const auto timedOut = [] { return ProbeResult{{}, ProbeState::TimedOut, L"Probe deadline reached; unknown metadata is not a playback failure."}; };
        if (cancel.load()) return cancelled();
        // Per-task handle prevents one broken capture from poisoning later tasks.
        Capture capture(pcap);
        capture.open(options.adapter);
        if (!capture.prepare(channel.group, cancel, deadline))
            return cancel.load() ? cancelled() : timedOut();
        Membership membership;
        membership.join(options.adapter, channel.group);
        if (cancel.load()) return cancelled();
        if (Clock::now() >= deadline) return timedOut();

        constexpr std::size_t SampleLimit = (8u * 1024u * 1024u / 188u) * 188u;
        std::vector<unsigned char> sample;
        sample.reserve(SampleLimit);
        Clock::time_point firstReceived = {};
        double firstTimestamp = 0, lastTimestamp = 0;
        std::uint64_t acceptedBytes = 0;
        const auto transport = channel.transport == Transport::Rtp ? iptv::RtpTs : iptv::UdpTs;
        bool sampleReady = false;
        // Collect up to 1.5s and reserve half a short timeout (at most 1s) for
        // analysis. A silent group still waits until the overall deadline.
        const auto analysisReserve = Milliseconds(std::min(1000u, options.probeTimeoutSeconds * 500u));
        while (!cancel.load() && Clock::now() < deadline && !sampleReady) {
            bool idle = false;
            for (unsigned batch = 0; batch < 256; ++batch) {
                const auto now = Clock::now();
                if (cancel.load() || now >= deadline) break;
                if (!sample.empty() && (now - firstReceived >= Milliseconds(1500) ||
                    now >= deadline - analysisReserve)) { sampleReady = true; break; }
                pcap_pkthdr* header = nullptr;
                const unsigned char* data = nullptr;
                if (capture.next(header, data) == 0) { idle = true; break; }
                TransportStreamView view;
                if (!header || !extractTransportStream(data, header->caplen, channel.group,
                    channel.port, transport, view)) continue;
                const double stamp = static_cast<double>(header->ts.tv_sec) +
                    static_cast<double>(header->ts.tv_usec) / 1000000.0;
                if (sample.empty()) {
                    firstReceived = Clock::now();
                    firstTimestamp = stamp;
                }
                lastTimestamp = stamp;
                acceptedBytes += view.size;
                const std::size_t bytes = std::min(view.size, SampleLimit - sample.size());
                sample.insert(sample.end(), view.data, view.data + bytes);
                if (sample.size() == SampleLimit) { sampleReady = true; break; }
            }
            if (idle && !sampleReady) {
                std::unique_lock<std::mutex> lock(mutex);
                changed.wait_until(lock, std::min(deadline, Clock::now() + Milliseconds(5)),
                    [this] { return cancel.load(); });
            } else std::this_thread::yield();
        }
        // No need to keep requesting multicast traffic during CPU-only analysis.
        membership.leave();
        capture.close();
        if (cancel.load()) return cancelled();
        const auto remaining = deadline - Clock::now();
        if (sample.empty() || remaining <= Clock::duration::zero()) return timedOut();
        const double elapsed = lastTimestamp - firstTimestamp;
        const double bitrate = elapsed > 0 ? static_cast<double>(acceptedBytes) * 8.0 / elapsed : 0.0;
        // Pass the original total deadline, not a rounded/restarted timeout.
        ProbeResult result = inspectTransportStream(sample, bitrate, deadline, cancel);
        if (cancel.load()) {
            result.state = ProbeState::Cancelled;
            result.note = cancelled().note;
        } else if (Clock::now() >= deadline) {
            result.state = ProbeState::TimedOut;
            result.note = timedOut().note;
        }
        if (result.note.empty())
            result.note = L"Metadata analysis only; unavailable fields remain unknown. Playback was not tested.";
        return result;
    }

    CaptureResult receiveFrame(const ScanOptions& options, const Channel& channel) {
        const auto deadline = Clock::now() + std::chrono::seconds(options.probeTimeoutSeconds);
        CaptureResult result;
        std::vector<unsigned char> sample;
        constexpr std::size_t limit = (8u * 1024u * 1024u / 188u) * 188u;
        const auto reserve = Milliseconds(std::min(1000u, options.probeTimeoutSeconds * 500u));
        const auto sampleDeadline = deadline - reserve;
        {
            Capture capture(pcap);
            if (captureCancel.load()) return result;
            capture.open(options.adapter);
            if (!capture.prepare(channel.group, captureCancel, sampleDeadline)) return result;
            Membership membership;
            if (captureCancel.load()) return result;
            membership.join(options.adapter, channel.group);
            sample.reserve(limit);
            const auto transport = channel.transport == Transport::Rtp ? iptv::RtpTs : iptv::UdpTs;
            while (!captureCancel.load() && Clock::now() < sampleDeadline && sample.size() < limit) {
                pcap_pkthdr* header = nullptr; const unsigned char* data = nullptr;
                if (capture.next(header, data) == 0) { std::this_thread::sleep_for(Milliseconds(2)); continue; }
                TransportStreamView payload;
                if (!header || !extractTransportStream(data, header->caplen, channel.group, channel.port, transport, payload)) continue;
                const auto bytes = std::min(payload.size, limit - sample.size());
                sample.insert(sample.end(), payload.data, payload.data + bytes);
            }
        } // Release membership/receive handle before decoding and publishing completion.
        if (captureCancel.load()) { result.note = L"截图已取消；保留上次成功图像。"; return result; }
        if (sample.empty()) { result.note = L"未收到此频道的视频数据；可重试。"; return result; }
        return decodeTransportFrame(sample, deadline, captureCancel);
    }
    bool launchCapture(const ScanOptions& supplied, std::uint64_t key, std::uint64_t job, std::wstring& error) {
        std::lock_guard<std::mutex> apiLock(control);
        Channel channel;
        ScanOptions options = supplied;
        {
            std::lock_guard<std::mutex> lock(mutex);
            if (captureResult.busy || (statistics.busy && cancel.load())) { error = L"请等待当前截图或停止任务退出。"; return false; }
            if (!job || job <= captureResult.job) { error = L"截图任务编号已失效。"; return false; }
            if (!hasOriginalAdapter || !sameAdapter(options.adapter, originalAdapter)) { error = L"请选择发现此频道时的原网卡和 IPv4。"; return false; }
            const auto found = channels.find(key);
            if (found == channels.end()) { error = L"此频道已不在当前结果中。"; return false; }
            if (options.probeTimeoutSeconds < 1 || options.probeTimeoutSeconds > 30) { error = L"截图超时须为 1–30 秒。"; return false; }
            channel = found->second; options.adapter = originalAdapter;
        }
        if (captureThread.joinable()) captureThread.join();
        try {
            std::lock_guard<std::mutex> lock(mutex);
            captureCancel.store(false);
            captureResult = {}; captureResult.key = key; captureResult.job = job; captureResult.busy = true;
            captureThread = createCaptureThread([this, options, channel, key, job] {
                CaptureResult result;
                try { result = receiveFrame(options, channel); }
                catch (const Failure& failure) { try { result.note = failure.message; } catch (...) {} }
                catch (...) { /* Allocation/decoder failure must not escape worker. */ }
                std::lock_guard<std::mutex> completed(mutex);
                result.key = key; result.job = job; result.busy = false;
                if (captureCancel.load()) result.frame.reset();
                captureResult = std::move(result);
            });
            return true;
        } catch (...) {
            std::lock_guard<std::mutex> lock(mutex);
            captureResult.busy = false;
            error = L"无法创建截图工作线程。";
            return false;
        }
    }

    void probeWorker(const ScanOptions& options) noexcept
    {
        std::uint64_t activeKey = 0;
        try {
            for (;;) {
                Channel channel;
                {
                    std::unique_lock<std::mutex> lock(mutex);
                    refillLocked();
                    changed.wait(lock, [this] { return cancel.load() || !queue.empty() || discoveryDone; });
                    if (cancel.load()) break;
                    if (queue.empty()) {
                        if (discoveryDone) break;
                        continue;
                    }
                    activeKey = queue.front();
                    queue.pop_front();
                    auto& retained = channels.at(activeKey);
                    channel = retained;
                    retained.state = ProbeState::Active;
                    refillLocked();
                    retained.note = L"Capturing and analyzing a bounded TS sample; playback is not tested.";
                }
                ProbeResult result;
                try { result = probe(options, channel); }
                catch (const Failure& error) {
                    result.state = ProbeState::Failed;
                    result.note = error.message;
                } catch (...) {
                    result.state = ProbeState::Failed;
                    result.note = L"Probe analysis failed with an exception; discovered channel retained.";
                }
                {
                    std::lock_guard<std::mutex> lock(mutex);
                    auto& retained = channels.at(activeKey);
                    mergeMetadata(retained.media, result.media);
                    retained.state = cancel.load() ? ProbeState::Cancelled : result.state;
                    retained.note = cancel.load() ? L"Probe cancelled; discovered channel retained." : result.note;
                    activeKey = 0;
                }
            }
        } catch (...) {
            try {
                std::lock_guard<std::mutex> lock(mutex);
                const auto found = channels.find(activeKey);
                if (found != channels.end()) {
                    found->second.state = cancel.load() ? ProbeState::Cancelled : ProbeState::Failed;
                    found->second.note.clear();
                }
            } catch (...) {}
            emergencyFailure();
        }
    }

    void run(const ScanOptions& options, bool probingOnly) noexcept
    {
        ThreadGroup scans, probes;
        try {
            const unsigned scanCount = probingOnly ? 0u : static_cast<unsigned>(
                std::min<std::uint64_t>(options.threads,
                    static_cast<std::uint64_t>(options.last) - options.first + 1));
            probes.threads.reserve(options.probeEnabled ? options.probeConcurrency : 0);
            scans.threads.reserve(scanCount);
            if (options.probeEnabled) {
                for (unsigned i = 0; i < options.probeConcurrency && !cancel.load(); ++i)
                    probes.threads.emplace_back([this, &options] { probeWorker(options); });
            }
            if (!probingOnly) {
                for (unsigned i = 0; i < scanCount && !cancel.load(); ++i)
                    scans.threads.emplace_back([this, &options] { scanWorker(options); });
            }
        } catch (...) {
            try { fail(L"Worker thread creation failed; the run was cancelled without removing channels."); }
            catch (...) { emergencyFailure(); }
        }
        scans.join();
        {
            std::lock_guard<std::mutex> lock(mutex);
            discoveryDone = true;
            statistics.scanning = false;
            freezeScanLocked();
        }
        changed.notify_all();
        probes.join();
        {
            std::lock_guard<std::mutex> lock(mutex);
            if (cancel.load()) cancelWaitingLocked();
            // Supervisor publishes idle only after every scan/probe thread exited.
            statistics.busy = false;
        }
    }

    bool initialize(std::wstring& error)
    {
        try {
            winsock.initialize();
            pcap.initialize();
            error.clear();
            return true;
        } catch (const Failure& failure) { error = failure.message; }
        catch (...) { error = L"Unable to initialize the capture engine."; }
        return false;
    }
    bool launch(const ScanOptions& supplied, const std::vector<std::uint64_t>* keys, std::wstring& error)
    {
        std::lock_guard<std::mutex> apiLock(control);
        {
            std::lock_guard<std::mutex> lock(mutex);
            if (statistics.busy || captureResult.busy) { error = L"Stop the current run and wait for its workers to exit first."; return false; }
        }
        if (supervisor.joinable()) supervisor.join();
        try {
            ScanOptions options = supplied; // Immutable value owned by this run.
            const bool probingOnly = keys != nullptr;
            if (probingOnly) {
                options.probeEnabled = true;
                if (options.probeConcurrency < 1 || options.probeConcurrency > 4 ||
                    options.probeTimeoutSeconds < 1 || options.probeTimeoutSeconds > 30) {
                    error = L"Probe concurrency must be 1-4 and timeout must be 1-30 seconds.";
                    return false;
                }
                std::lock_guard<std::mutex> lock(mutex);
                if (!hasOriginalAdapter || !sameAdapter(options.adapter, originalAdapter)) {
                    error = L"These channels belong to the original scan adapter/IPv4. Select that adapter to retry details, or start a new scan.";
                    return false;
                }
            } else {
                error = validateScan(options);
                if (!error.empty()) return false;
            }
            if (!initialize(error)) return false;
            const auto available = enumerateAdapters(pcap);
            if (std::none_of(available.begin(), available.end(), [&options](const Adapter& adapter) {
                return sameAdapter(adapter, options.adapter);
            })) {
                error = L"The selected capture adapter/IPv4 is no longer available. Refresh adapters and select it again.";
                return false;
            }
            std::set<std::uint64_t> requested;
            {
                std::lock_guard<std::mutex> lock(mutex);
                if (probingOnly) {
                    for (const auto key : *keys) {
                        const auto found = channels.find(key);
                        if (found != channels.end() && found->second.state != ProbeState::Complete)
                            requested.insert(key);
                    }
                    if (requested.empty()) { error = L"No requested existing channel has incomplete details."; return false; }
                }
                cancel.store(false);
                queue.clear();
                refillFrom = 0;
                if (!probingOnly) {
                    // Starting a new scan intentionally replaces the old list;
                    // cancellation, failures and detail retries never delete it.
                    originalAdapter = options.adapter;
                    hasOriginalAdapter = true;
                    channels.clear();
                    statistics = {};
                    statistics.total = static_cast<std::uint64_t>(options.last) - options.first + 1;
                    nextAddress = options.first;
                    scanStarted = Clock::now(); scanClockRunning = true;
                } else {
                    for (const auto key : requested) channels.at(key).state = ProbeState::Waiting;
                }
                statistics.busy = true;
                statistics.scanning = !probingOnly;
                statistics.stopped = false;
                statistics.error.clear();
                discoveryDone = probingOnly;
                refillLocked();
            }
            try {
                supervisor = std::thread([this, options = std::move(options), probingOnly] {
                    run(options, probingOnly);
                });
            } catch (...) {
                fail(L"The supervisor thread could not be created.");
                std::lock_guard<std::mutex> lock(mutex);
                statistics.busy = false;
                statistics.scanning = false;
                discoveryDone = true;
                error = statistics.error;
                return false;
            }
            error.clear();
            return true;
        } catch (const Failure& failure) { error = failure.message; }
        catch (...) { error = L"Unable to prepare the run (allocation or system error)."; }
        // Preparation might have marked tasks Waiting before an allocation failed.
        {
            std::lock_guard<std::mutex> lock(mutex);
            cancelWaitingLocked();
            statistics.busy = false;
            statistics.scanning = false;
            discoveryDone = true;
            statistics.error = error;
        }
        return false;
    }
};

Engine::Engine() : impl_(std::make_unique<Impl>()) {}
Engine::~Engine() = default;
bool Engine::initialize(std::wstring& error)
{
    std::lock_guard<std::mutex> lock(impl_->control);
    return impl_->initialize(error);
}
std::vector<Adapter> Engine::adapters(std::wstring& error)
{
    std::lock_guard<std::mutex> lock(impl_->control);
    if (!impl_->initialize(error)) return {};
    try {
        auto result = enumerateAdapters(impl_->pcap);
        error = result.empty() ? L"No non-loopback Npcap adapters with an IPv4 address were found." : L"";
        return result;
    } catch (const Failure& failure) { error = failure.message; }
    catch (...) { error = L"Unable to enumerate capture adapters."; }
    return {};
}
bool Engine::start(const ScanOptions& options, std::wstring& error)
{
    return impl_->launch(options, nullptr, error);
}
bool Engine::probeSelected(const ScanOptions& options, const std::vector<std::uint64_t>& keys, std::wstring& error)
{
    return impl_->launch(options, &keys, error);
}
void Engine::stop() { impl_->stop(); }
void Engine::snapshot(Statistics& statistics, std::vector<Channel>& channels) const
{
    std::lock_guard<std::mutex> lock(impl_->mutex);
    statistics = impl_->statistics;
    statistics.scanElapsedMs = impl_->elapsedLocked();
    statistics.waiting = statistics.active = statistics.complete = statistics.partial = 0;
    statistics.timedOut = statistics.cancelled = statistics.failed = 0;
    channels.clear();
    channels.reserve(impl_->channels.size());
    for (const auto& entry : impl_->channels) {
        channels.push_back(entry.second);
        switch (entry.second.state) {
        case ProbeState::Waiting: ++statistics.waiting; break;
        case ProbeState::Active: ++statistics.active; break;
        case ProbeState::Complete: ++statistics.complete; break;
        case ProbeState::Partial: ++statistics.partial; break;
        case ProbeState::TimedOut: ++statistics.timedOut; break;
        case ProbeState::Cancelled: ++statistics.cancelled; break;
        case ProbeState::Failed: ++statistics.failed; break;
        case ProbeState::Unprobed: break;
        }
    }
}
bool Engine::captureFrame(const ScanOptions& options, std::uint64_t key, std::uint64_t job, std::wstring& error) {
    return impl_->launchCapture(options, key, job, error);
}
void Engine::captureSnapshot(CaptureResult& result) const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    result = impl_->captureResult;
}
} // namespace scanner
