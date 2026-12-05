#pragma once
#include "../iptvscanner/media_packet.h"

namespace scanner {
// Non-owning view, valid only until the next read on the capture handle.
struct TransportStreamView {
    const unsigned char* data = nullptr;
    std::size_t size = 0;
};

// The existing parser is the authority for Ethernet/VLAN, IPv4, UDP and TS
// validation. Recover offsets only after it has validated every length.
inline bool extractTransportStream(const unsigned char* frame, std::size_t caplen,
    std::uint32_t group, std::uint16_t port, iptv::Transport transport,
    TransportStreamView& result)
{
    result = {};
    iptv::Channel channel = {};
    if (!iptv::parseMediaPacket(frame, caplen, group, channel) ||
        channel.port != port || channel.transport != transport)
        return false;

    std::size_t ipOffset = 14;
    std::uint16_t etherType = iptv::read16(frame + 12);
    while (etherType == 0x8100 || etherType == 0x88a8) {
        etherType = iptv::read16(frame + ipOffset + 2);
        ipOffset += 4;
    }
    const unsigned char* ip = frame + ipOffset;
    const unsigned char* udp = ip + (ip[0] & 0x0f) * 4;
    const unsigned char* payload = udp + 8;
    std::size_t size = iptv::read16(udp + 4) - 8;
    if (transport == iptv::RtpTs) {
        // Keep the extraction contract safe if the upstream parser changes.
        if (!iptv::isRtpTransportStream(payload, size))
            return false;
        std::size_t header = 12 + 4 * (payload[0] & 0x0f);
        if ((payload[0] & 0x10) != 0)
            header += 4 + 4 * iptv::read16(payload + header + 2);
        if ((payload[0] & 0x20) != 0)
            size -= payload[size - 1];
        payload += header;
        size -= header;
    }
    if (!iptv::isTransportStream(payload, size))
        return false;
    result.data = payload;
    result.size = size;
    return true;
}
} // namespace scanner
