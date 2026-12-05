#include "media_capture.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4244)
#endif
extern "C" {
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libavutil/error.h>
#include <libavutil/imgutils.h>
#include <libswscale/swscale.h>
}
#ifdef _MSC_VER
#pragma warning(pop)
#endif
namespace scanner {
namespace {
using Clock = std::chrono::steady_clock;
constexpr std::size_t SampleLimit = 8u * 1024u * 1024u;
constexpr std::int64_t PixelLimit = 16777216;
struct Input {
    const std::vector<unsigned char>& bytes;
    const std::atomic<bool>& cancelled;
    Clock::time_point deadline;
    std::size_t position = 0;
    bool interrupted() const { return cancelled.load() || Clock::now() >= deadline; }
};
int interrupt(void* opaque) { return static_cast<Input*>(opaque)->interrupted() ? 1 : 0; }
int readBytes(void* opaque, unsigned char* buffer, int size) {
    auto& in = *static_cast<Input*>(opaque);
    if (in.interrupted()) return AVERROR_EXIT;
    if (size <= 0) return AVERROR(EINVAL);
    if (in.position >= in.bytes.size()) return AVERROR_EOF;
    const auto count = std::min(in.bytes.size() - in.position, static_cast<std::size_t>(size));
    std::memcpy(buffer, in.bytes.data() + in.position, count); in.position += count;
    return static_cast<int>(count);
}
struct Owner {
    AVFormatContext* format = nullptr;
    AVIOContext* io = nullptr;
    AVCodecContext* codec = nullptr;
    AVPacket* packet = nullptr;
    AVFrame* frame = nullptr;
    SwsContext* scale = nullptr;
    ~Owner() {
        sws_freeContext(scale); av_frame_free(&frame); av_packet_free(&packet); avcodec_free_context(&codec);
        avformat_close_input(&format);
        if (io) { av_freep(&io->buffer); avio_context_free(&io); }
    }
};
std::shared_ptr<const VideoFrame> convert(Owner& owner, Input& input, const AVStream* stream) {
    auto* f = owner.frame;
    if (input.interrupted() || f->width <= 0 || f->height <= 0 ||
        static_cast<std::int64_t>(f->width) * f->height > PixelLimit ||
        f->decode_error_flags || (f->flags & AV_FRAME_FLAG_CORRUPT) || !f->data[0] ||
        !sws_isSupportedInput(static_cast<AVPixelFormat>(f->format))) return {};
    AVRational sar = f->sample_aspect_ratio;
    if (sar.num <= 0 || sar.den <= 0) sar = stream->sample_aspect_ratio;
    if (sar.num <= 0 || sar.den <= 0) sar = {1, 1};
    const double aspect = static_cast<double>(f->width) / f->height * sar.num / sar.den;
    if (!std::isfinite(aspect) || aspect < 0.05 || aspect > 20) return {};
    auto result = std::make_shared<VideoFrame>();
    // Retain source detail up to the 2x preview budget. Never inflate a small source
    // just to fill that budget; only correct its sample aspect ratio to square pixels.
    const double height = std::min({static_cast<double>(f->height), static_cast<double>(CaptureMaxHeight),
        CaptureMaxWidth / aspect});
    result->height = std::clamp(static_cast<int>(std::lround(height)), 1, CaptureMaxHeight);
    result->width = std::clamp(static_cast<int>(std::lround(height * aspect)), 1, CaptureMaxWidth);
    result->bgra.resize(static_cast<std::size_t>(result->width) * result->height * 4);
    owner.scale = sws_getContext(f->width, f->height, static_cast<AVPixelFormat>(f->format), result->width, result->height,
        AV_PIX_FMT_BGRA, SWS_LANCZOS | SWS_ACCURATE_RND, nullptr, nullptr, nullptr);
    if (!owner.scale || input.interrupted()) return {};
    const int* coefficients = sws_getCoefficients(f->colorspace == AVCOL_SPC_BT709 ? SWS_CS_ITU709 : SWS_CS_DEFAULT);
    sws_setColorspaceDetails(owner.scale, coefficients, f->color_range == AVCOL_RANGE_JPEG ? 1 : 0,
        coefficients, 1, 0, 1 << 16, 1 << 16);
    unsigned char* data[] = {result->bgra.data(), nullptr, nullptr, nullptr};
    int strides[] = {result->width * 4, 0, 0, 0};
    const int lines = sws_scale(owner.scale, f->data, f->linesize, 0, f->height, data, strides);
    if (lines != result->height || input.interrupted()) return {};
    return result;
}
} // namespace
CaptureResult decodeTransportFrame(const std::vector<unsigned char>& sample, Clock::time_point deadline,
    const std::atomic<bool>& cancelled) {
    CaptureResult result;
    result.note = L"样本中没有完整可解码画面；保留旧图，可重试。";
    Input input{sample, cancelled, deadline};
    if (input.interrupted()) { result.note = cancelled.load() ? L"截图已取消。" : L"截图超时。"; return result; }
    if (sample.empty() || sample.size() > SampleLimit || sample.size() % 188) return result;
    for (std::size_t offset = 0; offset < sample.size(); offset += 188)
        if (sample[offset] != 0x47 || (sample[offset + 1] & 0x80)) return result;
    Owner owner;
    owner.format = avformat_alloc_context();
    auto* buffer = static_cast<unsigned char*>(av_malloc(32768));
    if (!owner.format || !buffer) { av_free(buffer); return result; }
    owner.io = avio_alloc_context(buffer, 32768, 0, &input, readBytes, nullptr, nullptr);
    if (!owner.io) { av_free(buffer); return result; }
    owner.format->pb = owner.io; owner.format->flags |= AVFMT_FLAG_CUSTOM_IO;
    owner.format->interrupt_callback = {interrupt, &input};
    owner.format->probesize = static_cast<int64_t>(sample.size());
    owner.format->max_analyze_duration = 500000;
    owner.format->max_streams = 64;
    const auto* demuxer = av_find_input_format("mpegts");
    if (!demuxer || avformat_open_input(&owner.format, nullptr, demuxer, nullptr) < 0) {
        if (input.interrupted()) result.note = cancelled.load() ? L"截图已取消。" : L"截图超时。";
        return result;
    }
    // Explicitly decode only one video stream from the first program. No stream-info
    // call creates additional implicit decoders; packet/frame work is bounded below.
    int streamIndex = -1;
    unsigned packetCount = 0;
    owner.packet = av_packet_alloc(); owner.frame = av_frame_alloc();
    if (!owner.packet || !owner.frame) return result;
    bool acceptedPacket = false;
    auto discardDecoderState = [&]() {
        // A failed send may still leave an internally decoded/delayed picture.
        // Drop it and its references; only later clean packets may yield a frame.
        avcodec_flush_buffers(owner.codec);
        av_frame_unref(owner.frame);
        acceptedPacket = false;
    };
    auto receive = [&]() {
        for (unsigned count = 0; count < 64 && !input.interrupted(); ++count) {
            const int code = avcodec_receive_frame(owner.codec, owner.frame);
            if (code == AVERROR(EAGAIN) || code == AVERROR_EOF) return false;
            if (code < 0) { discardDecoderState(); return false; }
            result.frame = convert(owner, input, owner.format->streams[streamIndex]);
            av_frame_unref(owner.frame);
            if (result.frame) return true;
            sws_freeContext(owner.scale); owner.scale = nullptr;
            discardDecoderState();
            return false;
        }
        return false;
    };
    while (!input.interrupted() && packetCount++ < 65536 && av_read_frame(owner.format, owner.packet) >= 0) {
        const auto index = owner.packet->stream_index;
        if (!owner.codec && index >= 0 && static_cast<unsigned>(index) < owner.format->nb_streams) {
            const auto* stream = owner.format->streams[index];
            const auto* program = owner.format->nb_programs ? owner.format->programs[0] : nullptr;
            const bool firstProgram = !program || std::find(program->stream_index, program->stream_index + program->nb_stream_indexes,
                static_cast<unsigned>(index)) != program->stream_index + program->nb_stream_indexes;
            if (firstProgram && stream->codecpar->codec_type == AVMEDIA_TYPE_VIDEO) {
                const auto* decoder = avcodec_find_decoder(stream->codecpar->codec_id);
                if (!decoder) break;
                owner.codec = avcodec_alloc_context3(decoder);
                if (!owner.codec || avcodec_parameters_to_context(owner.codec, stream->codecpar) < 0) break;
                owner.codec->thread_count = 1; owner.codec->thread_type = 0; owner.codec->max_pixels = PixelLimit;
                owner.codec->err_recognition = AV_EF_CRCCHECK | AV_EF_BITSTREAM | AV_EF_BUFFER | AV_EF_EXPLODE;
                owner.codec->error_concealment = 0;
                if (avcodec_open2(owner.codec, decoder, nullptr) < 0) break;
                streamIndex = index;
            }
        }
        if (owner.codec && index == streamIndex) {
            if (owner.packet->flags & AV_PKT_FLAG_CORRUPT) {
                discardDecoderState();
            } else {
                int code = avcodec_send_packet(owner.codec, owner.packet);
                if (code == AVERROR(EAGAIN)) {
                    if (receive()) break;
                    code = avcodec_send_packet(owner.codec, owner.packet);
                }
                if (code < 0) discardDecoderState();
                else {
                    acceptedPacket = true;
                    if (receive()) break;
                }
            }
        }
        av_packet_unref(owner.packet);
    }
    if (!result.frame && owner.codec && streamIndex >= 0 && acceptedPacket && !input.interrupted()) {
        if (avcodec_send_packet(owner.codec, nullptr) >= 0) receive();
        else discardDecoderState();
    }
    if (input.interrupted()) {
        result.frame.reset(); result.note = cancelled.load() ? L"截图已取消。" : L"截图超时。";
    } else if (result.frame) result.note = L"已获取完整画面。";
    return result;
}
} // namespace scanner
