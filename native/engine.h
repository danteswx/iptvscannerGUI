#pragma once
#include "core.h"
#include "media_capture.h"
#include <memory>
namespace scanner {
class Engine {
public:
    Engine();
    ~Engine();
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;
    bool initialize(std::wstring& error); // WSA/Npcap; GUI stays usable if missing.
    std::vector<Adapter> adapters(std::wstring& error);
    bool start(const ScanOptions& options, std::wstring& error);
    // Reuses retained channels; only requested incomplete keys, no rescan.
    bool probeSelected(const ScanOptions& options, const std::vector<std::uint64_t>& keys, std::wstring& error);
    void stop(); // Non-blocking cancellation. snapshot.busy stays true until workers exit.
    void snapshot(Statistics& statistics, std::vector<Channel>& channels) const;
    bool captureFrame(const ScanOptions& options, std::uint64_t key, std::uint64_t job, std::wstring& error);
    void captureSnapshot(CaptureResult& result) const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace scanner
