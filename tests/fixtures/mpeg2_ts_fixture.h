#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <stdexcept>
#include <vector>

namespace scanner::test_fixtures {

using Bytes = std::vector<unsigned char>;

// Deterministic ISO/IEC 13818-2 (MPEG-2 Video) + ISO/IEC 13818-1 (MPEG-TS)
// fixture builder. Pure code, zero external binaries, zero network I/O.
// Every generated frame is a real MPEG-2 Intra-coded 4:2:0 frame (DC-only
// macroblocks) packaged into valid PAT/PMT/PES 188-byte Transport Stream
// packets that FFmpeg's real mpegts demuxer + mpeg2video decoder decode into
// deterministic YUV420P -> BGRA pixels.

struct YuvColor {
    int y = 128;   // 0..255 (BT.601 studio range: 16..235)
    int cb = 128;  // 0..255 (BT.601 studio range: 16..240)
    int cr = 128;  // 0..255 (BT.601 studio range: 16..240)
};

// Standard BT.601 limited-range primaries for unmistakable decoded pixel checks.
constexpr YuvColor ColorRed{81, 90, 240};
constexpr YuvColor ColorGreen{145, 54, 34};
constexpr YuvColor ColorBlue{41, 240, 110};
constexpr YuvColor ColorWhite{235, 128, 128};
constexpr YuvColor ColorBlack{16, 128, 128};

// ISO/IEC 13818-2 Table 6-3 aspect_ratio_information codes.
enum class Mpeg2Aspect : unsigned {
    Square1x1 = 1,   // SAR 1:1
    Dar4x3 = 2,      // DAR 4:3
    Dar16x9 = 3,     // DAR 16:9
    Dar221x100 = 4,  // DAR 2.21:1
};

struct Mpeg2FrameSpec {
    int width = 64;                           // multiple of 16, <= 16383
    int height = 48;                          // multiple of 16, <= 2800
    Mpeg2Aspect aspect = Mpeg2Aspect::Dar4x3;
    bool lowDelay = false;                    // false => 1-frame delay, requires EOF flush
    bool appendSequenceEnd = false;           // live fragment: EOF ends the access unit
    bool fourQuadrants = true;                // TL=Red, TR=Green, BL=Blue, BR=White
    YuvColor solidColor = ColorRed;           // used when fourQuadrants == false
    unsigned temporalRef = 0;
    bool verticalStripes = false;             // alternating white/black macroblocks for detail checks
};

namespace detail {

class BitWriter {
public:
    void putBits(unsigned value, int count) {
        for (int i = count - 1; i >= 0; --i) {
            current_ = static_cast<unsigned char>((current_ << 1) | ((value >> i) & 1u));
            ++bitsInCurrent_;
            if (bitsInCurrent_ == 8) {
                bytes_.push_back(current_);
                current_ = 0;
                bitsInCurrent_ = 0;
            }
        }
    }

    void alignZero() {
        if (bitsInCurrent_ > 0) {
            putBits(0u, 8 - bitsInCurrent_);
        }
    }

    void putStartCode(unsigned char code) {
        alignZero();
        bytes_.push_back(0x00);
        bytes_.push_back(0x00);
        bytes_.push_back(0x01);
        bytes_.push_back(code);
    }

