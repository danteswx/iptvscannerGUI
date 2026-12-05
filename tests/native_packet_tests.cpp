// Standalone, no Windows/Npcap/FFmpeg or network dependencies.
// cl /nologo /std:c++17 /EHsc /W4 /WX tests\native_packet_tests.cpp
#include "../native/capture_packet.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>

namespace {
using Bytes = std::vector<unsigned char>;
constexpr std::uint32_t Group = 0xef310118u;
constexpr std::uint16_t Port = 8000;
unsigned checks = 0;
#define CHECK(expression) do { ++checks; if (!(expression)) { \
    std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #expression); \
    std::exit(1); } } while (0)

void put16(Bytes& bytes, std::size_t offset, std::size_t value)
{
    bytes[offset] = static_cast<unsigned char>(value >> 8);
    bytes[offset + 1] = static_cast<unsigned char>(value);
}
void put32(Bytes& bytes, std::size_t offset, std::uint32_t value)
{
    bytes[offset] = static_cast<unsigned char>(value >> 24);
    bytes[offset + 1] = static_cast<unsigned char>(value >> 16);
    bytes[offset + 2] = static_cast<unsigned char>(value >> 8);
    bytes[offset + 3] = static_cast<unsigned char>(value);
}
Bytes ts(unsigned packets = 7)
{
    Bytes bytes(static_cast<std::size_t>(packets) * 188, 0xff);
    for (std::size_t offset = 0; offset < bytes.size(); offset += 188) {
        bytes[offset] = 0x47;
        bytes[offset + 1] = 0;
        bytes[offset + 2] = 0x20;
        bytes[offset + 3] = 0x10;
    }
    return bytes;
}
Bytes rtp(const Bytes& payload, unsigned csrcs = 0, bool extension = false,
    unsigned extensionWords = 0, unsigned padding = 0, unsigned payloadType = 33)
{
    const std::size_t base = 12 + 4 * static_cast<std::size_t>(csrcs);
    Bytes bytes(base + (extension ? 4 + 4 * static_cast<std::size_t>(extensionWords) : 0), 0);
    bytes[0] = static_cast<unsigned char>(0x80u | csrcs | (extension ? 0x10u : 0u) | (padding ? 0x20u : 0u));
    bytes[1] = static_cast<unsigned char>(0x80u | payloadType);
    if (extension) put16(bytes, base + 2, extensionWords);
    bytes.insert(bytes.end(), payload.begin(), payload.end());
    if (padding) {
        bytes.insert(bytes.end(), padding, 0);
        bytes.back() = static_cast<unsigned char>(padding);
    }
    return bytes;
}
Bytes frame(const Bytes& payload, unsigned tags = 0, unsigned ipWords = 5,
    std::uint16_t port = Port, std::uint32_t group = Group)
{
    const std::size_t ip = 14 + 4 * static_cast<std::size_t>(tags);
    const std::size_t udp = ip + 4 * static_cast<std::size_t>(ipWords);
    Bytes bytes(udp + 8, 0);
    put16(bytes, 12, tags ? (tags == 2 ? 0x88a8 : 0x8100) : 0x0800);
    for (unsigned i = 0; i < tags; ++i) {
        put16(bytes, 14 + 4 * static_cast<std::size_t>(i), i + 1);
        put16(bytes, 16 + 4 * static_cast<std::size_t>(i), i + 1 == tags ? 0x0800 : 0x8100);
    }
    bytes[ip] = static_cast<unsigned char>(0x40u | ipWords);
    bytes[ip + 8] = 64;
    bytes[ip + 9] = 17;
    put16(bytes, ip + 2, 4 * static_cast<std::size_t>(ipWords) + 8 + payload.size());
    put32(bytes, ip + 12, 0x0a000001u);
    put32(bytes, ip + 16, group);
    put16(bytes, udp, 12345);
    put16(bytes, udp + 2, port);
    put16(bytes, udp + 4, 8 + payload.size());
    bytes.insert(bytes.end(), payload.begin(), payload.end());
    return bytes;
}
bool extract(const Bytes& packet, iptv::Transport transport, scanner::TransportStreamView& view,
    std::uint16_t port = Port, std::uint32_t group = Group)
{
    return scanner::extractTransportStream(packet.data(), packet.size(), group, port, transport, view);
}
void expectPayload(const Bytes& packet, iptv::Transport transport, const Bytes& payload)
{
    scanner::TransportStreamView view;
    CHECK(extract(packet, transport, view));
    CHECK(view.size == payload.size());
    CHECK(std::equal(payload.begin(), payload.end(), view.data));
    CHECK(view.data >= packet.data());
    CHECK(view.data + view.size <= packet.data() + packet.size());
}
void validPackets()
{
    const Bytes payload = ts();
    for (unsigned tags = 0; tags <= 2; ++tags) {
        for (unsigned words : {5u, 6u, 15u}) {
            expectPayload(frame(payload, tags, words), iptv::UdpTs, payload);
            for (unsigned csrcs : {0u, 2u, 15u}) {
                for (unsigned padding : {0u, 1u, 4u, 255u}) {
                    for (unsigned pt : {33u, 96u, 127u}) {
                        expectPayload(frame(rtp(payload, csrcs, false, 0, padding, pt), tags, words), iptv::RtpTs, payload);
                        expectPayload(frame(rtp(payload, csrcs, true, 0, padding, pt), tags, words), iptv::RtpTs, payload);
                        expectPayload(frame(rtp(payload, csrcs, true, 3, padding, pt), tags, words), iptv::RtpTs, payload);
                    }
                }
            }
        }
    }
    expectPayload(frame(ts(1)), iptv::UdpTs, ts(1));
    Bytes padded = frame(rtp(payload, 2, true, 1, 4), 2, 6);
    padded.insert(padded.end(), 64, 0x77); // Exclude Ethernet padding/FCS.
    expectPayload(padded, iptv::RtpTs, payload);
}
void mismatchesAndTruncation()
{
    scanner::TransportStreamView view;
    const Bytes udp = frame(ts());
    CHECK(extract(udp, iptv::UdpTs, view));
    CHECK(!extract(udp, iptv::RtpTs, view));
    CHECK(view.data == nullptr && view.size == 0); // Never expose stale output.
    CHECK(!extract(udp, iptv::UdpTs, view, 12345)); // Source port is not channel port.
    CHECK(!extract(udp, iptv::UdpTs, view, Port, Group + 1));
    CHECK(!extract(udp, iptv::UdpTs, view, Port, 0x0a000001u));
    CHECK(!extract(frame(rtp(ts())), iptv::UdpTs, view));
    CHECK(!scanner::extractTransportStream(nullptr, 10000, Group, Port, iptv::UdpTs, view));
    for (unsigned tags = 0; tags <= 2; ++tags) {
        for (iptv::Transport transport : {iptv::UdpTs, iptv::RtpTs}) {
            const Bytes packet = frame(transport == iptv::UdpTs ? ts() : rtp(ts(), 15, true, 3, 255), tags, 15);
            for (std::size_t length = 0; length < packet.size(); ++length) {
                CHECK(!scanner::extractTransportStream(packet.data(), length, Group, Port, transport, view));
                CHECK(view.data == nullptr && view.size == 0);
            }
        }
    }
}
void invalidPackets()
{
    scanner::TransportStreamView view;
    Bytes payload = rtp(ts(), 2, true, 1, 4);
    payload.back() = 0;
    CHECK(!extract(frame(payload), iptv::RtpTs, view));
    payload = rtp(ts(), 2, true, 1, 4);
    payload.back() = 255;
    CHECK(!extract(frame(payload), iptv::RtpTs, view));
    payload = rtp(ts(), 2, true, 1, 4);
    put16(payload, 22, 65535); // Extension runs beyond captured payload.
    CHECK(!extract(frame(payload), iptv::RtpTs, view));
    payload = rtp(ts()); payload[0] = 0x40;
    CHECK(!extract(frame(payload), iptv::RtpTs, view));
    payload = Bytes(12, 0); payload[0] = 0x8f; payload[1] = 33;
    CHECK(!extract(frame(payload), iptv::RtpTs, view));
    payload[0] = 0x90;
    CHECK(!extract(frame(payload), iptv::RtpTs, view));
    payload = Bytes(16, 0); payload[0] = 0xa0; payload[1] = 33; payload.back() = 5;
    CHECK(!extract(frame(payload), iptv::RtpTs, view));
    CHECK(!extract(frame(rtp(ts(), 0, false, 0, 0, 34)), iptv::RtpTs, view));
    CHECK(!extract(frame(Bytes{0x80, 200, 0, 0, 0, 0, 0, 0}), iptv::RtpTs, view));
    payload = ts(); payload[188] = 0x46;
    CHECK(!extract(frame(rtp(payload)), iptv::RtpTs, view));
    payload = ts(); payload[1] = 0x80;
    CHECK(!extract(frame(payload), iptv::UdpTs, view));
    payload = ts(); payload[3] = 0;
    CHECK(!extract(frame(payload), iptv::UdpTs, view));
    payload = ts(); payload[3] = 0x30; payload[4] = 183;
    CHECK(!extract(frame(payload), iptv::UdpTs, view));
    CHECK(!extract(frame(ts(), 3), iptv::UdpTs, view));
    Bytes packet = frame(ts()); put16(packet, 20, 0x2000);
    CHECK(!extract(packet, iptv::UdpTs, view));
    packet = frame(ts()); put16(packet, 20, 1);
    CHECK(!extract(packet, iptv::UdpTs, view));
    packet = frame(ts()); put16(packet, 38, 7);
    CHECK(!extract(packet, iptv::UdpTs, view));
    packet = frame(ts()); put16(packet, 38, 8 + ts().size() - 1);
    CHECK(!extract(packet, iptv::UdpTs, view));
    packet = frame(ts()); put16(packet, 36, 0);
    CHECK(!extract(packet, iptv::UdpTs, view, 0));
    packet = frame(ts()); put16(packet, 12, 0x86dd);
    CHECK(!extract(packet, iptv::UdpTs, view));
    CHECK(!extract(frame(Bytes(188, 0x47)), iptv::UdpTs, view));
}
void independentEvidence()
{
    iptv::ChannelDetector detector(Group);
    const Bytes udp = frame(ts());
    const Bytes wrapped = frame(rtp(ts()));
    for (unsigned i = 0; i < 2; ++i) {
        CHECK(detector.observe(udp.data(), udp.size()));
        CHECK(detector.observe(wrapped.data(), wrapped.size()));
    }
    CHECK(detector.channels().empty());
    CHECK(detector.observe(udp.data(), udp.size()));
    CHECK(detector.channels().size() == 1);
    CHECK(detector.channels()[0].transport == iptv::UdpTs);
    CHECK(detector.observe(wrapped.data(), wrapped.size()));
    CHECK(detector.channels().size() == 2);
    for (std::uint16_t port : {std::uint16_t(7999), std::uint16_t(8002), std::uint16_t(65535)}) {
        const Bytes packet = frame(ts(), 0, 5, port);
        scanner::TransportStreamView view;
        CHECK(extract(packet, iptv::UdpTs, view, port)); // No port blacklists.
        for (unsigned i = 0; i < 3; ++i) CHECK(detector.observe(packet.data(), packet.size()));
    }
    CHECK(detector.channels().size() == 5);
    const Bytes otherGroup = frame(ts(), 0, 5, Port, Group + 1);
    CHECK(!detector.observe(otherGroup.data(), otherGroup.size()));
}
} // namespace
int main()
{
    validPackets();
    mismatchesAndTruncation();
    invalidPackets();
    independentEvidence();
    std::printf("PASS: %u native TS extraction checks (UDP/RTP, VLAN, extensions/padding, truncation, evidence)\n", checks);
    return 0;
}
