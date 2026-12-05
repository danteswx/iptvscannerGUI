#include "media_probe.h"
#include "service_text.h"
#include <algorithm>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstring>
#include <iomanip>
#include <sstream>
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4244)
#endif
extern "C" {
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libavutil/channel_layout.h>
#include <libavutil/dict.h>
#include <libavutil/error.h>
#include <libavutil/log.h>
}
#ifdef _MSC_VER
#pragma warning(pop)
#endif
namespace scanner {
namespace {
using Clock = std::chrono::steady_clock;
struct Input {
    const std::vector<unsigned char>& bytes;
    const std::atomic<bool>& cancelled;
    Clock::time_point deadline;
    std::size_t position = 0;
    bool timedOut = false;
    bool interrupted() {
        timedOut = Clock::now() >= deadline;
        return cancelled.load() || timedOut;
    }
};
int interrupt(void* opaque) { return static_cast<Input*>(opaque)->interrupted() ? 1 : 0; }
int readBytes(void* opaque, unsigned char* buffer, int size) {
    auto& input = *static_cast<Input*>(opaque);
    if (input.interrupted()) return AVERROR_EXIT;
    if (input.position >= input.bytes.size()) return AVERROR_EOF;
    const auto count = std::min(input.bytes.size() - input.position, static_cast<std::size_t>(size));
    std::memcpy(buffer, input.bytes.data() + input.position, count);
    input.position += count;
    return static_cast<int>(count);
}
int64_t seekBytes(void* opaque, int64_t offset, int whence) {
    auto& input = *static_cast<Input*>(opaque);
    if (input.interrupted()) return AVERROR_EXIT;
    if (whence == AVSEEK_SIZE) return static_cast<int64_t>(input.bytes.size());
    whence &= ~AVSEEK_FORCE;
    int64_t base = 0;
    if (whence == SEEK_CUR) base = static_cast<int64_t>(input.position);
    else if (whence == SEEK_END) base = static_cast<int64_t>(input.bytes.size());
    else if (whence != SEEK_SET) return AVERROR(EINVAL);
    if ((offset > 0 && base > INT64_MAX - offset) || (offset < 0 && offset < -base)) return AVERROR(EINVAL);
    const int64_t next = base + offset;
    if (next < 0 || static_cast<std::uint64_t>(next) > input.bytes.size()) return AVERROR(EINVAL);
    input.position = static_cast<std::size_t>(next);
    return next;
}
struct FormatOwner {
    AVFormatContext* format = nullptr;
    AVIOContext* io = nullptr;
    ~FormatOwner() {
        if (format) avformat_close_input(&format);
        if (io) { av_freep(&io->buffer); avio_context_free(&io); }
    }
};
std::wstring decimal(double value, unsigned digits) {
    std::wostringstream output;
    output.imbue(std::locale::classic());
    output << std::fixed << std::setprecision(digits) << value;
    return output.str();
}
std::wstring dictionary(AVDictionary* dict, const char* key) {
    const AVDictionaryEntry* entry = av_dict_get(dict, key, nullptr, 0);
    if (!entry || !entry->value) return L"";
    // Preserve raw descriptor bytes until their character set has been chosen.
    // The linked no-iconv FFmpeg does not normalize these fields to UTF-8.
    const auto length = strnlen_s(entry->value, 1025);
    return decodeServiceText(std::string_view(entry->value, length));
}
std::wstring codecName(AVCodecID id) {
    switch (id) {
    case AV_CODEC_ID_H264: return L"H.264 / AVC";
    case AV_CODEC_ID_HEVC: return L"H.265 / HEVC";
    case AV_CODEC_ID_MPEG2VIDEO: return L"MPEG-2 Video";
    case AV_CODEC_ID_MPEG4: return L"MPEG-4 Video";
    case AV_CODEC_ID_AAC: case AV_CODEC_ID_AAC_LATM: return L"AAC";
    case AV_CODEC_ID_MP2: return L"MP2";
    case AV_CODEC_ID_MP3: return L"MP3";
    case AV_CODEC_ID_AC3: return L"AC-3";
    case AV_CODEC_ID_EAC3: return L"E-AC-3";
    case AV_CODEC_ID_NONE: return L"";
    default: return fromUtf8(avcodec_get_name(id));
    }
}
}
ProbeResult inspectTransportStream(const std::vector<unsigned char>& sample,
    double bitsPerSecond, std::chrono::steady_clock::time_point deadline, const std::atomic<bool>& cancelled) {
    ProbeResult result;
    if (cancelled.load()) { result.state = ProbeState::Cancelled; result.note = L"详情已取消，频道保留。"; return result; }
    if (Clock::now() >= deadline) { result.state = ProbeState::TimedOut; result.note = L"详情达到超时限制，频道保留。"; return result; }
    if (std::isfinite(bitsPerSecond) && bitsPerSecond > 0) result.media.bitrate = decimal(bitsPerSecond / 1000000.0, 2) + L" Mb/s（TS接收）";
    if (sample.empty()) { result.state = ProbeState::TimedOut; result.note = L"未取得 TS 样本，频道仍可导出。"; return result; }
    if (sample.size() > 8u * 1024u * 1024u) { result.note = L"样本超过安全上限。"; return result; }
    Input input{ sample, cancelled, deadline };
    FormatOwner owner;
    owner.format = avformat_alloc_context();
    auto* buffer = static_cast<unsigned char*>(av_malloc(32768));
    if (!owner.format || !buffer) { av_free(buffer); result.note = L"媒体解析内存分配失败。"; return result; }
    owner.io = avio_alloc_context(buffer, 32768, 0, &input, readBytes, nullptr, seekBytes);
    if (!owner.io) { av_free(buffer); result.note = L"媒体输入初始化失败。"; return result; }
    owner.format->pb = owner.io;
    owner.format->flags |= AVFMT_FLAG_CUSTOM_IO;
    owner.format->interrupt_callback = { interrupt, &input };
    owner.format->probesize = static_cast<int64_t>(std::min<std::size_t>(sample.size(), 4u * 1024u * 1024u));
    owner.format->max_analyze_duration = 1500000;
    owner.format->max_streams = 64;
    const AVInputFormat* mpegts = av_find_input_format("mpegts");
    if (!mpegts) { result.note = L"内置 MPEG-TS 解复用器不可用。"; return result; }
    AVDictionary* options = nullptr;
    av_dict_set(&options, "scan_all_pmts", "1", 0);
    av_dict_set(&options, "skip_unknown_pmt", "1", 0);
    const int opened = avformat_open_input(&owner.format, nullptr, mpegts, &options);
    av_dict_free(&options);
    if (opened < 0) {
        result.state = cancelled.load() ? ProbeState::Cancelled : input.timedOut ? ProbeState::TimedOut : ProbeState::Failed;
        result.note = L"未能识别样本的节目结构；频道保留，可重新补全。";
        return result;
    }
    // Stream options are bounded; no network/protocol support is built into this library.
    const unsigned count = owner.format->nb_streams;
    std::vector<AVDictionary*> streamOptions(count, nullptr);
    for (auto& option : streamOptions) {
        av_dict_set(&option, "threads", "1", 0);
        av_dict_set(&option, "max_pixels", "16777216", 0);
    }
    avformat_find_stream_info(owner.format, streamOptions.empty() ? nullptr : streamOptions.data());
    for (auto& option : streamOptions) av_dict_free(&option);
    AVProgram* program = owner.format->nb_programs ? owner.format->programs[0] : nullptr;
    if (program) {
        result.media.name = dictionary(program->metadata, "service_name");
        result.media.provider = dictionary(program->metadata, "service_provider");
        result.media.serviceId = std::to_wstring(program->program_num);
    }
    for (unsigned i = 0; i < owner.format->nb_streams; ++i) {
        if (program && std::find(program->stream_index, program->stream_index + program->nb_stream_indexes, i) == program->stream_index + program->nb_stream_indexes) continue;
        AVStream* stream = owner.format->streams[i];
        const auto* codec = stream->codecpar;
        if (codec->codec_type == AVMEDIA_TYPE_VIDEO && result.media.video.empty()) {
            result.media.video = codecName(codec->codec_id);
            if (codec->width > 0 && codec->height > 0) result.media.resolution = std::to_wstring(codec->width) + L" × " + std::to_wstring(codec->height);
            AVRational rate = av_guess_frame_rate(owner.format, stream, nullptr);
            if (rate.num > 0 && rate.den > 0) {
                const double fps = av_q2d(rate);
                if (std::isfinite(fps) && fps > 0 && fps <= 1000) result.media.fps = decimal(fps, fps == std::floor(fps) ? 0 : 3) + L" fps";
            }
        } else if (codec->codec_type == AVMEDIA_TYPE_AUDIO && result.media.audio.empty()) {
            result.media.audio = codecName(codec->codec_id);
            if (codec->sample_rate > 0) result.media.audio += L" · " + std::to_wstring(codec->sample_rate) + L" Hz";
            if (codec->ch_layout.nb_channels > 0) result.media.audio += L" · " + std::to_wstring(codec->ch_layout.nb_channels) + L" 声道";
        }
    }
    if (cancelled.load()) result.state = ProbeState::Cancelled;
    else if (input.timedOut || Clock::now() >= deadline) result.state = ProbeState::TimedOut;
    else if (!result.media.video.empty() && !result.media.resolution.empty() && !result.media.fps.empty() && !result.media.audio.empty() && !result.media.name.empty()) result.state = ProbeState::Complete;
    else if (!result.media.video.empty() || !result.media.audio.empty() || !result.media.name.empty()) result.state = ProbeState::Partial;
    else result.state = ProbeState::Failed;
    result.note = result.state == ProbeState::Complete ? L"已读取样本媒体信息；不等同于完整解码或流畅播放验证。" :
        result.state == ProbeState::Cancelled ? L"详情已取消，保留已读取字段。" :
        result.state == ProbeState::TimedOut ? L"详情达到超时限制，已知信息与频道保留。" :
        L"部分字段未获得或编码不在精简组件范围内；未知字段不影响频道导出。";
    if (owner.format->nb_programs > 1) result.note += L" 检出多节目 TS：展示第一个节目，导出仍为整个组播地址。";
    return result;
}
} // namespace scanner