    const Bytes& bytes() const { return bytes_; }
    Bytes take() {
        alignZero();
        return std::move(bytes_);
    }

private:
    Bytes bytes_;
    unsigned char current_ = 0;
    int bitsInCurrent_ = 0;
};

struct VlcCode {
    unsigned code;
    int length;
};

// ISO/IEC 13818-2 Table B.12: dct_dc_size_luminance (size 0..11)
constexpr std::array<VlcCode, 12> kDcLumVlc{{
    {0x04u, 3},   // 0: 100
    {0x00u, 2},   // 1: 00
    {0x01u, 2},   // 2: 01
    {0x05u, 3},   // 3: 101
    {0x06u, 3},   // 4: 110
    {0x0Eu, 4},   // 5: 1110
    {0x1Eu, 5},   // 6: 11110
    {0x3Eu, 6},   // 7: 111110
    {0x7Eu, 7},   // 8: 1111110
    {0xFEu, 8},   // 9: 11111110
    {0x1FEu, 9},  // 10: 111111110
    {0x1FFu, 9},  // 11: 111111111
}};

// ISO/IEC 13818-2 Table B.13: dct_dc_size_chrominance (size 0..11)
constexpr std::array<VlcCode, 12> kDcChromaVlc{{
    {0x00u, 2},   // 0: 00
    {0x01u, 2},   // 1: 01
    {0x02u, 2},   // 2: 10
    {0x06u, 3},   // 3: 110
    {0x0Eu, 4},   // 4: 1110
    {0x1Eu, 5},   // 5: 11110
    {0x3Eu, 6},   // 6: 111110
    {0x7Eu, 7},   // 7: 1111110
    {0xFEu, 8},   // 8: 11111110
    {0x1FEu, 9},  // 9: 111111110
    {0x3FEu, 10}, // 10: 1111111110
    {0x3FFu, 10}, // 11: 1111111111
}};

inline void encodeDcBlock(BitWriter& bw, int targetDc, int& predictor, bool isLuma) {
    const int clamped = std::clamp(targetDc, 0, 255);
    const int diff = clamped - predictor;
    predictor = clamped;

    int size = 0;
    int absDiff = std::abs(diff);
    while (absDiff > 0) {
        ++size;
        absDiff >>= 1;
    }

    const VlcCode vlc = isLuma ? kDcLumVlc[static_cast<std::size_t>(size)]
                               : kDcChromaVlc[static_cast<std::size_t>(size)];
    bw.putBits(vlc.code, vlc.length);

    if (size > 0) {
        const unsigned additional = (diff > 0)
            ? static_cast<unsigned>(diff)
            : static_cast<unsigned>(diff + ((1 << size) - 1));
        bw.putBits(additional, size);
    }

    // EOB for intra_vlc_format == 1 (ISO/IEC 13818-2 Table B.15): 0110 (4 bits).
    bw.putBits(0x06u, 4);
}

inline void appendCrc32(Bytes& section) {
    std::uint32_t crc = 0xFFFFFFFFu;
    for (unsigned char b : section) {
        crc ^= static_cast<std::uint32_t>(b) << 24;
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc << 1) ^ ((crc & 0x80000000u) ? 0x04C11DB7u : 0u);
        }
    }
    for (int shift = 24; shift >= 0; shift -= 8) {
        section.push_back(static_cast<unsigned char>((crc >> shift) & 0xFFu));
    }
}

inline void appendPsiPacket(Bytes& ts, unsigned pid, const Bytes& section, unsigned& cc) {
    const std::size_t start = ts.size();
    ts.resize(start + 188, 0xFF);
    unsigned char* p = ts.data() + start;
    p[0] = 0x47;
    p[1] = static_cast<unsigned char>(0x40u | ((pid >> 8) & 0x1Fu));
    p[2] = static_cast<unsigned char>(pid & 0xFFu);
    p[3] = static_cast<unsigned char>(0x10u | (cc & 0x0Fu));
    cc = (cc + 1u) & 0x0Fu;
    p[4] = 0x00; // pointer_field
    std::copy(section.begin(), section.end(), p + 5);
}

inline void appendNullPacket(Bytes& ts) {
    const std::size_t start = ts.size();
    ts.resize(start + 188, 0xFF);
    unsigned char* p = ts.data() + start;
    p[0] = 0x47;
    p[1] = 0x1F;
    p[2] = 0xFF;
    p[3] = 0x10;
}

