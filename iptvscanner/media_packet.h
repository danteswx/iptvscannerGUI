#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <utility>
#include <vector>

namespace iptv {

enum Transport { RtpTs, UdpTs };

struct Channel {
    std::uint16_t port; // Host byte order, always the UDP destination port.
    Transport transport;
};

inline const char* scheme(Transport transport)
{
    return transport == RtpTs ? "rtp" : "udp";
}

inline std::uint16_t read16(const unsigned char* p)
{
    return static_cast<std::uint16_t>((p[0] << 8) | p[1]);
}

inline std::uint32_t read32(const unsigned char* p)
{
    return (static_cast<std::uint32_t>(p[0]) << 24) |
        (static_cast<std::uint32_t>(p[1]) << 16) |
        (static_cast<std::uint32_t>(p[2]) << 8) | p[3];
}

inline bool isTransportStream(const unsigned char* p, std::size_t size)
{
    // MPEG-TS over UDP/RTP carries an integral number of 188-byte TS packets.
    if (size < 188 || size % 188 != 0)
        return false;
    for (std::size_t offset = 0; offset < size; offset += 188) {
        const unsigned char* ts = p + offset;
        const unsigned int adaptation = (ts[3] >> 4) & 3;
        if (ts[0] != 0x47 || (ts[1] & 0x80) != 0 || adaptation == 0)
            return false;
        if ((adaptation == 2 && ts[4] != 183) ||
            (adaptation == 3 && ts[4] > 182))
            return false;
    }
    return true;
}

inline bool isRtpTransportStream(const unsigned char* p, std::size_t size)
{
    if (size < 12 || (p[0] >> 6) != 2)
        return false;
    const unsigned int payloadType = p[1] & 0x7f;
    // Static MP2T (33), or a dynamic payload whose actual content is TS.
    // This also excludes RTCP and other static RTP payload types.
    if (payloadType != 33 && payloadType < 96)
        return false;
    std::size_t headerSize = 12 + 4 * (p[0] & 0x0f);
    if (headerSize > size)
        return false;
    if ((p[0] & 0x10) != 0) {
        if (size - headerSize < 4)
            return false;
        const std::size_t extensionSize = 4 + 4 * read16(p + headerSize + 2);
        if (extensionSize > size - headerSize)
            return false;
        headerSize += extensionSize;
    }
    std::size_t payloadSize = size - headerSize;
    if ((p[0] & 0x20) != 0) {
        const unsigned int padding = p[size - 1];
        if (padding == 0 || padding > payloadSize)
            return false;
        payloadSize -= padding;
    }
    return isTransportStream(p + headerSize, payloadSize);
}

// Parse only captured bytes. No packed-struct casts or assumed IP header size.
// group is the multicast destination IPv4 address in host byte order.
inline bool parseMediaPacket(const unsigned char* frame, std::size_t caplen,
    std::uint32_t group, Channel& channel)
{
    if (!frame || caplen < 14 || (group & 0xf0000000u) != 0xe0000000u)
        return false;
    std::size_t offset = 14;
    std::uint16_t etherType = read16(frame + 12);
    unsigned int tags = 0;
    while (etherType == 0x8100 || etherType == 0x88a8) {
        if (++tags > 2 || caplen - offset < 4)
            return false;
        etherType = read16(frame + offset + 2);
        offset += 4;
    }
    if (etherType != 0x0800 || caplen - offset < 20)
        return false;
    const unsigned char* ip = frame + offset;
    const std::size_t ipHeaderSize = (ip[0] & 0x0f) * 4;
    const std::size_t ipSize = read16(ip + 2);
    if ((ip[0] >> 4) != 4 || ipHeaderSize < 20 ||
        ipSize < ipHeaderSize + 8 || ipSize > caplen - offset ||
        ip[9] != 17 || read32(ip + 16) != group)
        return false;
    // Do not interpret non-initial fragments as UDP headers, or accept partial TS.
    // IPv4 reassembly is deliberately out of scope for this Ethernet scanner.
    if ((read16(ip + 6) & 0x3fffu) != 0)
        return false;
    const unsigned char* udp = ip + ipHeaderSize;
    const std::size_t udpSize = read16(udp + 4);
    if (udpSize < 8 || udpSize != ipSize - ipHeaderSize || read16(udp + 2) == 0)
        return false;
    const unsigned char* payload = udp + 8;
    const std::size_t payloadSize = udpSize - 8;
    if (isTransportStream(payload, payloadSize))
        channel.transport = UdpTs;
    else if (isRtpTransportStream(payload, payloadSize))
        channel.transport = RtpTs;
    else
        return false;
    channel.port = read16(udp + 2);
    return true;
}

class ChannelDetector {
public:
    enum { MinimumPackets = 3 };

    explicit ChannelDetector(std::uint32_t group) : group_(group) {}

    bool observe(const unsigned char* frame, std::size_t caplen)
    {
        Channel channel = {};
        if (!parseMediaPacket(frame, caplen, group_, channel))
            return false;
        unsigned int& count = counts_[std::make_pair(channel.port, channel.transport)];
        if (count < MinimumPackets)
            ++count;
        return true;
    }

    std::vector<Channel> channels() const
    {
        std::vector<Channel> result;
        for (const auto& entry : counts_) {
            if (entry.second >= MinimumPackets) {
                Channel channel = { entry.first.first, entry.first.second };
                result.push_back(channel);
            }
        }
        return result;
    }

private:
    std::uint32_t group_;
    std::map<std::pair<std::uint16_t, Transport>, unsigned int> counts_;
};

} // namespace iptv
