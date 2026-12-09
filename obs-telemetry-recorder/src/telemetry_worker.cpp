#include "telemetry_worker.hpp"
#include <util/platform.h>

#include <objbase.h>
#include <unknwn.h>
#include <oleauto.h>
#include <UIAutomation.h>
#include <cmath>
#include <cctype>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <iostream>
#include <algorithm>
#include <filesystem>
#include <vector>
#include <timeapi.h>

#pragma comment(lib, "winmm.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "oleaut32.lib")

namespace tracemotion {

namespace {

LRESULT CALLBACK LowLevelMouseProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode == HC_ACTION) {
        const auto* hookStruct = reinterpret_cast<const MSLLHOOKSTRUCT*>(lParam);
        if (hookStruct) {
            GetGlobalTelemetryWorker().OnLowLevelMouseHook(wParam, *hookStruct);
        }
    }
    return CallNextHookEx(nullptr, nCode, wParam, lParam);
}

LRESULT CALLBACK LowLevelKeyboardProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode == HC_ACTION && (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN)) {
        const auto* kbStruct = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lParam);
        if (kbStruct) {
            GetGlobalTelemetryWorker().OnLowLevelKeyboardHook(wParam, *kbStruct);
        }
    }
    return CallNextHookEx(nullptr, nCode, wParam, lParam);
}

bool IsIgnoredTypingVirtualKey(DWORD vkCode) noexcept {
    switch (vkCode) {
        case VK_SHIFT:
        case VK_LSHIFT:
        case VK_RSHIFT:
        case VK_CONTROL:
        case VK_LCONTROL:
        case VK_RCONTROL:
        case VK_MENU:
        case VK_LMENU:
        case VK_RMENU:
        case VK_LWIN:
        case VK_RWIN:
        case VK_CAPITAL:
        case VK_NUMLOCK:
        case VK_SCROLL:
        case VK_ESCAPE:
        case VK_SNAPSHOT:
        case VK_PRINT:
        case VK_PAUSE:
            return true;
        default:
            return (vkCode >= VK_F1 && vkCode <= VK_F24);
    }
}

} // namespace

TelemetryWorker& GetGlobalTelemetryWorker() {
    static TelemetryWorker instance;
    return instance;
}

TelemetryWorker::TelemetryWorker() {
    InitializeCursorMap();
    samples_.reserve(INITIAL_RESERVE_SAMPLES);
}

TelemetryWorker::~TelemetryWorker() {
    if (IsRunning()) {
        Stop(0);
    }
}

void TelemetryWorker::InitializeCursorMap() {
    cursorMap_.clear();
    cursorMap_[LoadCursor(nullptr, IDC_ARROW)]       = CursorVisualType::Arrow;
    cursorMap_[LoadCursor(nullptr, IDC_IBEAM)]       = CursorVisualType::Text;
    cursorMap_[LoadCursor(nullptr, IDC_HAND)]        = CursorVisualType::Pointer;
    cursorMap_[LoadCursor(nullptr, IDC_CROSS)]       = CursorVisualType::Crosshair;
    cursorMap_[LoadCursor(nullptr, IDC_NO)]          = CursorVisualType::NotAllowed;
    cursorMap_[LoadCursor(nullptr, IDC_SIZEWE)]      = CursorVisualType::ResizeEW;
    cursorMap_[LoadCursor(nullptr, IDC_SIZENS)]      = CursorVisualType::ResizeNS;
    cursorMap_[LoadCursor(nullptr, IDC_SIZENWSE)]    = CursorVisualType::ResizeNWSE;
    cursorMap_[LoadCursor(nullptr, IDC_SIZENESW)]    = CursorVisualType::ResizeNESW;
    cursorMap_[LoadCursor(nullptr, IDC_SIZEALL)]     = CursorVisualType::OpenHand;
    cursorMap_[LoadCursor(nullptr, IDC_WAIT)]        = CursorVisualType::Wait;
    cursorMap_[LoadCursor(nullptr, IDC_APPSTARTING)] = CursorVisualType::Wait;
    cursorMap_[LoadCursor(nullptr, IDC_HELP)]        = CursorVisualType::Help;
}

