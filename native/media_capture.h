#pragma once
#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
namespace scanner {
// Twice the 480x270 logical preview: bounded memory and native detail through 200% DPI.
inline constexpr int CaptureMaxWidth = 960;
inline constexpr int CaptureMaxHeight = 540;
struct VideoFrame {
    int width = 0, height = 0;
    std::vector<unsigned char> bgra; // top-down, width * 4 bytes per row; display aspect applied
};
struct CaptureResult {
    std::uint64_t key = 0, job = 0;
    bool busy = false;
    std::shared_ptr<const VideoFrame> frame;
    std::wstring note;
};
CaptureResult decodeTransportFrame(const std::vector<unsigned char>& sample,
    std::chrono::steady_clock::time_point deadline, const std::atomic<bool>& cancelled);
} // namespace scanner
