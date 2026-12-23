// Dependency-free PNG (stored-deflate) + base64 for MCP image results.
// No external libraries, no temporary files: the BGRA preview frame is encoded in memory.
#pragma once
#include "media_capture.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <utility>
namespace scanner {
namespace mcp {
inline const std::array<std::uint32_t, 256>& crcTable() {
    static const std::array<std::uint32_t, 256> table = [] {
        std::array<std::uint32_t, 256> values{};
        for (std::uint32_t i = 0; i < 256; ++i) {
            std::uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1u) ? (0xedb88320u ^ (c >> 1)) : (c >> 1);
            values[i] = c;
        }
        return values;
    }();
    return table;
}

inline std::uint32_t crc32Of(const unsigned char* data, size_t length) {
    const auto& table = crcTable();
    std::uint32_t crc = 0xffffffffu;
    for (size_t i = 0; i < length; ++i) crc = table[(crc ^ data[i]) & 0xffu] ^ (crc >> 8);
    return crc ^ 0xffffffffu;
}

inline void appendBigEndian(std::string& out, std::uint32_t value) {
    out.push_back(static_cast<char>((value >> 24) & 0xffu));
    out.push_back(static_cast<char>((value >> 16) & 0xffu));
    out.push_back(static_cast<char>((value >> 8) & 0xffu));
    out.push_back(static_cast<char>(value & 0xffu));
}

inline void appendChunk(std::string& out, const char* type, const std::string& data) {
    appendBigEndian(out, static_cast<std::uint32_t>(data.size()));
    const size_t start = out.size();
    out.append(type, 4);
    out.append(data);
    const std::uint32_t crc = crc32Of(reinterpret_cast<const unsigned char*>(out.data() + start), 4 + data.size());
    appendBigEndian(out, crc);
}

// Encodes a top-down BGRA frame as an 8-bit RGB PNG. Valid for any decoder.
inline bool encodePng(const VideoFrame& frame, std::string& output, std::string& error) {
    error.clear();
    output.clear();
    if (frame.width <= 0 || frame.height <= 0) { error = "frame has no pixels"; return false; }
    const size_t width = static_cast<size_t>(frame.width), height = static_cast<size_t>(frame.height);
    if (width > 16384u || height > 16384u) { error = "frame dimensions exceed encoder limits"; return false; }
    if (frame.bgra.size() != width * height * 4u) { error = "frame buffer size mismatch"; return false; }

    const size_t rowBytes = width * 3u;
    std::string raw;
    raw.reserve((rowBytes + 1u) * height);
    for (size_t y = 0; y < height; ++y) {
        raw.push_back('\0'); // filter type 0 (None)
        const unsigned char* row = frame.bgra.data() + y * width * 4u;
        for (size_t x = 0; x < width; ++x) {
            raw.push_back(static_cast<char>(row[x * 4u + 2u]));
            raw.push_back(static_cast<char>(row[x * 4u + 1u]));
            raw.push_back(static_cast<char>(row[x * 4u + 0u]));
        }
    }

    std::string stream;
    stream.reserve(raw.size() + raw.size() / 65535u * 5u + 16u);
    stream.push_back(static_cast<char>(0x78)); // zlib header: deflate, 32K window, no preset dictionary
    stream.push_back(static_cast<char>(0x01));
    size_t offset = 0;
    while (offset < raw.size()) {
        const size_t length = (std::min)(static_cast<size_t>(65535u), raw.size() - offset);
        const bool last = offset + length >= raw.size();
        stream.push_back(static_cast<char>(last ? 0x01 : 0x00)); // BFINAL | BTYPE=00 (stored)
        stream.push_back(static_cast<char>(length & 0xffu));
        stream.push_back(static_cast<char>((length >> 8) & 0xffu));
        const std::uint16_t complement = static_cast<std::uint16_t>(~static_cast<std::uint16_t>(length));
        stream.push_back(static_cast<char>(complement & 0xffu));
        stream.push_back(static_cast<char>((complement >> 8) & 0xffu));
        stream.append(raw, offset, length);
        offset += length;
    }
    std::uint32_t low = 1, high = 0;
    for (size_t i = 0; i < raw.size(); ++i) {
        low = (low + static_cast<unsigned char>(raw[i])) % 65521u;
        high = (high + low) % 65521u;
    }
    appendBigEndian(stream, (high << 16) | low);

    std::string png;
    const unsigned char signature[8] = {0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a};
    png.append(reinterpret_cast<const char*>(signature), sizeof(signature));
    std::string header;
    appendBigEndian(header, static_cast<std::uint32_t>(frame.width));
    appendBigEndian(header, static_cast<std::uint32_t>(frame.height));
    header.push_back(static_cast<char>(8)); // bit depth
    header.push_back(static_cast<char>(2)); // color type: truecolour RGB
    header.push_back(static_cast<char>(0)); // compression: deflate
    header.push_back(static_cast<char>(0)); // filter method 0
    header.push_back(static_cast<char>(0)); // no interlace
    appendChunk(png, "IHDR", header);
    appendChunk(png, "IDAT", stream);
    appendChunk(png, "IEND", std::string());
    output = std::move(png);
    return true;
}

inline std::string base64Encode(const std::string& data) {
    static const char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((data.size() + 2u) / 3u) * 4u);
    size_t i = 0;
    while (i + 3u <= data.size()) {
        const unsigned a = static_cast<unsigned char>(data[i]);
        const unsigned b = static_cast<unsigned char>(data[i + 1u]);
        const unsigned c = static_cast<unsigned char>(data[i + 2u]);
        out.push_back(alphabet[a >> 2]);
        out.push_back(alphabet[((a & 3u) << 4) | (b >> 4)]);
        out.push_back(alphabet[((b & 15u) << 2) | (c >> 6)]);
        out.push_back(alphabet[c & 63u]);
        i += 3u;
    }
    if (i + 1u == data.size()) {
        const unsigned a = static_cast<unsigned char>(data[i]);
        out.push_back(alphabet[a >> 2]);
        out.push_back(alphabet[(a & 3u) << 4]);
        out.push_back('=');
        out.push_back('=');
    } else if (i + 2u == data.size()) {
        const unsigned a = static_cast<unsigned char>(data[i]);
        const unsigned b = static_cast<unsigned char>(data[i + 1u]);
        out.push_back(alphabet[a >> 2]);
        out.push_back(alphabet[((a & 3u) << 4) | (b >> 4)]);
        out.push_back(alphabet[(b & 15u) << 2]);
        out.push_back('=');
    }
    return out;
}

} // namespace mcp
} // namespace scanner
