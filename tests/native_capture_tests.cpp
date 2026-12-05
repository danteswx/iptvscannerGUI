#include "../native/core.h"
#include "../native/media_capture.h"
#include "fixtures/mpeg2_ts_fixture.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4244)
#endif
extern "C" {
#include <libavutil/log.h>
}
#ifdef _MSC_VER
#pragma warning(pop)
#endif

using namespace scanner;
using namespace scanner::test_fixtures;
using Clock = std::chrono::steady_clock;

namespace {

unsigned gChecks = 0;

void check(bool ok, const char* message) {
    ++gChecks;
    if (!ok) {
        throw std::runtime_error(message);
    }
}

struct BgraPixel {
    unsigned char b = 0;
    unsigned char g = 0;
    unsigned char r = 0;
    unsigned char a = 0;
};

BgraPixel samplePixel(const VideoFrame& frame, int x, int y) {
    check(x >= 0 && x < frame.width && y >= 0 && y < frame.height, "sample coordinate in bounds");
    const std::size_t idx = (static_cast<std::size_t>(y) * static_cast<std::size_t>(frame.width) +
                             static_cast<std::size_t>(x)) * 4u;
    check(idx + 3u < frame.bgra.size(), "pixel buffer index in bounds");
    return {frame.bgra[idx], frame.bgra[idx + 1u], frame.bgra[idx + 2u], frame.bgra[idx + 3u]};
}

void verifyAlphaOpaque(const VideoFrame& frame) {
    check(frame.bgra.size() ==
          static_cast<std::size_t>(frame.width) * static_cast<std::size_t>(frame.height) * 4u,
          "bgra buffer size matches width * height * 4");
    for (std::size_t i = 3u; i < frame.bgra.size(); i += 4u) {
        if (frame.bgra[i] != 0xFFu) {
            check(false, "decoded BGRA alpha channel must be opaque 255");
        }
    }
}

void verifyFourQuadrants(const VideoFrame& frame) {
    verifyAlphaOpaque(frame);

    const int leftX = frame.width / 4;
    const int rightX = (frame.width * 3) / 4;
    const int topY = frame.height / 4;
    const int bottomY = (frame.height * 3) / 4;

    const BgraPixel tl = samplePixel(frame, leftX, topY);
    const BgraPixel tr = samplePixel(frame, rightX, topY);
    const BgraPixel bl = samplePixel(frame, leftX, bottomY);
    const BgraPixel br = samplePixel(frame, rightX, bottomY);

    // Top-Left: Red
    check(tl.r > 200u && tl.g < 50u && tl.b < 50u && tl.a == 255u,
          "top-left quadrant decoded as red");
    // Top-Right: Green
    check(tr.r < 50u && tr.g > 200u && tr.b < 50u && tr.a == 255u,
          "top-right quadrant decoded as green");
    // Bottom-Left: Blue
    check(bl.r < 50u && bl.g < 50u && bl.b > 200u && bl.a == 255u,
          "bottom-left quadrant decoded as blue");
    // Bottom-Right: White
    check(br.r > 220u && br.g > 220u && br.b > 220u && br.a == 255u,
          "bottom-right quadrant decoded as white");
}

void testRealDecodeAndAspectRatios() {
    const std::atomic<bool> cancelled{false};
    const auto futureDeadline = []() { return Clock::now() + std::chrono::seconds(5); };

    // 1. Small 4:3 source: retain its 64x48 pixels rather than inflate to the preview cap.
    {
        Mpeg2FrameSpec spec;
        spec.width = 64;
        spec.height = 48;
        spec.aspect = Mpeg2Aspect::Dar4x3;
        spec.lowDelay = false;
        spec.appendSequenceEnd = false;
        spec.fourQuadrants = true;

        const Bytes ts = buildMpeg2TsFixture(spec);
        const CaptureResult res = decodeTransportFrame(ts, futureDeadline(), cancelled);
        check(res.frame != nullptr, "4:3 MPEG-2 fixture must decode a real frame");
        check(res.note == L"已获取完整画面。", "4:3 decode note must indicate success");
        check(res.frame->width == 64 && res.frame->height == 48,
              "small 4:3 source retains 64x48 pixels");
        verifyFourQuadrants(*res.frame);
    }

    // 2. 16:9 DAR: correct non-square SAR at the source height (85x48 after rounding).
    {
        Mpeg2FrameSpec spec;
        spec.width = 64;
        spec.height = 48;
        spec.aspect = Mpeg2Aspect::Dar16x9;
        spec.lowDelay = false;
        spec.appendSequenceEnd = false;
        spec.fourQuadrants = true;

        const Bytes ts = buildMpeg2TsFixture(spec);
        const CaptureResult res = decodeTransportFrame(ts, futureDeadline(), cancelled);
        check(res.frame != nullptr, "16:9 anamorphic MPEG-2 fixture must decode");
        check(res.frame->width == 85 && res.frame->height == 48,
              "small 16:9 source corrects SAR without vertical inflation");
        verifyFourQuadrants(*res.frame);
    }

    // 3. Coded 64x32 with DAR 4:3 => SAR 2:3 => 43x32 after rounding.
    //    This proves SAR, not the raw coded aspect, determines the display width.
    {
        Mpeg2FrameSpec spec;
        spec.width = 64;
        spec.height = 32;
        spec.aspect = Mpeg2Aspect::Dar4x3;
        spec.lowDelay = false;
        spec.appendSequenceEnd = false;
        spec.fourQuadrants = true;

        const Bytes ts = buildMpeg2TsFixture(spec);
        const CaptureResult res = decodeTransportFrame(ts, futureDeadline(), cancelled);
        check(res.frame != nullptr, "anamorphic 64x32->4:3 fixture must decode");
        check(res.frame->width == 43 && res.frame->height == 32,
              "anamorphic SAR 2:3 corrects coded 64x32 to 43x32");
        verifyFourQuadrants(*res.frame);
    }

    // 4. Coded 32x32 with DAR 16:9 => 57x32 after SAR correction.
    {
        Mpeg2FrameSpec spec;
        spec.width = 32;
        spec.height = 32;
        spec.aspect = Mpeg2Aspect::Dar16x9;
        spec.lowDelay = false;
        spec.appendSequenceEnd = false;
        spec.fourQuadrants = true;

        const Bytes ts = buildMpeg2TsFixture(spec);
        const CaptureResult res = decodeTransportFrame(ts, futureDeadline(), cancelled);
        check(res.frame != nullptr, "anamorphic 32x32->16:9 fixture must decode");
        check(res.frame->width == 57 && res.frame->height == 32,
              "anamorphic SAR 16:9 corrects coded 32x32 to 57x32");
        verifyFourQuadrants(*res.frame);
    }

    // 5. Small square pixels remain 32x32.
    {
        Mpeg2FrameSpec spec;
        spec.width = 32;
        spec.height = 32;
        spec.aspect = Mpeg2Aspect::Square1x1;
        spec.lowDelay = true;
        spec.appendSequenceEnd = false;
        spec.fourQuadrants = true;

        const Bytes ts = buildMpeg2TsFixture(spec);
        const CaptureResult res = decodeTransportFrame(ts, futureDeadline(), cancelled);
        if (!res.frame) std::cerr << "square fixture decoder note: " << scanner::utf8(res.note) << std::endl;
        check(res.frame != nullptr, "square 1:1 MPEG-2 fixture must decode");
        check(res.frame->width == 32 && res.frame->height == 32,
              "small square source is not inflated to the preview cap");
        verifyFourQuadrants(*res.frame);
    }

    // 6. Wide 2.21:1 DAR: 71x32 after SAR correction.
    {
        Mpeg2FrameSpec spec;
        spec.width = 64;
        spec.height = 32;
        spec.aspect = Mpeg2Aspect::Dar221x100;
        spec.lowDelay = true;
        spec.appendSequenceEnd = false;
        spec.fourQuadrants = true;

        const Bytes ts = buildMpeg2TsFixture(spec);
        const CaptureResult res = decodeTransportFrame(ts, futureDeadline(), cancelled);
        check(res.frame != nullptr, "2.21:1 MPEG-2 fixture must decode");
        check(res.frame->width == 71 && res.frame->height == 32,
              "2.21:1 display aspect corrects width to 71x32");
        verifyFourQuadrants(*res.frame);
    }
}

void testHighResolutionDetail() {
    const std::atomic<bool> cancelled{false};
    struct Case { int width, height; Mpeg2Aspect aspect; int outputWidth, outputHeight; };
    const Case cases[] = {
        {1920, 1088, Mpeg2Aspect::Dar16x9, 960, 540},
        {1280, 720, Mpeg2Aspect::Dar16x9, 960, 540},
        {720, 576, Mpeg2Aspect::Dar4x3, 720, 540},
        {720, 576, Mpeg2Aspect::Dar16x9, 960, 540},
        {1920, 1088, Mpeg2Aspect::Dar221x100, 960, 434},
        {640, 480, Mpeg2Aspect::Square1x1, 640, 480},
        {320, 240, Mpeg2Aspect::Square1x1, 320, 240},
        {240, 320, Mpeg2Aspect::Square1x1, 240, 320}
    };
    for (const auto& c : cases) {
        Mpeg2FrameSpec spec; spec.width = c.width; spec.height = c.height; spec.aspect = c.aspect;
        const auto result = decodeTransportFrame(buildMpeg2TsFixture(spec), Clock::now() + std::chrono::seconds(5), cancelled);
        check(result.frame != nullptr, "HD/SD/portrait fixture decodes a real frame");
        check(result.frame->width == c.outputWidth && result.frame->height == c.outputHeight,
            "capture retains source detail within 960x540 and applies SAR");
        check(result.frame->bgra.size() <= 960u * 540u * 4u, "each stored frame stays within the 2 MiB budget");
        verifyFourQuadrants(*result.frame);
    }
    Mpeg2FrameSpec stripes; stripes.width = 1920; stripes.height = 1088;
    stripes.aspect = Mpeg2Aspect::Dar16x9; stripes.verticalStripes = true;
    const auto result = decodeTransportFrame(buildMpeg2TsFixture(stripes), Clock::now() + std::chrono::seconds(5), cancelled);
    check(result.frame && result.frame->width == 960 && result.frame->height == 540,
        "HD stripe fixture reaches the real high-resolution output");
    verifyAlphaOpaque(*result.frame);
    // Each 16-pixel source stripe becomes 8 output pixels. Check the sharp transition
    // one pixel either side, not only flat centers that a blurred thumbnail could pass.
    for (int boundary = 16; boundary <= 224; boundary += 16) {
        const auto black = samplePixel(*result.frame, boundary - 1, 270);
        const auto white = samplePixel(*result.frame, boundary, 270);
        check(black.r < 60 && black.g < 60 && black.b < 60 && white.r > 195 && white.g > 195 && white.b > 195,
            "real downsample preserves adjacent dark/light stripe detail");
    }
}

void testEofDelayedFrameFlush() {
    const std::atomic<bool> cancelled{false};
    const auto futureDeadline = []() { return Clock::now() + std::chrono::seconds(5); };

    // Single I-frame with lowDelay = false and NO sequence_end_code (00 00 01 B7).
    // Both mpegvideo_parser and mpeg2video (1-frame reordering latency) hold the
    // picture until EOF flush (avcodec_send_packet(codec, nullptr)).
    Mpeg2FrameSpec spec;
    spec.width = 64;
    spec.height = 48;
    spec.aspect = Mpeg2Aspect::Dar16x9;
    spec.lowDelay = false;
    spec.appendSequenceEnd = false;
    spec.fourQuadrants = true;

    const Bytes ts = buildMpeg2TsFixture(spec);
    const CaptureResult res = decodeTransportFrame(ts, futureDeadline(), cancelled);
    check(res.frame != nullptr, "EOF flush must emit delayed single MPEG-2 I-frame");
    check(res.frame->width == 85 && res.frame->height == 48,
          "EOF-flushed frame must keep exact 16:9 scaled dimensions");
    verifyFourQuadrants(*res.frame);
}

void testNoVideoCorruptAndTruncated() {
    const std::atomic<bool> cancelled{false};
    const auto futureDeadline = []() { return Clock::now() + std::chrono::seconds(5); };

    // A strict decoder can finish pixels internally yet reject the packet.
    // Its delayed image must never be published by a subsequent EOF flush.
    {
        Mpeg2FrameSpec spec;
        spec.appendSequenceEnd = true;
        const auto result = decodeTransportFrame(buildMpeg2TsFixture(spec), futureDeadline(), cancelled);
        check(!result.frame, "rejected MPEG-2 tail cannot leak a delayed frame on flush");
    }
    {
        auto es = buildMpeg2IntraElementaryStream(Mpeg2FrameSpec{});
        es.insert(es.end(), 8u, 0x55u);
        const auto result = decodeTransportFrame(wrapMpeg2VideoInTs(es), futureDeadline(), cancelled);
        check(!result.frame, "damaged final slice cannot leak a delayed frame on flush");
    }
    {
        auto es = buildMpeg2IntraElementaryStream(Mpeg2FrameSpec{});
        es.insert(es.end(), 8u, 0x55u);
        Mpeg2FrameSpec fresh;
        fresh.lowDelay = true;
        fresh.fourQuadrants = false;
        fresh.solidColor = ColorWhite;
        const auto clean = buildMpeg2IntraElementaryStream(fresh);
        es.insert(es.end(), clean.begin(), clean.end());
        const auto result = decodeTransportFrame(wrapMpeg2VideoInTs(es), futureDeadline(), cancelled);
        check(result.frame != nullptr, "decoder recovers to later complete I-frame after rejected packet");
        verifyAlphaOpaque(*result.frame);
        for (const int y : {result.frame->height / 4, result.frame->height * 3 / 4}) {
            for (const int x : {result.frame->width / 4, result.frame->width * 3 / 4}) {
                const auto pixel = samplePixel(*result.frame, x, y);
                check(pixel.r > 220u && pixel.g > 220u && pixel.b > 220u,
                      "recovery uses new white frame, never damaged old quadrants");
            }
        }
    }

    // Empty sample
    {
        const Bytes empty;
        const CaptureResult res = decodeTransportFrame(empty, futureDeadline(), cancelled);
        check(res.frame == nullptr, "empty sample must fail cleanly");
    }

    // Audio-only MPEG-TS (no video stream)
    {
        const Bytes audioOnly = buildAudioOnlyTsFixture();
        const CaptureResult res = decodeTransportFrame(audioOnly, futureDeadline(), cancelled);
        check(res.frame == nullptr, "audio-only TS must produce no frame");
        check(res.note == L"样本中没有完整可解码画面；保留旧图，可重试。",
              "audio-only sample must honestly report no complete video frame");
    }

    // Null-packet-only valid 188-byte TS (no PAT/PMT/video)
    {
        Bytes nullOnly;
        for (int i = 0; i < 8; ++i) {
            detail::appendNullPacket(nullOnly);
        }
        const CaptureResult res = decodeTransportFrame(nullOnly, futureDeadline(), cancelled);
        check(res.frame == nullptr, "null-only TS must produce no frame");
    }

    // Non-188-byte aligned truncated TS
    {
        Bytes truncatedAlign = buildMpeg2TsFixture(Mpeg2FrameSpec{});
        truncatedAlign.pop_back();
        const CaptureResult res = decodeTransportFrame(truncatedAlign, futureDeadline(), cancelled);
        check(res.frame == nullptr, "non-188-aligned TS must be rejected early");
    }

    // Broken TS sync byte (0x46 != 0x47)
    {
        Bytes badSync = buildMpeg2TsFixture(Mpeg2FrameSpec{});
        badSync[188] = 0x46;
        const CaptureResult res = decodeTransportFrame(badSync, futureDeadline(), cancelled);
        check(res.frame == nullptr, "TS with invalid sync byte must be rejected early");
    }

    // Transport Error Indicator (TEI) bit set
    {
        Bytes tei = buildMpeg2TsFixture(Mpeg2FrameSpec{});
        tei[1] |= 0x80u;
        const CaptureResult res = decodeTransportFrame(tei, futureDeadline(), cancelled);
        check(res.frame == nullptr, "TS with TEI bit set must be rejected early");
    }

    // Corrupted MPEG-2 video slice bitstream inside valid TS packets
    {
        const Bytes corruptVideo = buildCorruptVideoMpeg2TsFixture();
        const CaptureResult res = decodeTransportFrame(corruptVideo, futureDeadline(), cancelled);
        check(res.frame == nullptr, "corrupted MPEG-2 slice data must be rejected");
    }

    // Truncated MPEG-2 video elementary stream (mid-frame EOF) inside valid 188-byte TS
    {
        const Bytes truncatedVideo = buildTruncatedMpeg2TsFixture();
        const CaptureResult res = decodeTransportFrame(truncatedVideo, futureDeadline(), cancelled);
        check(res.frame == nullptr, "truncated MPEG-2 picture must be rejected");
    }

    // Headers-only MPEG-2 stream (no slice data at all)
    {
        Bytes es = buildMpeg2IntraElementaryStream(Mpeg2FrameSpec{});
        // Cut right before the first slice start code 00 00 01 01.
        for (std::size_t i = 0; i + 4 <= es.size(); ++i) {
            if (es[i] == 0x00 && es[i + 1] == 0x00 && es[i + 2] == 0x01 && es[i + 3] == 0x01) {
                es.resize(i);
                break;
            }
        }
        const Bytes headerOnlyTs = wrapMpeg2VideoInTs(es, 0x0101u, 4u);
        const CaptureResult res = decodeTransportFrame(headerOnlyTs, futureDeadline(), cancelled);
        check(res.frame == nullptr, "header-only MPEG-2 stream without slices must produce no frame");
    }
}

void testLimitsExceeded() {
    const std::atomic<bool> cancelled{false};
    const auto futureDeadline = []() { return Clock::now() + std::chrono::seconds(5); };

    // 1. Sample size > 8 MiB (valid 188-byte aligned packets starting with a valid MPEG-2 TS)
    {
        constexpr std::size_t kSampleLimit = 8u * 1024u * 1024u;
        Bytes oversized = buildMpeg2TsFixture(Mpeg2FrameSpec{});
        const std::size_t targetPackets = (kSampleLimit / 188u) + 1u; // 44,621 * 188 = 8,388,748 > 8 MiB
        oversized.reserve(targetPackets * 188u);
        while (oversized.size() <= kSampleLimit) {
            detail::appendNullPacket(oversized);
        }
        check(oversized.size() > kSampleLimit && (oversized.size() % 188u) == 0u,
              "oversized TS fixture exceeds 8 MiB and remains 188-byte aligned");

        const CaptureResult res = decodeTransportFrame(oversized, futureDeadline(), cancelled);
        check(res.frame == nullptr, "sample exceeding 8 MiB limit must be rejected early");
    }

    // 2. Frame dimensions > 16,777,216 pixels (8208 x 2048 = 16,809,984 pixels)
    {
        const Bytes oversizedPixels = buildOversizedDimensionsMpeg2TsFixture();
        const CaptureResult res = decodeTransportFrame(oversizedPixels, futureDeadline(), cancelled);
        check(res.frame == nullptr, "frame exceeding 16,777,216 pixel limit must be rejected early");
    }
}

void testCancelAndTimeout() {
    const Bytes validTs = buildMpeg2TsFixture(Mpeg2FrameSpec{});

    // 1. Pre-cancelled with future deadline
    {
        const std::atomic<bool> cancelled{true};
        const CaptureResult res = decodeTransportFrame(validTs, Clock::now() + std::chrono::seconds(5), cancelled);
        check(res.frame == nullptr, "cancelled capture must return no frame");
        check(res.note == L"截图已取消。", "cancelled capture must report cancellation note");
    }

    // 2. Expired deadline with cancelled == false
    {
        const std::atomic<bool> cancelled{false};
        const CaptureResult res = decodeTransportFrame(validTs, Clock::now() - std::chrono::milliseconds(1), cancelled);
        check(res.frame == nullptr, "timed-out capture must return no frame");
        check(res.note == L"截图超时。", "timed-out capture must report timeout note");
    }

    // 3. Both cancelled and expired deadline => cancellation note wins
    {
        const std::atomic<bool> cancelled{true};
        const CaptureResult res = decodeTransportFrame(validTs, Clock::now() - std::chrono::milliseconds(1), cancelled);
        check(res.frame == nullptr, "cancelled+expired capture must return no frame");
        check(res.note == L"截图已取消。", "cancelled flag must take priority over timeout");
    }
}

void testRepeatedCallsAndStateIsolation() {
    const std::atomic<bool> notCancelled{false};
    const std::atomic<bool> isCancelled{true};
    const auto futureDeadline = []() { return Clock::now() + std::chrono::seconds(5); };

    Mpeg2FrameSpec redSpec;
    redSpec.width = 32;
    redSpec.height = 32;
    redSpec.aspect = Mpeg2Aspect::Square1x1;
    redSpec.lowDelay = false;
    redSpec.fourQuadrants = false;
    redSpec.solidColor = ColorRed;

    Mpeg2FrameSpec blueSpec = redSpec;
    blueSpec.aspect = Mpeg2Aspect::Dar16x9;
    blueSpec.solidColor = ColorBlue;

    const Bytes redTs = buildMpeg2TsFixture(redSpec);
    const Bytes blueTs = buildMpeg2TsFixture(blueSpec);
    const Bytes quadTs = buildMpeg2TsFixture(Mpeg2FrameSpec{});
    const Bytes corruptTs = buildCorruptVideoMpeg2TsFixture();
    const Bytes audioTs = buildAudioOnlyTsFixture();

    for (int iter = 0; iter < 12; ++iter) {
        const CaptureResult r1 = decodeTransportFrame(redTs, futureDeadline(), notCancelled);
        check(r1.frame != nullptr && r1.frame->width == 32 && r1.frame->height == 32,
              "repeated red decode retains 32x32 source dimensions");
        const BgraPixel pRed = samplePixel(*r1.frame, r1.frame->width / 2, r1.frame->height / 2);
        check(pRed.r > 200u && pRed.g < 50u && pRed.b < 50u && pRed.a == 255u,
              "repeated red frame center pixel must be red");

        const CaptureResult rBad = decodeTransportFrame(corruptTs, futureDeadline(), notCancelled);
        check(rBad.frame == nullptr, "repeated corrupt decode must fail cleanly");

        const CaptureResult rBlue = decodeTransportFrame(blueTs, futureDeadline(), notCancelled);
        check(rBlue.frame != nullptr && rBlue.frame->width == 57 && rBlue.frame->height == 32,
              "repeated blue decode after corrupt call corrects SAR to 57x32");
        const BgraPixel pBlue = samplePixel(*rBlue.frame, rBlue.frame->width / 2, rBlue.frame->height / 2);
        check(pBlue.r < 50u && pBlue.g < 50u && pBlue.b > 200u && pBlue.a == 255u,
              "repeated blue frame center pixel must be blue");

        const CaptureResult rAudio = decodeTransportFrame(audioTs, futureDeadline(), notCancelled);
        check(rAudio.frame == nullptr, "repeated audio-only decode must fail cleanly");

        const CaptureResult rCancel = decodeTransportFrame(quadTs, futureDeadline(), isCancelled);
        check(rCancel.frame == nullptr && rCancel.note == L"截图已取消。",
              "repeated cancelled call must report cancelled");

        const CaptureResult rQuad = decodeTransportFrame(quadTs, futureDeadline(), notCancelled);
        check(rQuad.frame != nullptr && rQuad.frame->width == 64 && rQuad.frame->height == 48,
              "repeated quadrant decode retains 64x48 source dimensions");
        verifyFourQuadrants(*rQuad.frame);
    }
}

} // namespace

int main() {
    av_log_set_level(AV_LOG_QUIET);
    try {
        testRealDecodeAndAspectRatios();
        testEofDelayedFrameFlush();
        testHighResolutionDetail();
        testNoVideoCorruptAndTruncated();
        testLimitsExceeded();
        testCancelAndTimeout();
        testRepeatedCallsAndStateIsolation();
    } catch (const std::exception& ex) {
        std::cerr << "native_capture_tests FAILED: " << ex.what() << "\n";
        return 1;
    }
    std::cout << "native_capture_tests passed (" << gChecks << " checks)\n";
    return 0;
}