CursorVisualType TelemetryWorker::ClassifyDynamicCursor(HCURSOR hCursor) const {
    if (!hCursor) return CursorVisualType::Arrow;

    ICONINFO ii{};
    if (!GetIconInfo(hCursor, &ii)) {
        return CursorVisualType::Arrow;
    }

    // RAII guard ensuring GDI objects are deleted on all return paths
    struct IconGuard {
        HBITMAP mask{nullptr};
        HBITMAP color{nullptr};
        ~IconGuard() {
            if (mask) DeleteObject(mask);
            if (color) DeleteObject(color);
        }
    } guard{ii.hbmMask, ii.hbmColor};

    if (!ii.hbmMask) {
        return CursorVisualType::Arrow;
    }

    BITMAP bmMask{};
    if (!GetObject(ii.hbmMask, sizeof(BITMAP), &bmMask) || bmMask.bmWidth <= 0 || bmMask.bmHeight <= 0) {
        return CursorVisualType::Arrow;
    }

    const int width = bmMask.bmWidth;
    const int height = ii.hbmColor ? bmMask.bmHeight : (bmMask.bmHeight / 2);
    if (width <= 0 || height <= 0 || width > 256 || height > 256) {
        return CursorVisualType::Arrow;
    }

    // Extract mask bits
    const int maskPitch = ((width + 31) / 32) * 4;
    std::vector<uint8_t> maskBits(maskPitch * bmMask.bmHeight, 0);
    if (GetBitmapBits(ii.hbmMask, static_cast<LONG>(maskBits.size()), maskBits.data()) <= 0) {
        return CursorVisualType::Arrow;
    }

    // Extract color bits if 32bpp color icon exists
    std::vector<uint32_t> colorPixels;
    bool hasColorAlpha = false;
    if (ii.hbmColor) {
        BITMAP bmColor{};
        if (GetObject(ii.hbmColor, sizeof(BITMAP), &bmColor) && bmColor.bmBitsPixel == 32) {
            colorPixels.resize(width * height, 0);
            if (GetBitmapBits(ii.hbmColor, static_cast<LONG>(colorPixels.size() * sizeof(uint32_t)), colorPixels.data()) > 0) {
                for (uint32_t px : colorPixels) {
                    if ((px >> 24) > 16) {
                        hasColorAlpha = true;
                        break;
                    }
                }
            }
        }
    }

    auto isPixelVisible = [&](int x, int y) -> bool {
        if (x < 0 || x >= width || y < 0 || y >= height) return false;
        if (hasColorAlpha) {
            const uint32_t px = colorPixels[y * width + x];
            return ((px >> 24) > 20);
        }
        const uint8_t* row = maskBits.data() + (y * maskPitch);
        const bool andBit = (row[x / 8] & (0x80 >> (x % 8))) != 0;
        if (ii.hbmColor) {
            return !andBit;
        } else {
            const uint8_t* xorRow = maskBits.data() + ((y + height) * maskPitch);
            const bool xorBit = (xorRow[x / 8] & (0x80 >> (x % 8))) != 0;
            return (!andBit || xorBit);
        }
    };

    int minX = width, maxX = -1;
    int minY = height, maxY = -1;
    int visiblePixelCount = 0;

    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            if (isPixelVisible(x, y)) {
                if (x < minX) minX = x;
                if (x > maxX) maxX = x;
                if (y < minY) minY = y;
                if (y > maxY) maxY = y;
                visiblePixelCount++;
            }
        }
    }

    if (maxX < minX || maxY < minY || visiblePixelCount < 4) {
        return CursorVisualType::Arrow;
    }

    const int bbW = maxX - minX + 1;
    const int bbH = maxY - minY + 1;
    const float aspect = static_cast<float>(bbW) / static_cast<float>(bbH);

    const float hxNorm = static_cast<float>(ii.xHotspot - minX) / static_cast<float>(bbW);
    const float hyNorm = static_cast<float>(ii.yHotspot - minY) / static_cast<float>(bbH);

    const int midY = minY + bbH / 2;
    const int midX = minX + bbW / 2;

    int topHalfCount = 0, bottomHalfCount = 0;
    int leftHalfCount = 0, rightHalfCount = 0;
    for (int y = minY; y <= maxY; ++y) {
        for (int x = minX; x <= maxX; ++x) {
            if (isPixelVisible(x, y)) {
                if (y < midY) topHalfCount++;
                else bottomHalfCount++;
                if (x < midX) leftHalfCount++;
                else rightHalfCount++;
            }
        }
    }

    const float fillRatio = static_cast<float>(visiblePixelCount) / static_cast<float>(bbW * bbH);

    // 1. Text / I-Beam: Narrow vertical shape, centered hotspot
    if (aspect <= 0.55f && hxNorm >= 0.25f && hxNorm <= 0.75f && hyNorm >= 0.25f && hyNorm <= 0.75f) {
        return CursorVisualType::Text;
    }

    // 2. Horizontal Resize (ResizeEW): Wide aspect ratio, centered hotspot
    if (aspect >= 1.35f && hxNorm >= 0.30f && hxNorm <= 0.70f && hyNorm >= 0.25f && hyNorm <= 0.75f) {
        return CursorVisualType::ResizeEW;
    }

    // 3. Vertical Resize (ResizeNS): Tall aspect ratio, centered hotspot, wider tips
    if (aspect <= 0.70f && (static_cast<float>(bbH) / static_cast<float>(bbW)) >= 1.40f &&
        hxNorm >= 0.30f && hxNorm <= 0.70f && hyNorm >= 0.30f && hyNorm <= 0.70f) {
        int centerRowPixels = 0;
        int tipRowPixels = 0;
        for (int x = minX; x <= maxX; ++x) {
            if (isPixelVisible(x, midY)) centerRowPixels++;
            if (isPixelVisible(x, minY + 1) || isPixelVisible(x, maxY - 1)) tipRowPixels++;
        }
        if (tipRowPixels > centerRowPixels * 2 || aspect > 0.45f) {
            return CursorVisualType::ResizeNS;
        }
        return CursorVisualType::Text;
    }

    // 4. Pointer / Hand: Pointing finger tip at top, palm in lower half
    if (hyNorm <= 0.22f && hxNorm >= 0.05f && hxNorm <= 0.58f &&
        bottomHalfCount > static_cast<int>(topHalfCount * 1.3f) && aspect >= 0.55f && aspect <= 1.25f) {
        return CursorVisualType::Pointer;
    }

    // 5. Crosshair: Symmetric in X and Y, centered hotspot
    if (aspect >= 0.80f && aspect <= 1.25f &&
        hxNorm >= 0.40f && hxNorm <= 0.60f && hyNorm >= 0.40f && hyNorm <= 0.60f) {
        const float lrDiff = std::abs(static_cast<float>(leftHalfCount - rightHalfCount)) / static_cast<float>(visiblePixelCount);
        const float tbDiff = std::abs(static_cast<float>(topHalfCount - bottomHalfCount)) / static_cast<float>(visiblePixelCount);
        if (lrDiff < 0.15f && tbDiff < 0.15f && fillRatio < 0.40f) {
            return CursorVisualType::Crosshair;
        }
    }

    // 6. Diagonal Resizes (NWSE / NESW)
    if (aspect >= 0.75f && aspect <= 1.35f &&
        hxNorm >= 0.35f && hxNorm <= 0.65f && hyNorm >= 0.35f && hyNorm <= 0.65f) {
        int nwPixels = 0, nePixels = 0;
        for (int y = minY; y <= maxY; ++y) {
            for (int x = minX; x <= maxX; ++x) {
                if (isPixelVisible(x, y)) {
                    if ((x < midX && y < midY) || (x > midX && y > midY)) nwPixels++;
                    if ((x > midX && y < midY) || (x < midX && y > midY)) nePixels++;
                }
            }
        }
        if (nwPixels > static_cast<int>(nePixels * 1.8f)) {
            return CursorVisualType::ResizeNWSE;
        }
        if (nePixels > static_cast<int>(nwPixels * 1.8f)) {
            return CursorVisualType::ResizeNESW;
        }
    }

    // 7. OpenHand / ClosedHand
    if (aspect >= 0.70f && aspect <= 1.25f &&
        hxNorm >= 0.30f && hxNorm <= 0.70f && hyNorm >= 0.20f && hyNorm <= 0.65f) {
        if (fillRatio > 0.48f) {
            return CursorVisualType::ClosedHand;
        }
        if (fillRatio > 0.25f) {
            return CursorVisualType::OpenHand;
        }
    }

    // 8. NotAllowed
    if (aspect >= 0.85f && aspect <= 1.15f &&
        hxNorm >= 0.40f && hxNorm <= 0.60f && hyNorm >= 0.40f && hyNorm <= 0.60f) {
        return CursorVisualType::NotAllowed;
    }

    // 9. Standard Arrow
    if (hxNorm <= 0.20f && hyNorm <= 0.20f) {
        return CursorVisualType::Arrow;
    }

    return CursorVisualType::Arrow;
}

