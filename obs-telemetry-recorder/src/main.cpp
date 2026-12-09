#include "telemetry_worker.hpp"
#include "telemetry_geometry.hpp"
#include "webcam_recorder.hpp"

#include <obs-module.h>
#include <obs-frontend-api.h>
#include <util/platform.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <string>
#include <vector>
#include <iostream>

OBS_DECLARE_MODULE()
OBS_MODULE_USE_DEFAULT_LOCALE("tracemotion-obs", "en-US")

extern "C" {

MODULE_EXPORT const char* obs_module_name(void) {
    return "TraceMotion OBS Telemetry Recorder";
}

MODULE_EXPORT const char* obs_module_description(void) {
    return "Synchronized high-frequency mouse telemetry capture for Recordly and After Effects post-production.";
}

} // extern "C"

namespace {

std::string WideToUtf8(const wchar_t* wstr) {
    if (!wstr || !*wstr) return "";
    const int needed = WideCharToMultiByte(CP_UTF8, 0, wstr, -1, nullptr, 0, nullptr, nullptr);
    if (needed <= 1) return "";
    std::string out(static_cast<size_t>(needed - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wstr, -1, out.data(), needed, nullptr, nullptr);
    return out;
}

class ScopedPerMonitorDpiAwareness {
public:
    ScopedPerMonitorDpiAwareness() {
        typedef DPI_AWARENESS_CONTEXT (WINAPI *PFN_SetThreadDpiAwarenessContext)(DPI_AWARENESS_CONTEXT);
        auto pfn = reinterpret_cast<PFN_SetThreadDpiAwarenessContext>(
            GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetThreadDpiAwarenessContext"));
        if (pfn) {
            pfnSet_ = pfn;
            prevCtx_ = pfn(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        }
    }
    ~ScopedPerMonitorDpiAwareness() {
        if (pfnSet_ && prevCtx_) {
            reinterpret_cast<DPI_AWARENESS_CONTEXT (WINAPI *)(DPI_AWARENESS_CONTEXT)>(pfnSet_)(prevCtx_);
        }
    }
private:
    void* pfnSet_{nullptr};
    DPI_AWARENESS_CONTEXT prevCtx_{nullptr};
};

struct MonitorEntry {
    tracemotion::CaptureRect rect{};
    std::string deviceName;
    std::string interfaceId;
    bool isPrimary{false};
};

BOOL CALLBACK CollectMonitorProc(HMONITOR hMon, HDC /*hdc*/, LPRECT /*lprc*/, LPARAM lParam) {
    auto* list = reinterpret_cast<std::vector<MonitorEntry>*>(lParam);
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(hMon, &mi)) {
        MonitorEntry entry{};
        entry.rect.x = static_cast<int32_t>(mi.rcMonitor.left);
        entry.rect.y = static_cast<int32_t>(mi.rcMonitor.top);
        entry.rect.width = static_cast<uint32_t>(std::max<LONG>(0, mi.rcMonitor.right - mi.rcMonitor.left));
        entry.rect.height = static_cast<uint32_t>(std::max<LONG>(0, mi.rcMonitor.bottom - mi.rcMonitor.top));
        entry.deviceName = WideToUtf8(mi.szDevice);
        entry.isPrimary = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;

        DISPLAY_DEVICEW dd{};
        dd.cb = sizeof(dd);
        if (EnumDisplayDevicesW(mi.szDevice, 0, &dd, EDD_GET_DEVICE_INTERFACE_NAME) && dd.DeviceID[0] != L'\0') {
            entry.interfaceId = WideToUtf8(dd.DeviceID);
        } else {
            DISPLAY_DEVICEW ddAlt{};
            ddAlt.cb = sizeof(ddAlt);
            if (EnumDisplayDevicesW(mi.szDevice, 0, &ddAlt, 0)) {
                entry.interfaceId = WideToUtf8(ddAlt.DeviceID);
            }
        }
        list->push_back(std::move(entry));
    }
    return TRUE;
}

std::string BasenameOfPath(const std::string& path) {
    const size_t pos = path.find_last_of("\\/");
    return (pos == std::string::npos) ? path : path.substr(pos + 1);
}

struct WindowSearchState {
    tracemotion::ObsWindowTargetParts target;
    uint32_t hintW{0};
    uint32_t hintH{0};
    bool clientArea{false};
    int bestScore{0};
    HWND bestHwnd{nullptr};
    tracemotion::CaptureRect bestRect{};
};

BOOL CALLBACK FindObsTargetWindowProc(HWND hwnd, LPARAM lParam) {
    auto* st = reinterpret_cast<WindowSearchState*>(lParam);
    if (!IsWindowVisible(hwnd) || IsIconic(hwnd)) {
        return TRUE;
    }

    wchar_t classBuf[256] = {};
    wchar_t titleBuf[512] = {};
    GetClassNameW(hwnd, classBuf, 256);
    GetWindowTextW(hwnd, titleBuf, 512);
    const std::string winClass = WideToUtf8(classBuf);
    const std::string winTitle = WideToUtf8(titleBuf);

    std::string exeName;
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != 0) {
        HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (hProc) {
            wchar_t pathBuf[MAX_PATH] = {};
            DWORD pathLen = MAX_PATH;
            if (QueryFullProcessImageNameW(hProc, 0, pathBuf, &pathLen) && pathLen > 0) {
                exeName = BasenameOfPath(WideToUtf8(pathBuf));
            }
            CloseHandle(hProc);
        }
    }

    int score = 0;
    const bool classExact = !st->target.windowClass.empty() && winClass == st->target.windowClass;
    const bool exeExact = !st->target.exeName.empty() &&
        exeName.size() == st->target.exeName.size() &&
        tracemotion::CaseInsensitiveContains(exeName, st->target.exeName);
    const bool titleExact = !st->target.title.empty() && winTitle == st->target.title;
    const bool titleSub = !st->target.title.empty() && tracemotion::CaseInsensitiveContains(winTitle, st->target.title);

    if (classExact) score += 100;
    else if (!st->target.windowClass.empty()) return TRUE;

    if (exeExact) score += 80;
    else if (!st->target.exeName.empty() && !classExact) return TRUE;

    if (titleExact) score += 60;
    else if (titleSub) score += 25;

    if (score == 0) {
        return TRUE;
    }

    tracemotion::CaptureRect capRect{};
    if (!tracemotion::TryQueryWindowCaptureRect(hwnd, st->clientArea, st->hintW, st->hintH, capRect)) {
        return TRUE;
    }

    if (st->hintW > 0 && st->hintH > 0) {
        const int dw = std::abs(static_cast<int>(capRect.width) - static_cast<int>(st->hintW));
        const int dh = std::abs(static_cast<int>(capRect.height) - static_cast<int>(st->hintH));
        if (dw <= 4 && dh <= 4) {
            score += 40;
        }
    }

    if (score > st->bestScore) {
        st->bestScore = score;
        st->bestHwnd = hwnd;
        st->bestRect = capRect;
    }
    return TRUE;
}

bool IsCaptureSourceId(const std::string& id) {
    return id == "monitor_capture" ||
           id == "screen_capture" ||
           id == "window_capture" ||
           id == "game_capture";
}

bool IsWebcamSourceId(const std::string& id) {
    return id == "dshow_input" ||
           id == "av_capture_input" ||
           id == "v4l2_input" ||
           id == "video_capture_device";
}

struct CaptureCandidateSearch {
    uint32_t baseWidth{1920};
    uint32_t baseHeight{1080};
    uint32_t outputWidth{1920};
    uint32_t outputHeight{1080};
    std::vector<MonitorEntry> monitors;
    bool found{false};
    float bestArea{-1.0f};
    std::string bestSourceId;
    tracemotion::CaptureRect bestDesktopRect{};
    tracemotion::DisplayCanvasGeometry bestCanvas{};
    tracemotion::TrackedWindowConfig bestTrackedWindow{};
    bool hasScreenCanvasRect{false};
    tracemotion::CanvasRectPx bestScreenCanvasRect{};
    bool foundWebcam{false};
    float bestWebcamArea{-1.0f};
    tracemotion::WebcamTelemetryMetadata bestWebcam{};
};

void EvaluateSceneItem(obs_sceneitem_t* item, CaptureCandidateSearch& search, float parentOffsetX = 0.0f, float parentOffsetY = 0.0f, float parentScaleX = 1.0f, float parentScaleY = 1.0f) {
    if (!item || !obs_sceneitem_visible(item)) {
        return;
    }

    obs_source_t* src = obs_sceneitem_get_source(item);
    if (!src) {
        return;
    }

    struct vec2 pos{};
    struct vec2 scale{};
    struct vec2 bounds{};
    struct obs_sceneitem_crop crop{};
    obs_sceneitem_get_pos(item, &pos);
    obs_sceneitem_get_scale(item, &scale);
    obs_sceneitem_get_bounds(item, &bounds);
    obs_sceneitem_get_crop(item, &crop);

    tracemotion::SceneItemTransform xf{};
    xf.posX = parentOffsetX + pos.x * parentScaleX;
    xf.posY = parentOffsetY + pos.y * parentScaleY;
    xf.scaleX = scale.x * parentScaleX;
    xf.scaleY = scale.y * parentScaleY;
    xf.alignment = obs_sceneitem_get_alignment(item);
    xf.boundsType = static_cast<int>(obs_sceneitem_get_bounds_type(item));
    xf.boundsX = bounds.x * parentScaleX;
    xf.boundsY = bounds.y * parentScaleY;
    xf.boundsAlignment = obs_sceneitem_get_bounds_alignment(item);
    xf.cropLeft = crop.left;
    xf.cropTop = crop.top;
    xf.cropRight = crop.right;
    xf.cropBottom = crop.bottom;

    if (obs_sceneitem_is_group(item)) {
        struct GroupCtx {
            CaptureCandidateSearch* search;
            float ox;
            float oy;
            float sx;
            float sy;
        } gctx{&search, xf.posX, xf.posY, xf.scaleX, xf.scaleY};

        obs_sceneitem_group_enum_items(
            item,
            [](obs_scene_t*, obs_sceneitem_t* child, void* param) -> bool {
                auto* ctx = static_cast<GroupCtx*>(param);
                EvaluateSceneItem(child, *ctx->search, ctx->ox, ctx->oy, ctx->sx, ctx->sy);
                return true;
            },
            &gctx);
        return;
    }

    const char* rawId = obs_source_get_id(src);
    const std::string srcId = rawId ? rawId : "";

    // Detect visible OBS webcam sources (Dual-Canvas / Coupled Mode)
    if (IsWebcamSourceId(srcId)) {
        const uint32_t wbSrcW = obs_source_get_width(src);
        const uint32_t wbSrcH = obs_source_get_height(src);
        const float effW = static_cast<float>(std::max<int>(1, static_cast<int>(wbSrcW > 0 ? wbSrcW : 1280) - std::max(0, xf.cropLeft) - std::max(0, xf.cropRight)));
        const float effH = static_cast<float>(std::max<int>(1, static_cast<int>(wbSrcH > 0 ? wbSrcH : 720) - std::max(0, xf.cropTop) - std::max(0, xf.cropBottom)));
        float wbX = 0.0f, wbY = 0.0f, wbW = 0.0f, wbH = 0.0f;
        tracemotion::ComputeItemCanvasPlacement(effW, effH, xf, wbX, wbY, wbW, wbH);
        const float area = wbW * wbH;
        if (!search.foundWebcam || area > search.bestWebcamArea) {
            const float outScaleX = (search.baseWidth > 0) ? (static_cast<float>(search.outputWidth) / static_cast<float>(search.baseWidth)) : 1.0f;
            const float outScaleY = (search.baseHeight > 0) ? (static_cast<float>(search.outputHeight) / static_cast<float>(search.baseHeight)) : 1.0f;
            const char* rawName = obs_source_get_name(src);
            search.foundWebcam = true;
            search.bestWebcamArea = area;
            search.bestWebcam.mode = tracemotion::WebcamMode::CoupledCanvas;
            search.bestWebcam.sourceName = rawName ? rawName : srcId;
            search.bestWebcam.width = wbSrcW;
            search.bestWebcam.height = wbSrcH;
            search.bestWebcam.hasCanvasRect = true;
            search.bestWebcam.canvasRect.x = static_cast<int32_t>(std::llround(wbX * outScaleX));
            search.bestWebcam.canvasRect.y = static_cast<int32_t>(std::llround(wbY * outScaleY));
            search.bestWebcam.canvasRect.width = static_cast<uint32_t>(std::max<long long>(1LL, std::llround(wbW * outScaleX)));
            search.bestWebcam.canvasRect.height = static_cast<uint32_t>(std::max<long long>(1LL, std::llround(wbH * outScaleY)));
        }
        return;
    }

    if (!IsCaptureSourceId(srcId)) {
        return;
    }

    const uint32_t srcW = obs_source_get_width(src);
    const uint32_t srcH = obs_source_get_height(src);
    obs_data_t* settings = obs_source_get_settings(src);

    tracemotion::CaptureRect desktopRect{};
    bool matchedRect = false;
    tracemotion::TrackedWindowConfig trackedWin{};

    if (srcId == "monitor_capture" || srcId == "screen_capture") {
        const char* monIdCStr = settings ? obs_data_get_string(settings, "monitor_id") : nullptr;
        const std::string monId = monIdCStr ? monIdCStr : "";
        const int64_t monIdx = settings ? obs_data_get_int(settings, "monitor") : 0;

        const MonitorEntry* matchedMon = nullptr;
        if (!monId.empty()) {
            for (const auto& m : search.monitors) {
                if ((!m.interfaceId.empty() && tracemotion::CaseInsensitiveContains(m.interfaceId, monId)) ||
                    (!m.deviceName.empty() && tracemotion::CaseInsensitiveContains(monId, m.deviceName)) ||
                    (!m.interfaceId.empty() && tracemotion::CaseInsensitiveContains(monId, m.interfaceId))) {
                    matchedMon = &m;
                    break;
                }
            }
        }
        if (!matchedMon && monIdx >= 0 && static_cast<size_t>(monIdx) < search.monitors.size()) {
            // Confirm index monitor matches size if source size known
            const auto& cand = search.monitors[static_cast<size_t>(monIdx)];
            if (srcW == 0 || (cand.rect.width == srcW && cand.rect.height == srcH)) {
                matchedMon = &cand;
            }
        }
        if (!matchedMon && srcW > 0 && srcH > 0) {
            for (const auto& m : search.monitors) {
                if (m.rect.width == srcW && m.rect.height == srcH) {
                    matchedMon = &m;
                    break;
                }
            }
        }
        if (!matchedMon && !search.monitors.empty()) {
            for (const auto& m : search.monitors) {
                if (m.isPrimary) { matchedMon = &m; break; }
            }
            if (!matchedMon) matchedMon = &search.monitors.front();
        }

        if (matchedMon) {
            desktopRect = matchedMon->rect;
            if (srcW > 0 && srcH > 0) {
                desktopRect.width = srcW;
                desktopRect.height = srcH;
            }
            matchedRect = (desktopRect.width > 0 && desktopRect.height > 0);
        }
    } else if (srcId == "window_capture" || srcId == "game_capture") {
        const char* winSpecCStr = settings ? obs_data_get_string(settings, "window") : nullptr;
        const std::string winSpec = winSpecCStr ? winSpecCStr : "";
        const bool clientArea = settings ? obs_data_get_bool(settings, "client_area") : false;
        const bool captureAnyFullscreen = settings ? obs_data_get_bool(settings, "capture_any_fullscreen") : false;

        WindowSearchState wSearch{};
        wSearch.target = tracemotion::ParseObsWindowSetting(winSpec);
        wSearch.hintW = srcW;
        wSearch.hintH = srcH;
        wSearch.clientArea = clientArea;

        if (!wSearch.target.windowClass.empty() || !wSearch.target.exeName.empty() || !wSearch.target.title.empty()) {
            EnumWindows(FindObsTargetWindowProc, reinterpret_cast<LPARAM>(&wSearch));
        }

        if (!wSearch.bestHwnd && captureAnyFullscreen) {
            HWND fg = GetForegroundWindow();
            tracemotion::CaptureRect fgRect{};
            if (tracemotion::TryQueryWindowCaptureRect(fg, clientArea, srcW, srcH, fgRect)) {
                wSearch.bestHwnd = fg;
                wSearch.bestRect = fgRect;
            }
        }

        if (wSearch.bestHwnd && wSearch.bestRect.width > 0 && wSearch.bestRect.height > 0) {
            desktopRect = wSearch.bestRect;
            matchedRect = true;
            trackedWin.hwnd = reinterpret_cast<uintptr_t>(wSearch.bestHwnd);
            trackedWin.clientArea = clientArea;
            trackedWin.canvasBaseWidth = search.baseWidth;
            trackedWin.canvasBaseHeight = search.baseHeight;
            trackedWin.itemTransform = xf;
            trackedWin.sourceWidthHint = srcW;
            trackedWin.sourceHeightHint = srcH;
        }
    }

    if (settings) {
        obs_data_release(settings);
    }

    if (!matchedRect) {
        return;
    }

    const int effW = std::max(1, static_cast<int>(desktopRect.width) - std::max(0, xf.cropLeft) - std::max(0, xf.cropRight));
    const int effH = std::max(1, static_cast<int>(desktopRect.height) - std::max(0, xf.cropTop) - std::max(0, xf.cropBottom));
    float outX = 0.0f, outY = 0.0f, outW = 0.0f, outH = 0.0f;
    tracemotion::ComputeItemCanvasPlacement(static_cast<float>(effW), static_cast<float>(effH), xf, outX, outY, outW, outH);
    const float area = outW * outH;

    if (!search.found || area > search.bestArea) {
        const float outScaleX = (search.baseWidth > 0) ? (static_cast<float>(search.outputWidth) / static_cast<float>(search.baseWidth)) : 1.0f;
        const float outScaleY = (search.baseHeight > 0) ? (static_cast<float>(search.outputHeight) / static_cast<float>(search.baseHeight)) : 1.0f;
        search.found = true;
        search.bestArea = area;
        search.bestSourceId = srcId;
        search.bestDesktopRect = desktopRect;
        search.bestCanvas = tracemotion::ComputeCanvasMappingFromCaptureItem(
            desktopRect, xf, search.baseWidth, search.baseHeight, search.outputWidth, search.outputHeight);
        search.bestTrackedWindow = trackedWin;
        search.hasScreenCanvasRect = true;
        search.bestScreenCanvasRect.x = static_cast<int32_t>(std::llround(outX * outScaleX));
        search.bestScreenCanvasRect.y = static_cast<int32_t>(std::llround(outY * outScaleY));
        search.bestScreenCanvasRect.width = static_cast<uint32_t>(std::max<long long>(1LL, std::llround(outW * outScaleX)));
        search.bestScreenCanvasRect.height = static_cast<uint32_t>(std::max<long long>(1LL, std::llround(outH * outScaleY)));
    }
}

bool ResolveActiveCaptureCanvasGeometry(
    uint32_t baseWidth,
    uint32_t baseHeight,
    uint32_t outputWidth,
    uint32_t outputHeight,
    tracemotion::DisplayCanvasGeometry& outCanvas,
    tracemotion::TrackedWindowConfig& outTrackedWindow,
    std::string& outMatchedSourceId,
    tracemotion::WebcamTelemetryMetadata& outWebcamMeta
) {
    ScopedPerMonitorDpiAwareness dpiGuard;

    obs_source_t* sceneSrc = obs_frontend_get_current_scene();
    if (!sceneSrc) {
        return false;
    }

    obs_scene_t* scene = obs_scene_from_source(sceneSrc);
    if (!scene) {
        obs_source_release(sceneSrc);
        return false;
    }

    CaptureCandidateSearch search{};
    search.baseWidth = baseWidth;
    search.baseHeight = baseHeight;
    search.outputWidth = outputWidth;
    search.outputHeight = outputHeight;
    EnumDisplayMonitors(nullptr, nullptr, CollectMonitorProc, reinterpret_cast<LPARAM>(&search.monitors));

    obs_scene_enum_items(
        scene,
        [](obs_scene_t*, obs_sceneitem_t* item, void* param) -> bool {
            auto* ctx = static_cast<CaptureCandidateSearch*>(param);
            EvaluateSceneItem(item, *ctx);
            return true;
        },
        &search);

    obs_source_release(sceneSrc);

    if (search.foundWebcam) {
        outWebcamMeta = search.bestWebcam;
        if (search.hasScreenCanvasRect) {
            outWebcamMeta.hasScreenRect = true;
            outWebcamMeta.screenRect = search.bestScreenCanvasRect;
        }
    }

    if (!search.found) {
        return false;
    }

    outCanvas = search.bestCanvas;
    outTrackedWindow = search.bestTrackedWindow;
    outMatchedSourceId = search.bestSourceId;
    return true;
}

std::string GetCurrentRecordingOutputPath() {
    obs_output_t* recordingOutput = obs_frontend_get_recording_output();
    if (!recordingOutput) {
        blog(LOG_WARNING, "[TraceMotion] Failed to retrieve recording output handle.");
        return "";
    }

    obs_data_t* settings = obs_output_get_settings(recordingOutput);
    std::string outputPath;

    if (settings) {
        // Standard recording path
        const char* path = obs_data_get_string(settings, "path");
        if (path && *path) {
            outputPath = path;
        } else {
            // Check alternative URL/target fields used in custom/advanced output mode
            const char* url = obs_data_get_string(settings, "url");
            if (url && *url) {
                outputPath = url;
            }
        }
        obs_data_release(settings);
    }

    obs_output_release(recordingOutput);
    return outputPath;
}

void OnFrontendEvent(enum obs_frontend_event event, void* /*private_data*/) {
    auto& worker = tracemotion::GetGlobalTelemetryWorker();
    auto& webcamRec = tracemotion::GetGlobalWebcamRecorder();
    static tracemotion::WebcamTelemetryMetadata gActiveWebcamMeta{};

    switch (event) {
        case OBS_FRONTEND_EVENT_RECORDING_STARTED: {
            blog(LOG_INFO, "[TraceMotion] OBS Recording Started. Initializing telemetry & dual-mode webcam pipeline...");

            // Query active canvas dimensions with stack-safe oversized buffer
            tracemotion::DisplayCanvasGeometry canvas{};
            canvas.sourceWidth = 1920;
            canvas.sourceHeight = 1080;
            canvas.outputWidth = 1920;
            canvas.outputHeight = 1080;
            canvas.sourceX = 0;
            canvas.sourceY = 0;

            alignas(struct obs_video_info) uint8_t oviBuffer[512] = {0};
            auto* ovi = reinterpret_cast<struct obs_video_info*>(oviBuffer);
            if (obs_get_video_info(ovi)) {
                if (ovi->base_width > 0 && ovi->base_width <= 16384) {
                    canvas.sourceWidth = ovi->base_width;
                }
                if (ovi->base_height > 0 && ovi->base_height <= 16384) {
                    canvas.sourceHeight = ovi->base_height;
                }
                if (ovi->output_width > 0 && ovi->output_width <= 16384) {
                    canvas.outputWidth = ovi->output_width;
                } else {
                    canvas.outputWidth = canvas.sourceWidth;
                }
                if (ovi->output_height > 0 && ovi->output_height <= 16384) {
                    canvas.outputHeight = ovi->output_height;
                } else {
                    canvas.outputHeight = canvas.sourceHeight;
                }
            }

            const std::string outputPath = GetCurrentRecordingOutputPath();
            const uint64_t startPtsNs = os_gettime_ns();

            tracemotion::TrackedWindowConfig trackedWindow{};
            std::string matchedSourceId;
            gActiveWebcamMeta = tracemotion::WebcamTelemetryMetadata{};
            const bool resolvedSource = ResolveActiveCaptureCanvasGeometry(
                canvas.sourceWidth,
                canvas.sourceHeight,
                canvas.outputWidth,
                canvas.outputHeight,
                canvas,
                trackedWindow,
                matchedSourceId,
                gActiveWebcamMeta);

            // Mode 1 (Separate Synced File): if no OBS scene webcam holds the camera, try opt-in Media Foundation capture
            if (gActiveWebcamMeta.mode == tracemotion::WebcamMode::None) {
                webcamRec.Start(outputPath, startPtsNs, gActiveWebcamMeta);
            } else {
                blog(LOG_INFO, "[TraceMotion] Detected Coupled-Canvas OBS webcam source '%s' at (%d,%d %ux%u)",
                     gActiveWebcamMeta.sourceName.c_str(),
                     gActiveWebcamMeta.canvasRect.x, gActiveWebcamMeta.canvasRect.y,
                     gActiveWebcamMeta.canvasRect.width, gActiveWebcamMeta.canvasRect.height);
            }

            blog(LOG_INFO,
                 "[TraceMotion] Target output: %s (Source: %s | CaptureOrigin: %d,%d | CaptureSpan: %ux%u -> Output: %ux%u | Webcam: %s)",
                 outputPath.empty() ? "(pending determination)" : outputPath.c_str(),
                 resolvedSource ? matchedSourceId.c_str() : "default-canvas",
                 canvas.sourceX, canvas.sourceY,
                 canvas.sourceWidth, canvas.sourceHeight,
                 canvas.outputWidth, canvas.outputHeight,
                 std::string(tracemotion::ToString(gActiveWebcamMeta.mode)).c_str());

            worker.Start(outputPath, canvas, startPtsNs, trackedWindow, gActiveWebcamMeta);
            break;
        }

        case OBS_FRONTEND_EVENT_RECORDING_PAUSED: {
            blog(LOG_INFO, "[TraceMotion] Recording paused. Suspending telemetry & webcam logging.");
            const uint64_t pauseNs = os_gettime_ns();
            worker.Pause(pauseNs);
            webcamRec.Pause(pauseNs);
            break;
        }

        case OBS_FRONTEND_EVENT_RECORDING_UNPAUSED: {
            blog(LOG_INFO, "[TraceMotion] Recording resumed. Resuming telemetry & webcam logging.");
            const uint64_t resumeNs = os_gettime_ns();
            worker.Resume(resumeNs);
            webcamRec.Resume(resumeNs);
            break;
        }

        case OBS_FRONTEND_EVENT_RECORDING_STOPPED: {
            blog(LOG_INFO, "[TraceMotion] OBS Recording Stopped. Finalizing webcam & writing sidecar JSON...");

            std::string finalPath;
            char* lastRecording = obs_frontend_get_last_recording();
            if (lastRecording && *lastRecording) {
                blog(LOG_INFO, "[TraceMotion] Confirmed recorded file: %s", lastRecording);
                finalPath = lastRecording;
                bfree(lastRecording);
            }

            if (webcamRec.IsRunning()) {
                webcamRec.Stop(finalPath, gActiveWebcamMeta);
                worker.SetWebcamMetadata(gActiveWebcamMeta);
            }

            worker.Stop(os_gettime_ns(), finalPath);
            blog(LOG_INFO, "[TraceMotion] Telemetry JSON successfully emitted.");
            break;
        }

        default:
            break;
    }
}

} // namespace

extern "C" {

MODULE_EXPORT bool obs_module_load(void) {
    blog(LOG_INFO, "[TraceMotion] Loading TraceMotion OBS Studio Telemetry & Dual-Webcam Plugin v2.0.0...");
    obs_frontend_add_event_callback(OnFrontendEvent, nullptr);
    return true;
}

MODULE_EXPORT void obs_module_unload(void) {
    blog(LOG_INFO, "[TraceMotion] Unloading TraceMotion OBS Studio Telemetry Plugin...");
    obs_frontend_remove_event_callback(OnFrontendEvent, nullptr);

    auto& webcamRec = tracemotion::GetGlobalWebcamRecorder();
    if (webcamRec.IsRunning()) {
        tracemotion::WebcamTelemetryMetadata dummy{};
        webcamRec.Stop("", dummy);
    }

    auto& worker = tracemotion::GetGlobalTelemetryWorker();
    if (worker.IsRunning()) {
        worker.Stop(os_gettime_ns());
    }
}

} // extern "C"