inline Bytes buildPatSection(unsigned programNumber, unsigned pmtPid) {
    Bytes pat{
        0x00, 0xB0, 0x0D,
        0x00, 0x01,
        0xC1,
        0x00, 0x00,
        static_cast<unsigned char>((programNumber >> 8) & 0xFFu),
        static_cast<unsigned char>(programNumber & 0xFFu),
        static_cast<unsigned char>(0xE0u | ((pmtPid >> 8) & 0x1Fu)),
        static_cast<unsigned char>(pmtPid & 0xFFu),
    };
    appendCrc32(pat);
    return pat;
}

struct PmtStreamEntry {
    unsigned char streamType;
    unsigned pid;
};

inline Bytes buildPmtSection(unsigned programNumber, unsigned pcrPid,
                             const std::vector<PmtStreamEntry>& streams) {
    const std::size_t sectionLen = 9u + streams.size() * 5u + 4u;
    Bytes pmt{
        0x02,
        static_cast<unsigned char>(0xB0u | ((sectionLen >> 8) & 0x0Fu)),
        static_cast<unsigned char>(sectionLen & 0xFFu),
        static_cast<unsigned char>((programNumber >> 8) & 0xFFu),
        static_cast<unsigned char>(programNumber & 0xFFu),
        0xC1,
        0x00, 0x00,
        static_cast<unsigned char>(0xE0u | ((pcrPid >> 8) & 0x1Fu)),
        static_cast<unsigned char>(pcrPid & 0xFFu),
        0xF0, 0x00,
    };
    for (const auto& s : streams) {
        pmt.push_back(s.streamType);
        pmt.push_back(static_cast<unsigned char>(0xE0u | ((s.pid >> 8) & 0x1Fu)));
        pmt.push_back(static_cast<unsigned char>(s.pid & 0xFFu));
        pmt.push_back(0xF0);
        pmt.push_back(0x00);
    }
    appendCrc32(pmt);
    return pmt;
}

inline void appendPesPackets(Bytes& ts, unsigned pid, unsigned char streamId,
                             const Bytes& elementary, std::uint64_t pts90k, unsigned& cc) {
    Bytes pes;
    pes.reserve(14u + elementary.size());
    pes.push_back(0x00);
    pes.push_back(0x00);
    pes.push_back(0x01);
    pes.push_back(streamId);
    // PES_packet_length = 0 (unbounded) is standard for video in MPEG-TS;
    // for small audio payloads set exact length if it fits in 16 bits.
    const bool isVideo = (streamId >= 0xE0u && streamId <= 0xEFu);
    const std::size_t payloadPlusExt = 8u + elementary.size();
    if (!isVideo && payloadPlusExt <= 0xFFFFu) {
        pes.push_back(static_cast<unsigned char>((payloadPlusExt >> 8) & 0xFFu));
        pes.push_back(static_cast<unsigned char>(payloadPlusExt & 0xFFu));
    } else {
        pes.push_back(0x00);
        pes.push_back(0x00);
    }
    pes.push_back(0x80); // marker '10'
    pes.push_back(0x80); // PTS present
    pes.push_back(0x05); // PTS length = 5 bytes
    // 33-bit PTS encoding: 0010 [32..30] 1 [29..15] 1 [14..0] 1
    pes.push_back(static_cast<unsigned char>(0x21u | (((pts90k >> 30) & 0x07u) << 1)));
    pes.push_back(static_cast<unsigned char>((pts90k >> 22) & 0xFFu));
    pes.push_back(static_cast<unsigned char>(0x01u | (((pts90k >> 15) & 0x7Fu) << 1)));
    pes.push_back(static_cast<unsigned char>((pts90k >> 7) & 0xFFu));
    pes.push_back(static_cast<unsigned char>(0x01u | ((pts90k & 0x7Fu) << 1)));
    pes.insert(pes.end(), elementary.begin(), elementary.end());

    std::size_t pos = 0;
    bool first = true;
    while (pos < pes.size()) {
        const std::size_t remaining = pes.size() - pos;
        const std::size_t start = ts.size();
        ts.resize(start + 188, 0xFF);
        unsigned char* p = ts.data() + start;
        p[0] = 0x47;
        p[1] = static_cast<unsigned char>((first ? 0x40u : 0x00u) | ((pid >> 8) & 0x1Fu));
        p[2] = static_cast<unsigned char>(pid & 0xFFu);

        if (remaining >= 184u) {
            p[3] = static_cast<unsigned char>(0x10u | (cc & 0x0Fu));
            std::copy(pes.begin() + static_cast<std::ptrdiff_t>(pos),
                      pes.begin() + static_cast<std::ptrdiff_t>(pos + 184u), p + 4);
            pos += 184u;
        } else {
            const std::size_t pad = 184u - remaining;
            p[3] = static_cast<unsigned char>(0x30u | (cc & 0x0Fu));
            p[4] = static_cast<unsigned char>(pad - 1u);
            if (pad >= 2u) {
                p[5] = 0x00; // adaptation flags
            }
            std::copy(pes.begin() + static_cast<std::ptrdiff_t>(pos), pes.end(), p + 4 + pad);
            pos = pes.size();
        }
        cc = (cc + 1u) & 0x0Fu;
        first = false;
    }
}

} // namespace detail