CursorVisualType TelemetryWorker::QueryCurrentCursorType(bool allowDynamicInspect) const {
    CURSORINFO ci{};
    ci.cbSize = sizeof(ci);
    if (GetCursorInfo(&ci) && (ci.flags & CURSOR_SHOWING) && ci.hCursor != nullptr) {
        // Fast path 1: Standard system IDC cursor handles
        auto it = cursorMap_.find(ci.hCursor);
        if (it != cursorMap_.end()) {
            lastKnownCursorType_ = it->second;
            return it->second;
        }

        // Fast path 2: Dynamic handle cache (< 2ns)
        auto dIt = dynamicCursorCache_.find(ci.hCursor);
        if (dIt != dynamicCursorCache_.end()) {
            lastKnownCursorType_ = dIt->second;
            return dIt->second;
        }

        if (!allowDynamicInspect) {
            return lastKnownCursorType_;
        }

        // Path 3: Inspect icon info and mask geometry (worker thread only)
        const CursorVisualType detected = ClassifyDynamicCursor(ci.hCursor);
        if (dynamicCursorCache_.size() > 512) {
            dynamicCursorCache_.clear();
        }
        dynamicCursorCache_[ci.hCursor] = detected;
        lastKnownCursorType_ = detected;
        return detected;
    }
    return lastKnownCursorType_;
}

bool TelemetryWorker::Start(
    const std::string& outputPath,
    const DisplayCanvasGeometry& canvas,
    uint64_t startPtsNs,
    const TrackedWindowConfig& trackedWindow,
    const WebcamTelemetryMetadata& webcamMeta
) {
    if (isRunning_.load(std::memory_order_acquire)) {
        return false;
    }

    videoOutputPath_ = outputPath;
    canvas_ = canvas;
    trackedWindow_ = trackedWindow;
    webcamMeta_ = webcamMeta;
    lastWindowRectQueryNs_ = 0;
    startPtsNs_ = startPtsNs;
    lastPausePtsNs_ = 0;
    accumulatedPausedNs_ = 0;

    lastLeftClickTimeMs_ = 0;
    lastLeftClickCx_ = 0.0f;
    lastLeftClickCy_ = 0.0f;

    mouseHookActive_.store(false, std::memory_order_release);
    uint8_t initMask = 0;
    if ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0) initMask |= 0x01;
    if ((GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0) initMask |= 0x02;
    if ((GetAsyncKeyState(VK_MBUTTON) & 0x8000) != 0) initMask |= 0x04;
    hookButtonMask_.store(initMask, std::memory_order_release);

    lastKeyEventNs_.store(0, std::memory_order_release);
    pendingTypingEvent_.store(false, std::memory_order_release);
    lastCaretQueryNs_ = 0;
    hasLastCaretPos_ = false;
    hasLastTextAnchor_ = false;

    {
        std::lock_guard<std::mutex> lock(bufferMutex_);
        samples_.clear();
    }

    dynamicCursorCache_.clear();

    isRunning_.store(true, std::memory_order_release);
    isPaused_.store(false, std::memory_order_release);

    workerThread_ = std::thread(&TelemetryWorker::WorkerLoop, this);
    return true;
}

void TelemetryWorker::SetWebcamMetadata(const WebcamTelemetryMetadata& meta) {
    std::lock_guard<std::mutex> lock(bufferMutex_);
    webcamMeta_ = meta;
}

