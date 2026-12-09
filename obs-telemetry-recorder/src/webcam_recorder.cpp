#include "webcam_recorder.hpp"

#include <obs-module.h>
#include <util/platform.h>

#ifdef _WIN32
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <objbase.h>
#endif

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <regex>
#include <sstream>

namespace tracemotion {

namespace {

#ifdef _WIN32
template <typename T>
void SafeRelease(T*& ptr) noexcept {
    if (ptr) {
        ptr->Release();
        ptr = nullptr;
    }
}

std::wstring Utf8ToWide(const std::string& str) {
    if (str.empty()) return L"";
    const int needed = MultiByteToWideChar(CP_UTF8, 0, str.c_str(), -1, nullptr, 0);
    if (needed <= 1) return L"";
    std::wstring out(static_cast<size_t>(needed - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, str.c_str(), -1, out.data(), needed);
    return out;
}

std::string WideToUtf8Local(const wchar_t* wstr) {
    if (!wstr || !*wstr) return "";
    const int needed = WideCharToMultiByte(CP_UTF8, 0, wstr, -1, nullptr, 0, nullptr, nullptr);
    if (needed <= 1) return "";
    std::string out(static_cast<size_t>(needed - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wstr, -1, out.data(), needed, nullptr, nullptr);
    return out;
}
#endif

bool ParseBoolField(const std::string& text, const std::string& key, bool defaultVal) {
    const std::regex re("\"" + key + "\"\\s*:\\s*(true|false)", std::regex_constants::icase);
    std::smatch m;
    if (std::regex_search(text, m, re) && m.size() >= 2) {
        std::string v = m[1].str();
        std::transform(v.begin(), v.end(), v.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return (v == "true");
    }
    return defaultVal;
}

uint32_t ParseUintField(const std::string& text, const std::string& key, uint32_t defaultVal) {
    const std::regex re("\"" + key + "\"\\s*:\\s*([0-9]+)");
    std::smatch m;
    if (std::regex_search(text, m, re) && m.size() >= 2) {
        try {
            return static_cast<uint32_t>(std::stoul(m[1].str()));
        } catch (...) {}
    }
    return defaultVal;
}

} // namespace

WebcamRecorder& GetGlobalWebcamRecorder() {
    static WebcamRecorder instance;
    return instance;
}

WebcamRecorder::~WebcamRecorder() {
    if (IsRunning()) {
        WebcamTelemetryMetadata dummy{};
        Stop("", dummy);
    }
}

WebcamCaptureConfig WebcamRecorder::LoadUserConfig() {
    WebcamCaptureConfig cfg{};
    const char* envVars[] = {"APPDATA", "LOCALAPPDATA"};
    for (const char* envKey : envVars) {
        const char* baseDir = std::getenv(envKey);
        if (!baseDir || !*baseDir) continue;
        const std::filesystem::path cfgPath = std::filesystem::path(baseDir) / "TraceMotion" / "webcam-config.json";
        if (!std::filesystem::exists(cfgPath)) continue;

        std::ifstream in(cfgPath, std::ios::in);
        if (!in.is_open()) continue;
        std::ostringstream ss;
        ss << in.rdbuf();
        const std::string content = ss.str();

        cfg.enabled = ParseBoolField(content, "enabled", false);
        cfg.deviceIndex = ParseUintField(content, "deviceIndex", 0);
        cfg.width = std::clamp(ParseUintField(content, "width", 1280), 320u, 3840u);
        cfg.height = std::clamp(ParseUintField(content, "height", 720), 240u, 2160u);
        cfg.fps = std::clamp(ParseUintField(content, "fps", 30), 15u, 60u);
        cfg.bitrateKbps = std::clamp(ParseUintField(content, "bitrateKbps", 8000), 1000u, 25000u);
        break;
    }
    return cfg;
}

std::string WebcamRecorder::BuildCompanionWebcamPath(const std::string& screenVideoPath) {
    if (screenVideoPath.empty()) return "";
    std::filesystem::path p(screenVideoPath);
    const std::string stem = p.stem().string();
    const std::filesystem::path parent = p.parent_path();
    return (parent / (stem + "-webcam.mp4")).string();
}

bool WebcamRecorder::Start(const std::string& screenOutputPath, uint64_t screenStartPtsNs, WebcamTelemetryMetadata& outMeta) {
    if (isRunning_.load(std::memory_order_acquire)) {
        return false;
    }

    cfg_ = LoadUserConfig();
    if (!cfg_.enabled) {
        return false;
    }

    screenStartPtsNs_ = screenStartPtsNs;
    firstFramePtsNs_.store(0, std::memory_order_release);
    lastPausePtsNs_.store(0, std::memory_order_release);
    accumulatedPausedNs_.store(0, std::memory_order_release);
    wroteAnyFrame_.store(false, std::memory_order_release);
    actualWidth_ = cfg_.width;
    actualHeight_ = cfg_.height;
    actualFps_ = cfg_.fps;
    deviceFriendlyName_.clear();

    if (!screenOutputPath.empty()) {
        tempWebcamPath_ = BuildCompanionWebcamPath(screenOutputPath);
    } else {
        const char* userProfile = std::getenv("USERPROFILE");
        std::filesystem::path baseDir = userProfile ? (std::filesystem::path(userProfile) / "Videos") : std::filesystem::temp_directory_path();
        tempWebcamPath_ = (baseDir / ("tracemotion_tmp_" + std::to_string(screenStartPtsNs) + "-webcam.mp4")).string();
    }

    isRunning_.store(true, std::memory_order_release);
    isPaused_.store(false, std::memory_order_release);

    captureThread_ = std::thread(&WebcamRecorder::CaptureLoop, this);

    outMeta.mode = WebcamMode::Separate;
    outMeta.fileName = std::filesystem::path(tempWebcamPath_).filename().string();
    outMeta.sourceName = deviceFriendlyName_.empty() ? "MediaFoundation Camera" : deviceFriendlyName_;
    outMeta.width = actualWidth_;
    outMeta.height = actualHeight_;
    outMeta.fps = actualFps_;
    outMeta.timeOffsetMs = 0;

    blog(LOG_INFO, "[TraceMotion] Started opt-in Separate Webcam recorder -> %s (%ux%u @ %ufps)",
         tempWebcamPath_.c_str(), cfg_.width, cfg_.height, cfg_.fps);
    return true;
}

void WebcamRecorder::Pause(uint64_t pausePtsNs) {
    if (!isRunning_.load(std::memory_order_acquire) || isPaused_.load(std::memory_order_acquire)) {
        return;
    }
    lastPausePtsNs_.store(pausePtsNs, std::memory_order_release);
    isPaused_.store(true, std::memory_order_release);
}

void WebcamRecorder::Resume(uint64_t resumePtsNs) {
    if (!isRunning_.load(std::memory_order_acquire) || !isPaused_.load(std::memory_order_acquire)) {
        return;
    }
    const uint64_t pauseStart = lastPausePtsNs_.exchange(0, std::memory_order_acq_rel);
    if (pauseStart > 0 && resumePtsNs >= pauseStart) {
        accumulatedPausedNs_.fetch_add(resumePtsNs - pauseStart, std::memory_order_acq_rel);
    }
    isPaused_.store(false, std::memory_order_release);
}

bool WebcamRecorder::Stop(const std::string& finalScreenPath, WebcamTelemetryMetadata& inOutMeta) {
    if (!isRunning_.load(std::memory_order_acquire) && !captureThread_.joinable()) {
        return false;
    }

    isRunning_.store(false, std::memory_order_release);
    if (captureThread_.joinable()) {
        captureThread_.join();
    }

    if (!wroteAnyFrame_.load(std::memory_order_acquire) || !std::filesystem::exists(tempWebcamPath_)) {
        if (!tempWebcamPath_.empty() && std::filesystem::exists(tempWebcamPath_)) {
            std::error_code ec;
            std::filesystem::remove(tempWebcamPath_, ec);
        }
        inOutMeta.mode = WebcamMode::None;
        return false;
    }

    std::string finalWebcamPath = tempWebcamPath_;
    if (!finalScreenPath.empty()) {
        const std::string targetPath = BuildCompanionWebcamPath(finalScreenPath);
        if (!targetPath.empty() && targetPath != tempWebcamPath_) {
            std::error_code ec;
            std::filesystem::rename(tempWebcamPath_, targetPath, ec);
            if (!ec) {
                finalWebcamPath = targetPath;
            }
        }
    }

    const uint64_t firstNs = firstFramePtsNs_.load(std::memory_order_acquire);
    int64_t offsetMs = 0;
    if (firstNs > 0 && screenStartPtsNs_ > 0) {
        offsetMs = static_cast<int64_t>(firstNs - screenStartPtsNs_) / 1'000'000LL;
    }

    inOutMeta.mode = WebcamMode::Separate;
    inOutMeta.fileName = std::filesystem::path(finalWebcamPath).filename().string();
    if (!deviceFriendlyName_.empty()) {
        inOutMeta.sourceName = deviceFriendlyName_;
    }
    inOutMeta.timeOffsetMs = offsetMs;
    inOutMeta.width = actualWidth_;
    inOutMeta.height = actualHeight_;
    inOutMeta.fps = actualFps_;

    blog(LOG_INFO, "[TraceMotion] Finalized Separate Webcam file: %s (syncOffset=%lldms)",
         finalWebcamPath.c_str(), static_cast<long long>(offsetMs));
    return true;
}

void WebcamRecorder::CaptureLoop() {
#ifdef _WIN32
    const HRESULT coHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool comInit = (coHr == S_OK || coHr == S_FALSE);
    const HRESULT mfHr = MFStartup(MF_VERSION);
    if (FAILED(mfHr)) {
        blog(LOG_WARNING, "[TraceMotion] Media Foundation MFStartup failed (0x%08lX); skipping separate webcam capture.", mfHr);
        if (comInit) CoUninitialize();
        return;
    }

    IMFAttributes* enumAttr = nullptr;
    IMFActivate** devices = nullptr;
    UINT32 deviceCount = 0;
    IMFMediaSource* mediaSource = nullptr;
    IMFAttributes* readerAttr = nullptr;
    IMFSourceReader* reader = nullptr;
    IMFAttributes* writerAttr = nullptr;
    IMFSinkWriter* writer = nullptr;
    IMFMediaType* nativeType = nullptr;
    IMFMediaType* outType = nullptr;
    IMFMediaType* inType = nullptr;

    auto cleanup = [&]() {
        SafeRelease(inType);
        SafeRelease(outType);
        SafeRelease(nativeType);
        SafeRelease(writer);
        SafeRelease(writerAttr);
        SafeRelease(reader);
        SafeRelease(readerAttr);
        if (mediaSource) {
            mediaSource->Shutdown();
            SafeRelease(mediaSource);
        }
        if (devices) {
            for (UINT32 i = 0; i < deviceCount; ++i) {
                SafeRelease(devices[i]);
            }
            CoTaskMemFree(devices);
            devices = nullptr;
        }
        SafeRelease(enumAttr);
        MFShutdown();
        if (comInit) CoUninitialize();
    };

    if (FAILED(MFCreateAttributes(&enumAttr, 1)) ||
        FAILED(enumAttr->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID)) ||
        FAILED(MFEnumDeviceSources(enumAttr, &devices, &deviceCount)) ||
        deviceCount == 0) {
        blog(LOG_WARNING, "[TraceMotion] No Windows Media Foundation video capture device found for Separate Webcam mode.");
        cleanup();
        return;
    }

    const UINT32 chosenIdx = (cfg_.deviceIndex < deviceCount) ? cfg_.deviceIndex : 0;
    WCHAR* friendlyNameW = nullptr;
    UINT32 friendlyLen = 0;
    if (SUCCEEDED(devices[chosenIdx]->GetAllocatedString(MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME, &friendlyNameW, &friendlyLen)) && friendlyNameW) {
        deviceFriendlyName_ = WideToUtf8Local(friendlyNameW);
        CoTaskMemFree(friendlyNameW);
    }

    if (FAILED(devices[chosenIdx]->ActivateObject(IID_PPV_ARGS(&mediaSource)))) {
        blog(LOG_WARNING, "[TraceMotion] Could not activate webcam '%s' (may already be in use by OBS or another app).", deviceFriendlyName_.c_str());
        cleanup();
        return;
    }

    MFCreateAttributes(&readerAttr, 1);
    if (readerAttr) {
        readerAttr->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
    }
    if (FAILED(MFCreateSourceReaderFromMediaSource(mediaSource, readerAttr, &reader))) {
        blog(LOG_WARNING, "[TraceMotion] MFCreateSourceReaderFromMediaSource failed for webcam.");
        cleanup();
        return;
    }

    // Request NV12 video processing format at desired resolution & frame rate (fallback to native type)
    IMFMediaType* reqType = nullptr;
    if (SUCCEEDED(MFCreateMediaType(&reqType))) {
        reqType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        reqType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
        MFSetAttributeSize(reqType, MF_MT_FRAME_SIZE, cfg_.width, cfg_.height);
        MFSetAttributeRatio(reqType, MF_MT_FRAME_RATE, cfg_.fps, 1);
        reader->SetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), nullptr, reqType);
        SafeRelease(reqType);
    }