// Generates a valid ISO/IEC 13818-2 MPEG-2 video elementary stream containing a
// single Intra-coded frame.
inline Bytes buildMpeg2IntraElementaryStream(const Mpeg2FrameSpec& spec) {
    if (spec.width <= 0 || spec.height <= 0 || (spec.width % 16) != 0 || (spec.height % 16) != 0) {
        throw std::invalid_argument("MPEG-2 dimensions must be positive multiples of 16");
    }
    if (spec.width > 16383 || spec.height > 2800) {
        throw std::invalid_argument("MPEG-2 dimensions exceed builder range");
    }

    detail::BitWriter bw;

    // 1. Sequence Header (00 00 01 B3)
    bw.putStartCode(0xB3);
    bw.putBits(static_cast<unsigned>(spec.width) & 0xFFFu, 12);
    bw.putBits(static_cast<unsigned>(spec.height) & 0xFFFu, 12);
    bw.putBits(static_cast<unsigned>(spec.aspect) & 0xFu, 4);
    bw.putBits(3u, 4);       // frame_rate_code = 3 (25 fps)
    bw.putBits(0x3FFFFu, 18);// bit_rate_value (unspecified/VBR)
    bw.putBits(1u, 1);       // marker_bit
    bw.putBits(20u, 10);     // vbv_buffer_size_value
    bw.putBits(0u, 1);       // constrained_parameters_flag
    bw.putBits(0u, 1);       // load_intra_quantiser_matrix
    bw.putBits(0u, 1);       // load_non_intra_quantiser_matrix

    // 2. Sequence Extension (00 00 01 B5, id = 1)
    bw.putStartCode(0xB5);
    bw.putBits(1u, 4);                                            // extension_start_code_id = 1
    bw.putBits(0x48u, 8);                                         // Main Profile @ Main Level
    bw.putBits(1u, 1);                                            // progressive_sequence = 1
    bw.putBits(1u, 2);                                            // chroma_format = 4:2:0
    bw.putBits((static_cast<unsigned>(spec.width) >> 12) & 0x3u, 2);
    bw.putBits((static_cast<unsigned>(spec.height) >> 12) & 0x3u, 2);
    bw.putBits(0u, 12);                                           // bit_rate_extension
    bw.putBits(1u, 1);                                            // marker_bit
    bw.putBits(0u, 8);                                            // vbv_buffer_size_extension
    bw.putBits(spec.lowDelay ? 1u : 0u, 1);                       // low_delay
    bw.putBits(0u, 2);                                            // frame_rate_extension_n
    bw.putBits(0u, 5);                                            // frame_rate_extension_d

    // 3. Picture Header (00 00 01 00)
    bw.putStartCode(0x00);
    bw.putBits(spec.temporalRef & 0x3FFu, 10);
    bw.putBits(1u, 3);       // picture_coding_type = I (1)
    bw.putBits(0xFFFFu, 16); // vbv_delay
    bw.putBits(0u, 1);       // extra_bit_picture

    // 4. Picture Coding Extension (00 00 01 B5, id = 8)
    bw.putStartCode(0xB5);
    bw.putBits(8u, 4);   // extension_start_code_id = 8
    bw.putBits(15u, 4);  // f_code[0][0]
    bw.putBits(15u, 4);  // f_code[0][1]
    bw.putBits(15u, 4);  // f_code[1][0]
    bw.putBits(15u, 4);  // f_code[1][1]
    bw.putBits(0u, 2);   // intra_dc_precision = 0 (8-bit)
    bw.putBits(3u, 2);   // picture_structure = 3 (frame)
    bw.putBits(0u, 1);   // top_field_first
    bw.putBits(1u, 1);   // frame_pred_frame_dct = 1
    bw.putBits(0u, 1);   // concealment_motion_vectors
    bw.putBits(0u, 1);   // q_scale_type = 0 (linear)
    bw.putBits(1u, 1);   // intra_vlc_format = 1 (Table B.15, EOB = 0110)
    bw.putBits(0u, 1);   // alternate_scan = 0 (zig-zag)
    bw.putBits(0u, 1);   // repeat_first_field
    bw.putBits(1u, 1);   // chroma_420_type = 1
    bw.putBits(1u, 1);   // progressive_frame = 1
    bw.putBits(0u, 1);   // composite_display_flag = 0

    // 5. Slices (one slice per macroblock row; vertical_size <= 2800 => 1..175)
    const int mbWidth = spec.width / 16;
    const int mbHeight = spec.height / 16;
    for (int mbY = 0; mbY < mbHeight; ++mbY) {
        bw.putStartCode(static_cast<unsigned char>(mbY + 1));
        bw.putBits(1u, 5); // quantiser_scale_code = 1
        bw.putBits(0u, 1); // extra_bit_slice = 0

        int predY = 128;
        int predCb = 128;
        int predCr = 128;

        for (int mbX = 0; mbX < mbWidth; ++mbX) {
            // macroblock_address_increment = 1 (code '1', 1 bit)
            bw.putBits(1u, 1);
            // macroblock_type for I-frame: Intra, no quant (code '1', 1 bit)
            bw.putBits(1u, 1);

            YuvColor color = spec.solidColor;
            if (spec.fourQuadrants) {
                const bool right = (mbX >= mbWidth / 2);
                const bool bottom = (mbY >= mbHeight / 2);
                if (!bottom && !right) color = ColorRed;
                else if (!bottom && right) color = ColorGreen;
                else if (bottom && !right) color = ColorBlue;
                else color = ColorWhite;
            }
            if (spec.verticalStripes) color = (mbX % 2) ? ColorBlack : ColorWhite;

            // 4 Y blocks (8x8 each) + 1 Cb + 1 Cr
            detail::encodeDcBlock(bw, color.y, predY, true);
            detail::encodeDcBlock(bw, color.y, predY, true);
            detail::encodeDcBlock(bw, color.y, predY, true);
            detail::encodeDcBlock(bw, color.y, predY, true);
            detail::encodeDcBlock(bw, color.cb, predCb, false);
            detail::encodeDcBlock(bw, color.cr, predCr, false);
        }
    }

    // Optional sequence end. The strict FFmpeg buffer check rejects this tail
    // in a final slice packet; normal live-fragment fixtures end at slice data.
    if (spec.appendSequenceEnd) {
        bw.putStartCode(0xB7);
    }
    return bw.take();
}