void TelemetryWorker::Pause(uint64_t pausePtsNs) {
    if (!isRunning_.load(std::memory_order_acquire) || isPaused_.load(std::memory_order_acquire)) {
        return;
    }

    lastPausePtsNs_ = pausePtsNs;
    isPaused_.store(true, std::memory_order_release);
}

void TelemetryWorker::Resume(uint64_t resumePtsNs) {
    if (!isRunning_.load(std::memory_order_acquire) || !isPaused_.load(std::memory_order_acquire)) {
        return;
    }

    if (lastPausePtsNs_ > 0 && resumePtsNs >= lastPausePtsNs_) {
        accumulatedPausedNs_ += (resumePtsNs - lastPausePtsNs_);
    }
    lastPausePtsNs_ = 0;
    isPaused_.store(false, std::memory_order_release);
}

bool TelemetryWorker::Stop(uint64_t /*stopPtsNs*/, const std::string& overrideOutputPath) {
    if (!isRunning_.load(std::memory_order_acquire)) {
        return false;
    }

    if (!overrideOutputPath.empty()) {
        videoOutputPath_ = overrideOutputPath;
    }

    isRunning_.store(false, std::memory_order_release);

    const DWORD targetThreadId = workerThreadId_.load(std::memory_order_acquire);
    if (targetThreadId != 0) {
        PostThreadMessage(targetThreadId, WM_QUIT, 0, 0);
    }

    if (workerThread_.joinable()) {
        workerThread_.join();
    }

    FlushJsonToFile();
    return true;
}

void TelemetryWorker::OnLowLevelMouseHook(WPARAM wParam, const MSLLHOOKSTRUCT& info) {
    if (!isRunning_.load(std::memory_order_acquire) || isPaused_.load(std::memory_order_acquire)) {
        return;
    }

    switch (wParam) {
        case WM_LBUTTONDOWN:
            hookButtonMask_.fetch_or(0x01, std::memory_order_acq_rel);
            SamplePositionAndState(InteractionType::Click, 0, 0, true);
            return;
        case WM_RBUTTONDOWN:
            hookButtonMask_.fetch_or(0x02, std::memory_order_acq_rel);
            SamplePositionAndState(InteractionType::RightClick, 0, 0, true);
            return;
        case WM_MBUTTONDOWN:
            hookButtonMask_.fetch_or(0x04, std::memory_order_acq_rel);
            SamplePositionAndState(InteractionType::MiddleClick, 0, 0, true);
            return;
        case WM_LBUTTONUP:
            hookButtonMask_.fetch_and(static_cast<uint8_t>(~0x01), std::memory_order_acq_rel);
            SamplePositionAndState(InteractionType::MouseUp, 0, 0, true);
            return;
        case WM_RBUTTONUP:
            hookButtonMask_.fetch_and(static_cast<uint8_t>(~0x02), std::memory_order_acq_rel);
            SamplePositionAndState(InteractionType::MouseUp, 0, 0, true);
            return;
        case WM_MBUTTONUP:
            hookButtonMask_.fetch_and(static_cast<uint8_t>(~0x04), std::memory_order_acq_rel);
            SamplePositionAndState(InteractionType::MouseUp, 0, 0, true);
            return;
        case WM_MOUSEWHEEL: {
            const int16_t rawDelta = static_cast<int16_t>(HIWORD(info.mouseData));
            if (rawDelta != 0) {
                // Positive deltaY follows scroll-down convention; non-zero signals scroll activity
                SamplePositionAndState(InteractionType::Scroll, -static_cast<int32_t>(rawDelta), 0, true);
            }
            return;
        }
        case WM_MOUSEHWHEEL: {
            const int16_t rawDelta = static_cast<int16_t>(HIWORD(info.mouseData));
            if (rawDelta != 0) {
                SamplePositionAndState(InteractionType::Scroll, 0, static_cast<int32_t>(rawDelta), true);
            }
            return;
        }
        default:
            return;
    }
}

void TelemetryWorker::OnLowLevelKeyboardHook(WPARAM /*wParam*/, const KBDLLHOOKSTRUCT& info) {
    if (!isRunning_.load(std::memory_order_acquire) || isPaused_.load(std::memory_order_acquire)) {
        return;
    }
    if (IsIgnoredTypingVirtualKey(info.vkCode)) {
        return;
    }
    if ((GetAsyncKeyState(VK_MENU) & 0x8000) != 0 ||
        ((GetAsyncKeyState(VK_LWIN) | GetAsyncKeyState(VK_RWIN)) & 0x8000) != 0) {
        return;
    }
    // Privacy-safe: record only timestamp + activity flag; never store key codes or text
    lastKeyEventNs_.store(os_gettime_ns(), std::memory_order_release);
    pendingTypingEvent_.store(true, std::memory_order_release);
}

