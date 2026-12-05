#include "../iptvscanner/media_packet.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

using Bytes = std::vector<unsigned char>;
const std::uint32_t Group24 = 0xef310118u; // 239.49.1.24
const std::uint32_t Group26 = 0xef31011au; // 239.49.1.26
static unsigned int checks = 0;

#define CHECK(expression) do { ++checks; if (!(expression)) { \
    std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #expression); \
    std::exit(1); } } while (0)

void put16(Bytes& b, std::size_t offset, std::size_t value)
{
    b[offset] = static_cast<unsigned char>(value >> 8);
    b[offset + 1] = static_cast<unsigned char>(value);
}

void put32(Bytes& b, std::size_t offset, std::uint32_t value)
{
    b[offset] = static_cast<unsigned char>(value >> 24);
    b[offset + 1] = static_cast<unsigned char>(value >> 16);
    b[offset + 2] = static_cast<unsigned char>(value >> 8);
    b[offset + 3] = static_cast<unsigned char>(value);
}

Bytes ts(unsigned int packets = 7)
{
    Bytes b(188 * packets, 0xff);
    for (std::size_t offset = 0; offset < b.size(); offset += 188) {
        b[offset] = 0x47;
        b[offset + 1] = 0x01;
        b[offset + 2] = 0x00;
        b[offset + 3] = 0x10; // Payload present, no transport error.
    }
    return b;
}

Bytes rtp(unsigned char payloadType = 33, bool extraHeaders = false)
{
    Bytes b(extraHeaders ? 28 : 12, 0);
    b[0] = extraHeaders ? 0xb2 : 0x80; // V2, optional P/X and two CSRCs.
    b[1] = static_cast<unsigned char>(0x80 | payloadType); // Marker allowed.
    if (extraHeaders)
        put16(b, 22, 1); // One 32-bit extension word after the CSRCs.
    Bytes payload = ts();
    b.insert(b.end(), payload.begin(), payload.end());
    if (extraHeaders) {
        b.insert(b.end(), 4, 0);
        b.back() = 4;
    }
    return b;
}

Bytes frame(const Bytes& payload, unsigned int port = 8000,
    std::uint32_t group = Group24, unsigned int vlanTags = 0, bool ipOptions = false)
{
    const std::size_t ipOffset = 14 + 4 * vlanTags;
    const std::size_t ipHeaderSize = ipOptions ? 24 : 20;
    const std::size_t udpOffset = ipOffset + ipHeaderSize;
    Bytes b(udpOffset + 8, 0);
    b[0] = 0x01; b[1] = 0x00; b[2] = 0x5e;
    put16(b, 12, vlanTags == 0 ? 0x0800 : (vlanTags == 2 ? 0x88a8 : 0x8100));
    for (unsigned int i = 0; i < vlanTags; ++i) {
        put16(b, 14 + i * 4, 100 + i);
        put16(b, 16 + i * 4, i + 1 == vlanTags ? 0x0800 : 0x8100);
    }
    b[ipOffset] = static_cast<unsigned char>(0x40 | (ipHeaderSize / 4));
    put16(b, ipOffset + 2, ipHeaderSize + 8 + payload.size());
    b[ipOffset + 8] = 64;
    b[ipOffset + 9] = 17;
    put32(b, ipOffset + 12, 0x0a000001u);
    put32(b, ipOffset + 16, group);
    put16(b, udpOffset, 12345); // Must never be reported as the channel port.
    put16(b, udpOffset + 2, port);
    put16(b, udpOffset + 4, payload.size() + 8);
    b.insert(b.end(), payload.begin(), payload.end());
    return b;
}

bool parse(const Bytes& b, iptv::Channel& channel, std::uint32_t group = Group24)
{
    return iptv::parseMediaPacket(b.data(), b.size(), group, channel);
}

void feed(iptv::ChannelDetector& detector, const Bytes& b, unsigned int count = 3)
{
    for (unsigned int i = 0; i < count; ++i)
        detector.observe(b.data(), b.size());
}

void testReportedPorts()
{
    for (std::uint32_t group : { Group24, Group26 }) {
        iptv::ChannelDetector detector(group);
        Bytes rtcp = { 0x80, 200, 0, 6, 0, 0, 0, 1 };
        rtcp.resize(28, 0);
        Bytes fec = rtp(96);
        fec.insert(fec.begin() + 12, 16, 0x47); // FEC header, not TS.
        feed(detector, frame(rtcp, 7999, group), 100);
        feed(detector, frame(fec, 8002, group), 100);
        feed(detector, frame(Bytes(1316, 0x55), 7999, group), 100);
        feed(detector, frame(rtp(), 8000, group), 2);
        CHECK(detector.channels().empty());
        feed(detector, frame(rtp(), 8000, group), 1);
        const auto channels = detector.channels();
        CHECK(channels.size() == 1);
        CHECK(channels[0].port == 8000);
        CHECK(channels[0].transport == iptv::RtpTs);
    }
    // These ports are not blacklisted: actual TS on them must still work.
    iptv::ChannelDetector detector(Group24);
    feed(detector, frame(rtp(), 8002));
    feed(detector, frame(rtp(), 7999));
    feed(detector, frame(ts(), 8000));
    const auto channels = detector.channels();
    CHECK(channels.size() == 3);
    CHECK(channels[0].port == 7999);
    CHECK(channels[1].port == 8000 && channels[1].transport == iptv::UdpTs);
    CHECK(channels[2].port == 8002);
    CHECK(std::strcmp(iptv::scheme(channels[0].transport), "rtp") == 0);
    CHECK(std::strcmp(iptv::scheme(channels[1].transport), "udp") == 0);

    iptv::ChannelDetector separate(Group24);
    feed(separate, frame(rtp()), 2);
    feed(separate, frame(ts()), 2);
    feed(separate, frame(rtp(), 8000, Group26), 10);
    CHECK(separate.channels().empty()); // No mixing protocols or groups.
}