// Wraps an MPEG-2 video elementary stream into a complete 188-byte MPEG-TS.
inline Bytes wrapMpeg2VideoInTs(const Bytes& es, unsigned videoPid = 0x0101u,
                                unsigned extraNullPackets = 4u) {
    Bytes ts;
    unsigned patCc = 0;
    unsigned pmtCc = 0;
    unsigned videoCc = 0;
    const Bytes pat = detail::buildPatSection(1u, 0x0100u);
    const Bytes pmt = detail::buildPmtSection(1u, videoPid, {{0x02u, videoPid}});

    detail::appendPsiPacket(ts, 0x0000u, pat, patCc);
    detail::appendPsiPacket(ts, 0x0100u, pmt, pmtCc);
    detail::appendPesPackets(ts, videoPid, 0xE0u, es, 90000u, videoCc);
    // Repeat PAT/PMT and pad with null packets so demuxer packet-size detection
    // always has plenty of 0x47 sync markers even for tiny single-frame streams.
    detail::appendPsiPacket(ts, 0x0000u, pat, patCc);
    detail::appendPsiPacket(ts, 0x0100u, pmt, pmtCc);
    for (unsigned i = 0; i < extraNullPackets; ++i) {
        detail::appendNullPacket(ts);
    }
    return ts;
}