bool TelemetryWorker::QueryFocusedCaretNormalized(void* pUiaRaw, float& outX, float& outY, uint64_t nowNs) {
    const float denomW = (canvas_.sourceWidth > 0) ? static_cast<float>(canvas_.sourceWidth) : 1920.0f;
    const float denomH = (canvas_.sourceHeight > 0) ? static_cast<float>(canvas_.sourceHeight) : 1080.0f;

    auto tryNormalizeScreenPt = [&](double sx, double sy) -> bool {
        const double relX = sx - static_cast<double>(canvas_.sourceX);
        const double relY = sy - static_cast<double>(canvas_.sourceY);
        if (relX < -200.0 || relX > denomW + 200.0 || relY < -200.0 || relY > denomH + 200.0) {
            return false;
        }
        outX = std::clamp(static_cast<float>(relX / denomW), 0.0f, 1.0f);
        outY = std::clamp(static_cast<float>(relY / denomH), 0.0f, 1.0f);
        hasLastCaretPos_ = true;
        lastCaretX_ = outX;
        lastCaretY_ = outY;
        return true;
    };

    // Path 1: Win32 GetGUIThreadInfo caret rectangle (fast, works across native controls)
    HWND fg = GetForegroundWindow();
    if (fg) {
        DWORD tid = GetWindowThreadProcessId(fg, nullptr);
        if (tid != 0) {
            GUITHREADINFO gti{};
            gti.cbSize = sizeof(gti);
            if (GetGUIThreadInfo(tid, &gti) && gti.hwndCaret != nullptr) {
                if (gti.rcCaret.right > gti.rcCaret.left || gti.rcCaret.bottom > gti.rcCaret.top) {
                    POINT cpt{
                        (gti.rcCaret.left + gti.rcCaret.right) / 2,
                        (gti.rcCaret.top + gti.rcCaret.bottom) / 2
                    };
                    if (ClientToScreen(gti.hwndCaret, &cpt)) {
                        if (tryNormalizeScreenPt(static_cast<double>(cpt.x), static_cast<double>(cpt.y))) {
                            return true;
                        }
                    }
                }
            }
        }
    }

    // Path 2: Windows UI Automation TextPattern2 / TextPattern (throttled on worker thread)
    auto* uia = static_cast<IUIAutomation*>(pUiaRaw);
    if (uia && (nowNs - lastCaretQueryNs_) >= 45'000'000ULL) {
        lastCaretQueryNs_ = nowNs;
        IUIAutomationElement* focused = nullptr;
        if (SUCCEEDED(uia->GetFocusedElement(&focused)) && focused != nullptr) {
            auto extractFromRange = [&](IUIAutomationTextRange* range) -> bool {
                if (!range) return false;
                SAFEARRAY* rects = nullptr;
                bool ok = false;
                if (SUCCEEDED(range->GetBoundingRectangles(&rects)) && rects != nullptr) {
                    LONG lb = 0, ub = -1;
                    if (SafeArrayGetDim(rects) == 1 &&
                        SUCCEEDED(SafeArrayGetLBound(rects, 1, &lb)) &&
                        SUCCEEDED(SafeArrayGetUBound(rects, 1, &ub)) &&
                        (ub - lb + 1) >= 4) {
                        double* data = nullptr;
                        if (SUCCEEDED(SafeArrayAccessData(rects, reinterpret_cast<void**>(&data))) && data != nullptr) {
                            const double rw = data[2];
                            const double rh = data[3];
                            const double rx = data[0] + rw * 0.5;
                            const double ry = data[1] + rh * 0.5;
                            if (rh > 0.0 && (rx != 0.0 || ry != 0.0)) {
                                ok = tryNormalizeScreenPt(rx, ry);
                            }
                            SafeArrayUnaccessData(rects);
                        }
                    }
                    SafeArrayDestroy(rects);
                }
                return ok;
            };

            bool foundCaret = false;
            IUnknown* unkPat2 = nullptr;
            if (SUCCEEDED(focused->GetCurrentPattern(UIA_TextPattern2Id, &unkPat2)) && unkPat2 != nullptr) {
                IUIAutomationTextPattern2* tp2 = nullptr;
                if (SUCCEEDED(unkPat2->QueryInterface(IID_PPV_ARGS(&tp2))) && tp2 != nullptr) {
                    BOOL isActive = FALSE;
                    IUIAutomationTextRange* caretRange = nullptr;
                    if (SUCCEEDED(tp2->GetCaretRange(&isActive, &caretRange)) && caretRange != nullptr) {
                        foundCaret = extractFromRange(caretRange);
                        caretRange->Release();
                    }
                    tp2->Release();
                }
                unkPat2->Release();
            }

            if (!foundCaret) {
                IUnknown* unkPat = nullptr;
                if (SUCCEEDED(focused->GetCurrentPattern(UIA_TextPatternId, &unkPat)) && unkPat != nullptr) {
                    IUIAutomationTextPattern* tp = nullptr;
                    if (SUCCEEDED(unkPat->QueryInterface(IID_PPV_ARGS(&tp))) && tp != nullptr) {
                        IUIAutomationTextRangeArray* selArr = nullptr;
                        if (SUCCEEDED(tp->GetSelection(&selArr)) && selArr != nullptr) {
                            int len = 0;
                            if (SUCCEEDED(selArr->get_Length(&len)) && len > 0) {
                                IUIAutomationTextRange* selRange = nullptr;
                                if (SUCCEEDED(selArr->GetElement(0, &selRange)) && selRange != nullptr) {
                                    foundCaret = extractFromRange(selRange);
                                    selRange->Release();
                                }
                            }
                            selArr->Release();
                        }
                        tp->Release();
                    }
                    unkPat->Release();
                }
            }

            focused->Release();
            if (foundCaret) {
                return true;
            }
        }
    }

    if (hasLastCaretPos_) {
        outX = lastCaretX_;
        outY = lastCaretY_;
        return true;
    }
    if (hasLastTextAnchor_) {
        outX = lastTextAnchorX_;
        outY = lastTextAnchorY_;
        return true;
    }
    return false;
}