void testValidHeaders()
{
    iptv::Channel channel = {};
    for (unsigned int tags = 0; tags <= 2; ++tags) {
        for (bool options : { false, true }) {
            for (unsigned char pt : std::initializer_list<unsigned char>{ 33, 96, 127 }) {
                CHECK(parse(frame(rtp(pt, true), 8000, Group24, tags, options), channel));
                CHECK(channel.port == 8000 && channel.transport == iptv::RtpTs);
            }
            CHECK(parse(frame(ts(), 8000, Group24, tags, options), channel));
            CHECK(channel.transport == iptv::UdpTs);
        }
    }
    CHECK(parse(frame(ts(1)), channel));
    Bytes padded = frame(rtp());
    padded.insert(padded.end(), 32, 0x55); // Ethernet padding is not UDP data.
    CHECK(parse(padded, channel));
}

void testInvalidHeaders()
{
    iptv::Channel channel = {};
    const Bytes good = frame(rtp());
    CHECK(!iptv::parseMediaPacket(nullptr, good.size(), Group24, channel));
    CHECK(!parse(good, channel, 0x0a000001u));
    for (unsigned int tags = 0; tags <= 2; ++tags) {
        Bytes b = frame(rtp(96, true), 8000, Group24, tags, true);
        for (std::size_t size = 0; size < b.size(); ++size)
            CHECK(!iptv::parseMediaPacket(b.data(), size, Group24, channel));
    }
    Bytes b = good; b[12] = 0x86; b[13] = 0xdd; CHECK(!parse(b, channel));
    b = good; b[14] = 0x65; CHECK(!parse(b, channel));
    b = good; b[14] = 0x44; CHECK(!parse(b, channel));
    b = good; put16(b, 16, 20); CHECK(!parse(b, channel));
    b = good; put16(b, 16, 65535); CHECK(!parse(b, channel));
    b = good; b[23] = 6; CHECK(!parse(b, channel));
    b = good; put16(b, 20, 0x2000); CHECK(!parse(b, channel));
    b = good; put16(b, 20, 1); CHECK(!parse(b, channel));
    b = good; put32(b, 30, Group26); CHECK(!parse(b, channel));
    b = good; put16(b, 36, 0); CHECK(!parse(b, channel));
    b = good; put16(b, 38, 7); CHECK(!parse(b, channel));
    b = good; put16(b, 38, 65535); CHECK(!parse(b, channel));
    b = good; put16(b, 38, 8); CHECK(!parse(b, channel));
    CHECK(!parse(frame(Bytes()), channel));
    CHECK(!parse(frame(Bytes(100, 0x47)), channel));
    CHECK(!parse(frame(Bytes(1316, 0x47)), channel));
    CHECK(!parse(frame(rtp(34)), channel)); // Not MP2T/dynamic.

    Bytes payload = rtp(); payload[0] = 0x40;
    CHECK(!parse(frame(payload), channel));
    payload = rtp(); payload[0] = 0x90; put16(payload, 14, 65535);
    CHECK(!parse(frame(payload), channel));
    payload = Bytes(12, 0); payload[0] = 0x8f; payload[1] = 33;
    CHECK(!parse(frame(payload), channel));
    payload = Bytes(12, 0); payload[0] = 0x90; payload[1] = 33;
    CHECK(!parse(frame(payload), channel));
    payload = rtp(33, true); payload.back() = 0;
    CHECK(!parse(frame(payload), channel));
    payload = Bytes(16, 0); payload[0] = 0xa0; payload[1] = 33; payload.back() = 5;
    CHECK(!parse(frame(payload), channel));
    payload = ts(); payload[188] = 0x46;
    CHECK(!parse(frame(payload), channel));
    payload = ts(); payload[1] |= 0x80;
    CHECK(!parse(frame(payload), channel));
    payload = ts(); payload[3] = 0;
    CHECK(!parse(frame(payload), channel));
    payload = ts(); payload[3] = 0x30; payload[4] = 183;
    CHECK(!parse(frame(payload), channel));
    payload[4] = 182; CHECK(parse(frame(payload), channel));
    payload = ts(); payload[3] = 0x20; payload[4] = 182;
    CHECK(!parse(frame(payload), channel));
    payload[4] = 183; CHECK(parse(frame(payload), channel));
}

int main()
{
    testReportedPorts();
    testValidHeaders();
    testInvalidHeaders();
    std::printf("PASS: %u checks (false ports, TS/RTP, VLAN, IPv4, truncation)\n", checks);
    return 0;
}
