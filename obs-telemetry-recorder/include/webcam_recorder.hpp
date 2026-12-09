#pragma once

#include "telemetry_common.hpp"

#include <atomic>
#include <cstdint>
#include <string>
#include <thread>

namespace tracemotion {

struct WebcamCaptureConfig {
    bool enabled{false};
    uint32_t deviceIndex{0};
    uint32_t width{1280};
    uint32_t height{720};
    uint32_t fps{30};
    uint32_t bitrateKbps{8000};
};

/**
 * Opt-in Windows Media Foundation H.264 companion webcam recorder for Separate Mode.
 * Only activates when enabled in %APPDATA%\TraceMotion\webcam-config.json AND
 * no active OBS scene webcam source holds the device.
 * Syncs timestamps to OBS startPtsNs via os_gettime_ns() across Pause/Resume/Stop.
 */
class WebcamRecorder {
public:
    WebcamRecorder() = default;
    ~WebcamRecorder();

    WebcamRecorder(const WebcamRecorder&) = delete;
    WebcamRecorder& operator=(const WebcamRecorder&) = delete;

    static WebcamCaptureConfig LoadUserConfig();
    static std::string BuildCompanionWebcamPath(const std::string& screenVideoPath);

    bool Start(const std::string& screenOutputPath, uint64_t screenStartPtsNs, WebcamTelemetryMetadata& outMeta);
    void Pause(uint64_t pausePtsNs);
    void Resume(uint64_t resumePtsNs);
    bool Stop(const std::string& finalScreenPath, WebcamTelemetryMetadata& inOutMeta);

    bool IsRunning() const noexcept { return isRunning_.load(std::memory_order_acquire); }

private:
    void CaptureLoop();

    WebcamCaptureConfig cfg_{};
    std::string tempWebcamPath_;
    std::string deviceFriendlyName_;
    uint64_t screenStartPtsNs_{0};
    std::atomic<uint64_t> firstFramePtsNs_{0};
    std::atomic<uint64_t> lastPausePtsNs_{0};
    std::atomic<uint64_t> accumulatedPausedNs_{0};
    std::atomic<bool> isRunning_{false};
    std::atomic<bool> isPaused_{false};
    std::atomic<bool> wroteAnyFrame_{false};
    uint32_t actualWidth_{1280};
    uint32_t actualHeight_{720};
    uint32_t actualFps_{30};

    std::thread captureThread_;
};

WebcamRecorder& GetGlobalWebcamRecorder();

} // namespace tracemotion