    if (FAILED(reader->GetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), &nativeType))) {
        blog(LOG_WARNING, "[TraceMotion] Could not query webcam media type.");
        cleanup();
        return;
    }

    UINT32 curW = cfg_.width, curH = cfg_.height, fpsNum = cfg_.fps, fpsDen = 1;
    MFGetAttributeSize(nativeType, MF_MT_FRAME_SIZE, &curW, &curH);
    MFGetAttributeRatio(nativeType, MF_MT_FRAME_RATE, &fpsNum, &fpsDen);
    actualWidth_ = (curW > 0) ? curW : cfg_.width;
    actualHeight_ = (curH > 0) ? curH : cfg_.height;
    actualFps_ = (fpsDen > 0 && fpsNum > 0) ? std::max(15u, fpsNum / fpsDen) : cfg_.fps;

    MFCreateAttributes(&writerAttr, 1);
    if (writerAttr) {
        writerAttr->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
    }

    const std::wstring outPathW = Utf8ToWide(tempWebcamPath_);
    if (FAILED(MFCreateSinkWriterFromURL(outPathW.c_str(), nullptr, writerAttr, &writer))) {
        blog(LOG_WARNING, "[TraceMotion] Failed to open Media Foundation MP4 SinkWriter at %s", tempWebcamPath_.c_str());
        cleanup();
        return;
    }

    if (FAILED(MFCreateMediaType(&outType))) {
        cleanup();
        return;
    }
    outType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    outType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
    outType->SetUINT32(MF_MT_AVG_BITRATE, cfg_.bitrateKbps * 1000u);
    outType->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    MFSetAttributeSize(outType, MF_MT_FRAME_SIZE, actualWidth_, actualHeight_);
    MFSetAttributeRatio(outType, MF_MT_FRAME_RATE, actualFps_, 1);
    MFSetAttributeRatio(outType, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);

    DWORD streamIndex = 0;
    if (FAILED(writer->AddStream(outType, &streamIndex))) {
        blog(LOG_WARNING, "[TraceMotion] H.264 stream AddStream failed for Separate Webcam.");
        cleanup();
        return;
    }

    if (FAILED(writer->SetInputMediaType(streamIndex, nativeType, nullptr))) {
        // Retry with explicit NV12 input type
        if (SUCCEEDED(MFCreateMediaType(&inType))) {
            inType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
            inType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
            inType->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
            MFSetAttributeSize(inType, MF_MT_FRAME_SIZE, actualWidth_, actualHeight_);
            MFSetAttributeRatio(inType, MF_MT_FRAME_RATE, actualFps_, 1);
            MFSetAttributeRatio(inType, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
            reader->SetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), nullptr, inType);
            if (FAILED(writer->SetInputMediaType(streamIndex, inType, nullptr))) {
                blog(LOG_WARNING, "[TraceMotion] SinkWriter SetInputMediaType failed.");
                cleanup();
                return;
            }
        }
    }

    if (FAILED(writer->BeginWriting())) {
        blog(LOG_WARNING, "[TraceMotion] SinkWriter BeginWriting failed.");
        cleanup();
        return;
    }

    const LONGLONG frameDur100Ns = 10'000'000LL / static_cast<LONGLONG>(std::max(1u, actualFps_));
    uint64_t baseFrameNs = 0;

    while (isRunning_.load(std::memory_order_acquire)) {
        DWORD streamIdx = 0;
        DWORD flags = 0;
        LONGLONG llTimeStamp = 0;
        IMFSample* sample = nullptr;

        const HRESULT hr = reader->ReadSample(
            static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM),
            0,
            &streamIdx,
            &flags,
            &llTimeStamp,
            &sample);

        if (FAILED(hr) || (flags & MF_SOURCE_READERF_ENDOFSTREAM)) {
            SafeRelease(sample);
            break;
        }
        if (!sample) {
            continue;
        }

        if (isPaused_.load(std::memory_order_acquire)) {
            SafeRelease(sample);
            continue;
        }

        const uint64_t nowNs = os_gettime_ns();
        if (baseFrameNs == 0) {
            baseFrameNs = nowNs;
            firstFramePtsNs_.store(nowNs, std::memory_order_release);
        }

        const uint64_t pausedNs = accumulatedPausedNs_.load(std::memory_order_acquire);
        const uint64_t activeNs = (nowNs > (baseFrameNs + pausedNs)) ? (nowNs - baseFrameNs - pausedNs) : 0;
        const LONGLONG pts100Ns = static_cast<LONGLONG>(activeNs / 100ULL);

        sample->SetSampleTime(pts100Ns);
        sample->SetSampleDuration(frameDur100Ns);
        if (SUCCEEDED(writer->WriteSample(streamIndex, sample))) {
            wroteAnyFrame_.store(true, std::memory_order_release);
        }
        SafeRelease(sample);
    }

    if (wroteAnyFrame_.load(std::memory_order_acquire)) {
        writer->Finalize();
    }
    cleanup();
#endif
}

} // namespace tracemotion