void TelemetryWorker::UpdateTrackedWindowGeometry(uint64_t nowNs) {
    if (trackedWindow_.hwnd == 0) {
        return;
    }
    if (lastWindowRectQueryNs_ > 0 && nowNs > lastWindowRectQueryNs_ &&
        (nowNs - lastWindowRectQueryNs_) < 100'000'000ULL) {
        return;
    }
    lastWindowRectQueryNs_ = nowNs;

    HWND targetHwnd = reinterpret_cast<HWND>(trackedWindow_.hwnd);
    CaptureRect rect{};
    if (TryQueryWindowCaptureRect(
            targetHwnd,
            trackedWindow_.clientArea,
            trackedWindow_.sourceWidthHint,
            trackedWindow_.sourceHeightHint,
            rect)) {
        canvas_ = ComputeCanvasMappingFromCaptureItem(
            rect,
            trackedWindow_.itemTransform,
            trackedWindow_.canvasBaseWidth,
            trackedWindow_.canvasBaseHeight,
            canvas_.outputWidth,
            canvas_.outputHeight);
    }
}

void TelemetryWorker::SamplePositionAndState(InteractionType interaction, int32_t scrollDeltaY, int32_t scrollDeltaX, bool fromHook, bool activeTyping) {
    POINT pt{};
    if (!GetPhysicalCursorPos(&pt)) {
        GetCursorPos(&pt);
    }

    const float denomW = (canvas_.sourceWidth > 0) ? static_cast<float>(canvas_.sourceWidth) : 1920.0f;
    const float denomH = (canvas_.sourceHeight > 0) ? static_cast<float>(canvas_.sourceHeight) : 1080.0f;

    float cx = (static_cast<float>(pt.x) - static_cast<float>(canvas_.sourceX)) / denomW;
    float cy = (static_cast<float>(pt.y) - static_cast<float>(canvas_.sourceY)) / denomH;

    cx = std::clamp(cx, 0.0f, 1.0f);
    cy = std::clamp(cy, 0.0f, 1.0f);

    const uint64_t nowNs = os_gettime_ns();
    uint64_t elapsedNs = 0;
    if (nowNs > (startPtsNs_ + accumulatedPausedNs_)) {
        elapsedNs = nowNs - startPtsNs_ - accumulatedPausedNs_;
    }
    const uint32_t timeMs = static_cast<uint32_t>(elapsedNs / 1'000'000ULL);

    const CursorVisualType cursorType = QueryCurrentCursorType(!fromHook);

    if (interaction == InteractionType::Click) {
        const float dist = std::hypot(cx - lastLeftClickCx_, cy - lastLeftClickCy_);
        if (lastLeftClickTimeMs_ > 0 &&
            (timeMs - lastLeftClickTimeMs_) <= DOUBLE_CLICK_TIME_THRESHOLD_MS &&
            dist <= DOUBLE_CLICK_DISTANCE_THRESHOLD) {
            interaction = InteractionType::DoubleClick;
        }
        lastLeftClickTimeMs_ = timeMs;
        lastLeftClickCx_ = cx;
        lastLeftClickCy_ = cy;
        hasLastCaretPos_ = false;
        hasLastTextAnchor_ = true;
        lastTextAnchorX_ = cx;
        lastTextAnchorY_ = cy;
    } else if (cursorType == CursorVisualType::Text) {
        hasLastTextAnchor_ = true;
        lastTextAnchorX_ = cx;
        lastTextAnchorY_ = cy;
    }

    CursorSample sample{};
    sample.timeMs = timeMs;
    sample.cx = cx;
    sample.cy = cy;
    sample.interaction = interaction;
    sample.cursorType = cursorType;
    sample.scrollDelta = (scrollDeltaY != 0) ? scrollDeltaY : scrollDeltaX;
    sample.scrollDeltaX = scrollDeltaX;
    sample.isTyping = (interaction == InteractionType::Typing) || (activeTyping && interaction == InteractionType::Move);

    if (sample.isTyping) {
        sample.hasTypingPos = true;
        if (hasLastCaretPos_) {
            sample.typingX = lastCaretX_;
            sample.typingY = lastCaretY_;
        } else if (hasLastTextAnchor_) {
            sample.typingX = lastTextAnchorX_;
            sample.typingY = lastTextAnchorY_;
        } else {
            sample.typingX = cx;
            sample.typingY = cy;
        }
    }

    {
        std::lock_guard<std::mutex> lock(bufferMutex_);
        if (!samples_.empty()) {
            auto& prev = samples_.back();
            if (prev.timeMs == timeMs) {
                if (interaction == InteractionType::Move && prev.interaction != InteractionType::Move) {
                    return;
                }
                if (interaction == InteractionType::Scroll && prev.interaction == InteractionType::Scroll) {
                    prev.scrollDelta += sample.scrollDelta;
                    prev.scrollDeltaX += sample.scrollDeltaX;
                    return;
                }
            }
            if (prev.timeMs == timeMs && prev.interaction == interaction &&
                std::abs(prev.cx - cx) < 0.0001f && std::abs(prev.cy - cy) < 0.0001f) {
                return;
            }
        }
        samples_.push_back(sample);
    }
}