inline Bytes buildMpeg2TsFixture(const Mpeg2FrameSpec& spec, unsigned extraNullPackets = 4u) {
    return wrapMpeg2VideoInTs(buildMpeg2IntraElementaryStream(spec), 0x0101u, extraNullPackets);
}

// Builds a valid MPEG-TS containing only an audio stream (no video stream).
inline Bytes buildAudioOnlyTsFixture() {
    Bytes ts;
    unsigned patCc = 0;
    unsigned pmtCc = 0;
    unsigned audioCc = 0;
    const Bytes pat = detail::buildPatSection(1u, 0x0100u);
    const Bytes pmt = detail::buildPmtSection(1u, 0x0102u, {{0x0Fu, 0x0102u}}); // ADTS AAC

    // Minimal synthetic ADTS frame payload (audio only, zero video PIDs).
    const Bytes audioPayload{0xFF, 0xF1, 0x50, 0x80, 0x01, 0x1F, 0xFC, 0x00};

    detail::appendPsiPacket(ts, 0x0000u, pat, patCc);
    detail::appendPsiPacket(ts, 0x0100u, pmt, pmtCc);
    detail::appendPesPackets(ts, 0x0102u, 0xC0u, audioPayload, 90000u, audioCc);
    detail::appendPsiPacket(ts, 0x0000u, pat, patCc);
    detail::appendPsiPacket(ts, 0x0100u, pmt, pmtCc);
    for (unsigned i = 0; i < 4u; ++i) {
        detail::appendNullPacket(ts);
    }
    return ts;
}

// Builds a truncated MPEG-2 TS where the picture has valid headers and only
// the first macroblock row before EOF (incomplete picture, no sequence end).
inline Bytes buildTruncatedMpeg2TsFixture() {
    Mpeg2FrameSpec spec;
    spec.width = 64;
    spec.height = 64;
    spec.aspect = Mpeg2Aspect::Dar4x3;
    spec.lowDelay = false;
    spec.appendSequenceEnd = false;
    Bytes es = buildMpeg2IntraElementaryStream(spec);
    // Truncate in the middle of the slice bitstream so FFmpeg sees truncated/damaged frame.
    if (es.size() > 40u) {
        es.resize(es.size() / 2u);
    }
    return wrapMpeg2VideoInTs(es, 0x0101u, 4u);
}

