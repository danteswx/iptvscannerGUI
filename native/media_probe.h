#pragma once
#include "core.h"
#include <atomic>
#include <chrono>
#include <vector>
namespace scanner {
struct ProbeResult {
    Metadata media;
    ProbeState state = ProbeState::Failed;
    std::wstring note;
};
// Analyze validated, RTP-stripped 188-byte transport stream samples using linked FFmpeg.
// Capture stage supplies measured payload bitrate; never claim playback verification.
ProbeResult inspectTransportStream(const std::vector<unsigned char>& sample,
    double bitsPerSecond, std::chrono::steady_clock::time_point deadline, const std::atomic<bool>& cancelled);
} // namespace scanner
