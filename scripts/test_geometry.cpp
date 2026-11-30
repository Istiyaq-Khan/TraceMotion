#include "../obs-telemetry-recorder/include/telemetry_geometry.hpp"

#include <cassert>
#include <cmath>
#include <iostream>

using namespace tracemotion;

static bool ApproxEq(float a, float b, float eps = 0.01f) {
    return std::fabs(a - b) <= eps;
}

static float NormX(const DisplayCanvasGeometry& g, float desktopX) {
    return (desktopX - static_cast<float>(g.sourceX)) / static_cast<float>(g.sourceWidth);
}

static float NormY(const DisplayCanvasGeometry& g, float desktopY) {
    return (desktopY - static_cast<float>(g.sourceY)) / static_cast<float>(g.sourceHeight);
}

int main() {
    // 1. OBS escaped window specification parsing
    const auto parts = ParseObsWindowSetting("Docs#3A Home #231:Chrome_WidgetWin_1:chrome.exe");
    assert(parts.title == "Docs: Home #1");
    assert(parts.windowClass == "Chrome_WidgetWin_1");
    assert(parts.exeName == "chrome.exe");

    // 2. Multi-monitor (left secondary monitor at negative x=-1920, y=0)
    CaptureRect leftMon{-1920, 0, 1920, 1080};
    SceneItemTransform fullItem{};
    fullItem.posX = 0.0f; fullItem.posY = 0.0f;
    fullItem.scaleX = 1.0f; fullItem.scaleY = 1.0f;
    fullItem.alignment = (1u << 2) | (1u << 0); // TOP | LEFT
    const auto gLeftMon = ComputeCanvasMappingFromCaptureItem(leftMon, fullItem, 1920, 1080, 1920, 1080);
    assert(gLeftMon.sourceX == -1920 && gLeftMon.sourceY == 0);
    assert(gLeftMon.sourceWidth == 1920 && gLeftMon.sourceHeight == 1080);
    assert(ApproxEq(NormX(gLeftMon, -960.0f), 0.5f));
    assert(ApproxEq(NormY(gLeftMon, 540.0f), 0.5f));

    // 3. Secondary monitor on right with scene-item crop + Stretch to canvas
    CaptureRect rightMon{1920, 0, 1920, 1080};
    SceneItemTransform croppedStretch{};
    croppedStretch.cropLeft = 160;
    croppedStretch.cropTop = 90;
    croppedStretch.cropRight = 160;
    croppedStretch.cropBottom = 90;
    croppedStretch.boundsType = 1; // OBS_BOUNDS_STRETCH
    croppedStretch.boundsX = 1920.0f;
    croppedStretch.boundsY = 1080.0f;
    croppedStretch.alignment = (1u << 2) | (1u << 0);
    const auto gCropped = ComputeCanvasMappingFromCaptureItem(rightMon, croppedStretch, 1920, 1080, 1920, 1080);
    assert(gCropped.sourceX == 2080 && gCropped.sourceY == 90);
    assert(gCropped.sourceWidth == 1600 && gCropped.sourceHeight == 900);
    assert(ApproxEq(NormX(gCropped, 2080.0f), 0.0f));
    assert(ApproxEq(NormX(gCropped, 3680.0f), 1.0f));
    assert(ApproxEq(NormY(gCropped, 540.0f), 0.5f));

    // 4. Window capture fitted cleanly inside 1920x1080 canvas via SCALE_INNER (centered)
    CaptureRect winRect{300, 150, 800, 1000};
    SceneItemTransform fittedWin{};
    fittedWin.posX = 960.0f;
    fittedWin.posY = 540.0f;
    fittedWin.alignment = 0; // CENTER
    fittedWin.boundsType = 2; // OBS_BOUNDS_SCALE_INNER
    fittedWin.boundsX = 1920.0f;
    fittedWin.boundsY = 1080.0f;
    fittedWin.boundsAlignment = 0; // CENTER
    const auto gWinFit = ComputeCanvasMappingFromCaptureItem(winRect, fittedWin, 1920, 1080, 1920, 1080);
    // Rendered height is 1080 (scale = 1.08), rendered width = 864 centered at x=[528..1392] -> [0.275..0.725]
    assert(ApproxEq(NormX(gWinFit, 300.0f), 528.0f / 1920.0f));
    assert(ApproxEq(NormX(gWinFit, 1100.0f), 1392.0f / 1920.0f));
    assert(ApproxEq(NormY(gWinFit, 150.0f), 0.0f));
    assert(ApproxEq(NormY(gWinFit, 1150.0f), 1.0f));

    std::cout << "OBS Multi-Monitor, Crop & Window Capture geometry tests passed cleanly!" << std::endl;
    return 0;
}