// Builds an MPEG-2 TS whose headers advertise > 16,777,216 pixels (8208 x 2048 = 16,809,984)
// so codec->max_pixels / PixelLimit must reject it early without OOM or frame output.
inline Bytes buildOversizedDimensionsMpeg2TsFixture() {
    detail::BitWriter bw;
    constexpr unsigned kWidth = 8208u;  // > 4096, uses 2-bit horizontal_size_extension
    constexpr unsigned kHeight = 2048u; // <= 2800; 8208 * 2048 = 16,809,984 > 16,777,216

    // Sequence Header
    bw.putStartCode(0xB3);
    bw.putBits(kWidth & 0xFFFu, 12);
    bw.putBits(kHeight & 0xFFFu, 12);
    bw.putBits(static_cast<unsigned>(Mpeg2Aspect::Dar16x9), 4);
    bw.putBits(3u, 4);
    bw.putBits(0x3FFFFu, 18);
    bw.putBits(1u, 1);
    bw.putBits(20u, 10);
    bw.putBits(0u, 1);
    bw.putBits(0u, 1);
    bw.putBits(0u, 1);

    // Sequence Extension
    bw.putStartCode(0xB5);
    bw.putBits(1u, 4);
    bw.putBits(0x48u, 8);
    bw.putBits(1u, 1);
    bw.putBits(1u, 2);
    bw.putBits((kWidth >> 12) & 0x3u, 2);
    bw.putBits((kHeight >> 12) & 0x3u, 2);
    bw.putBits(0u, 12);
    bw.putBits(1u, 1);
    bw.putBits(0u, 8);
    bw.putBits(1u, 1); // low_delay = 1
    bw.putBits(0u, 2);
    bw.putBits(0u, 5);

    // Picture Header
    bw.putStartCode(0x00);
    bw.putBits(0u, 10);
    bw.putBits(1u, 3);
    bw.putBits(0xFFFFu, 16);
    bw.putBits(0u, 1);

    // Picture Coding Extension
    bw.putStartCode(0xB5);
    bw.putBits(8u, 4);
    bw.putBits(15u, 4);
    bw.putBits(15u, 4);
    bw.putBits(15u, 4);
    bw.putBits(15u, 4);
    bw.putBits(0u, 2);
    bw.putBits(3u, 2);
    bw.putBits(0u, 1);
    bw.putBits(1u, 1);
    bw.putBits(0u, 1);
    bw.putBits(0u, 1);
    bw.putBits(1u, 1);
    bw.putBits(0u, 1);
    bw.putBits(0u, 1);
    bw.putBits(1u, 1);
    bw.putBits(1u, 1);
    bw.putBits(0u, 1);

    // First slice header so decoder enters picture/dimension setup (ff_set_dimensions).
    bw.putStartCode(0x01);
    bw.putBits(1u, 5);
    bw.putBits(0u, 1);
    bw.putBits(1u, 1);
    bw.putBits(1u, 1);
    bw.putStartCode(0xB7);

    return wrapMpeg2VideoInTs(bw.take(), 0x0101u, 4u);
}

// Builds a valid TS packet stream carrying corrupted MPEG-2 video slice data.
inline Bytes buildCorruptVideoMpeg2TsFixture() {
    Bytes es = buildMpeg2IntraElementaryStream(Mpeg2FrameSpec{});
    // Corrupt bytes inside the slice payload (after the first slice start code 00 00 01 01).
    for (std::size_t i = 0; i + 4 < es.size(); ++i) {
        if (es[i] == 0x00 && es[i + 1] == 0x00 && es[i + 2] == 0x01 && es[i + 3] == 0x01) {
            // Set quantiser_scale_code = 0 (forbidden by ISO/IEC 13818-2) and corrupt slice bitstream.
            es[i + 4] = 0x00;
            for (std::size_t j = i + 5; j < es.size() && j < i + 28; ++j) {
                es[j] = static_cast<unsigned char>((j & 1u) ? 0x00u : 0xA5u);
            }
            break;
        }
    }
    return wrapMpeg2VideoInTs(es, 0x0101u, 4u);
}

} // namespace scanner::test_fixtures