void TelemetryWorker::WorkerLoop() {
    workerThreadId_.store(GetCurrentThreadId(), std::memory_order_release);

    typedef DPI_AWARENESS_CONTEXT (WINAPI *PFN_SetThreadDpiAwarenessContext)(DPI_AWARENESS_CONTEXT);
    auto pfnSetThreadDpi = reinterpret_cast<PFN_SetThreadDpiAwarenessContext>(
        GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetThreadDpiAwarenessContext"));
    if (pfnSetThreadDpi) {
        pfnSetThreadDpi(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    }

    const HRESULT coHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool comInitialized = (coHr == S_OK || coHr == S_FALSE);
    IUIAutomation* uia = nullptr;
    if (SUCCEEDED(coHr) || coHr == RPC_E_CHANGED_MODE) {
        CoCreateInstance(CLSID_CUIAutomation, nullptr, CLSCTX_INPROC_SERVER,
                         IID_IUIAutomation, reinterpret_cast<void**>(&uia));
    }

    timeBeginPeriod(1);

    HMODULE hModule = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&LowLevelMouseProc), &hModule);

    if (hModule) {
        mouseHook_ = SetWindowsHookEx(WH_MOUSE_LL, LowLevelMouseProc, hModule, 0);
        keyboardHook_ = SetWindowsHookEx(WH_KEYBOARD_LL, LowLevelKeyboardProc, hModule, 0);
    }
    mouseHookActive_.store(mouseHook_ != nullptr, std::memory_order_release);

    constexpr uint32_t sampleIntervalMs = 1000 / DEFAULT_SAMPLE_RATE_HZ;
    auto nextTick = std::chrono::steady_clock::now() + std::chrono::milliseconds(sampleIntervalMs);

    bool wasLDown = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
    bool wasRDown = (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0;
    bool wasMDown = (GetAsyncKeyState(VK_MBUTTON) & 0x8000) != 0;

    MSG msg{};
    while (isRunning_.load(std::memory_order_acquire)) {
        while (PeekMessage(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                break;
            }
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }

        if (!isRunning_.load(std::memory_order_acquire)) {
            break;
        }

        if (!isPaused_.load(std::memory_order_acquire)) {
            const uint64_t nowNs = os_gettime_ns();
            UpdateTrackedWindowGeometry(nowNs);
            const bool typingSignal = pendingTypingEvent_.exchange(false, std::memory_order_acq_rel);
            const uint64_t lastKeyNs = lastKeyEventNs_.load(std::memory_order_acquire);
            const bool recentTyping = typingSignal || (lastKeyNs > 0 && nowNs > lastKeyNs && (nowNs - lastKeyNs) <= 180'000'000ULL);

            if (recentTyping) {
                float dummyX = 0.5f, dummyY = 0.5f;
                QueryFocusedCaretNormalized(uia, dummyX, dummyY, nowNs);
            }

            InteractionType interaction = typingSignal ? InteractionType::Typing : InteractionType::Move;

            if (!mouseHookActive_.load(std::memory_order_acquire)) {
                const bool isLDown = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
                const bool isRDown = (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0;
                const bool isMDown = (GetAsyncKeyState(VK_MBUTTON) & 0x8000) != 0;

                if (isLDown && !wasLDown) {
                    interaction = InteractionType::Click;
                } else if (!isLDown && wasLDown) {
                    interaction = InteractionType::MouseUp;
                } else if (isRDown && !wasRDown) {
                    interaction = InteractionType::RightClick;
                } else if (!isRDown && wasRDown) {
                    interaction = InteractionType::MouseUp;
                } else if (isMDown && !wasMDown) {
                    interaction = InteractionType::MiddleClick;
                } else if (!isMDown && wasMDown) {
                    interaction = InteractionType::MouseUp;
                }

                wasLDown = isLDown;
                wasRDown = isRDown;
                wasMDown = isMDown;
            } else {
                const uint8_t mask = hookButtonMask_.load(std::memory_order_acquire);
                wasLDown = (mask & 0x01) != 0;
                wasRDown = (mask & 0x02) != 0;
                wasMDown = (mask & 0x04) != 0;
            }

            SamplePositionAndState(interaction, 0, 0, false, recentTyping);
        }

        const auto now = std::chrono::steady_clock::now();
        if (now < nextTick) {
            std::this_thread::sleep_until(nextTick);
        }
        nextTick += std::chrono::milliseconds(sampleIntervalMs);

        if (std::chrono::steady_clock::now() > nextTick + std::chrono::milliseconds(sampleIntervalMs)) {
            nextTick = std::chrono::steady_clock::now() + std::chrono::milliseconds(sampleIntervalMs);
        }
    }

    if (keyboardHook_) {
        UnhookWindowsHookEx(keyboardHook_);
        keyboardHook_ = nullptr;
    }
    if (mouseHook_) {
        UnhookWindowsHookEx(mouseHook_);
        mouseHook_ = nullptr;
    }
    mouseHookActive_.store(false, std::memory_order_release);

    if (uia) {
        uia->Release();
        uia = nullptr;
    }
    if (comInitialized) {
        CoUninitialize();
    }

    timeEndPeriod(1);
    workerThreadId_.store(0, std::memory_order_release);
}

void TelemetryWorker::FlushJsonToFile() {
    std::lock_guard<std::mutex> lock(bufferMutex_);
    if (samples_.empty()) {
        return;
    }

    std::string targetPath = videoOutputPath_;
    if (targetPath.empty()) {
        try {
            const char* userProfile = std::getenv("USERPROFILE");
            if (userProfile) {
                std::filesystem::path videosDir = std::filesystem::path(userProfile) / "Videos";
                if (std::filesystem::exists(videosDir)) {
                    std::filesystem::path newestFile;
                    std::filesystem::file_time_type newestTime{};
                    for (const auto& entry : std::filesystem::directory_iterator(videosDir)) {
                        if (entry.is_regular_file()) {
                            auto ext = entry.path().extension().string();
                            for (auto& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                            if (ext == ".mkv" || ext == ".mp4" || ext == ".mov" || ext == ".flv" || ext == ".ts") {
                                auto lastTime = entry.last_write_time();
                                if (newestFile.empty() || lastTime > newestTime) {
                                    newestTime = lastTime;
                                    newestFile = entry.path();
                                }
                            }
                        }
                    }
                    if (!newestFile.empty()) {
                        targetPath = newestFile.string();
                    } else {
                        targetPath = (videosDir / "recording.mkv").string();
                    }
                }
            }
        } catch (...) {
        }
    }

    if (targetPath.empty()) {
        targetPath = "recording.mkv";
    }

    const std::string jsonPath = targetPath + ".cursor.json";
    std::ofstream out(jsonPath, std::ios::out | std::ios::trunc);
    if (!out.is_open()) {
        return;
    }

    auto escapeJson = [](const std::string& s) -> std::string {
        std::string res;
        res.reserve(s.size() + 8);
        for (char c : s) {
            if (c == '\\') res += "\\\\";
            else if (c == '"') res += "\\\"";
            else if (c == '\n') res += "\\n";
            else if (c == '\r') res += "\\r";
            else if (c == '\t') res += "\\t";
            else res.push_back(c);
        }
        return res;
    };

    out << "{\n  \"version\": " << TELEMETRY_SCHEMA_VERSION << ",\n"
        << "  \"canvas\": {\"sourceWidth\":" << canvas_.sourceWidth
        << ",\"sourceHeight\":" << canvas_.sourceHeight
        << ",\"sourceX\":" << canvas_.sourceX
        << ",\"sourceY\":" << canvas_.sourceY
        << ",\"outputWidth\":" << canvas_.outputWidth
        << ",\"outputHeight\":" << canvas_.outputHeight << "},\n";

    if (webcamMeta_.mode != WebcamMode::None) {
        out << "  \"webcam\": {"
            << "\"mode\":\"" << ToString(webcamMeta_.mode) << "\","
            << "\"file\":\"" << escapeJson(webcamMeta_.fileName) << "\","
            << "\"sourceName\":\"" << escapeJson(webcamMeta_.sourceName) << "\","
            << "\"timeOffsetMs\":" << webcamMeta_.timeOffsetMs << ","
            << "\"width\":" << webcamMeta_.width << ","
            << "\"height\":" << webcamMeta_.height << ","
            << "\"fps\":" << webcamMeta_.fps;
        if (webcamMeta_.hasCanvasRect) {
            out << ",\"canvasRect\":{\"x\":" << webcamMeta_.canvasRect.x
                << ",\"y\":" << webcamMeta_.canvasRect.y
                << ",\"width\":" << webcamMeta_.canvasRect.width
                << ",\"height\":" << webcamMeta_.canvasRect.height << "}";
        }
        if (webcamMeta_.hasScreenRect) {
            out << ",\"screenRect\":{\"x\":" << webcamMeta_.screenRect.x
                << ",\"y\":" << webcamMeta_.screenRect.y
                << ",\"width\":" << webcamMeta_.screenRect.width
                << ",\"height\":" << webcamMeta_.screenRect.height << "}";
        }
        out << "},\n";
    }

    out << "  \"samples\": [\n";

    for (size_t i = 0; i < samples_.size(); ++i) {
        const auto& s = samples_[i];
        out << "    {"
            << "\"timeMs\":" << s.timeMs << ","
            << "\"cx\":" << std::fixed << std::setprecision(4) << s.cx << ","
            << "\"cy\":" << std::fixed << std::setprecision(4) << s.cy << ","
            << "\"interactionType\":\"" << ToString(s.interaction) << "\","
            << "\"cursorType\":\"" << ToString(s.cursorType) << "\"";

        if (s.interaction == InteractionType::Scroll) {
            const int32_t dy = (s.scrollDelta != 0) ? s.scrollDelta : s.scrollDeltaX;
            out << ",\"isScrolling\":true,\"scrollDelta\":" << s.scrollDelta
                << ",\"deltaY\":" << dy;
            if (s.scrollDeltaX != 0) {
                out << ",\"deltaX\":" << s.scrollDeltaX;
            }
        }

        if (s.isTyping) {
            out << ",\"isTyping\":true";
            if (s.hasTypingPos) {
                out << ",\"typingX\":" << std::fixed << std::setprecision(4) << s.typingX
                    << ",\"typingY\":" << std::fixed << std::setprecision(4) << s.typingY;
            }
        }

        out << "}";

        if (i + 1 < samples_.size()) {
            out << ",";
        }
        out << "\n";
    }

    out << "  ]\n}\n";
    out.close();

    // Emit Recordly-compatible .recordly-session.json when Separate Webcam file was recorded
    if (webcamMeta_.mode == WebcamMode::Separate && !webcamMeta_.fileName.empty()) {
        try {
            std::filesystem::path p(targetPath);
            const std::filesystem::path sessPath = p.parent_path() / (p.stem().string() + ".recordly-session.json");
            const std::filesystem::path wbFull = p.parent_path() / webcamMeta_.fileName;
            std::ofstream sout(sessPath, std::ios::out | std::ios::trunc);
            if (sout.is_open()) {
                sout << "{\n"
                     << "  \"version\": 1,\n"
                     << "  \"screenVideoPath\": \"" << escapeJson(targetPath) << "\",\n"
                     << "  \"webcamVideoPath\": \"" << escapeJson(wbFull.string()) << "\",\n"
                     << "  \"webcamTimeOffsetMs\": " << webcamMeta_.timeOffsetMs << "\n"
                     << "}\n";
                sout.close();
            }
        } catch (...) {}
    }
}

} // namespace tracemotion
