#pragma once

#include "telemetry_common.hpp"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>

namespace tracemotion {

struct CaptureRect {
    int32_t x{0};
    int32_t y{0};
    uint32_t width{0};
    uint32_t height{0};
};

struct SceneItemTransform {
    float posX{0.0f};
    float posY{0.0f};
    float scaleX{1.0f};
    float scaleY{1.0f};
    uint32_t alignment{5}; // Default OBS_ALIGN_TOP | OBS_ALIGN_LEFT
    int boundsType{0};     // 0=NONE, 1=STRETCH, 2=SCALE_INNER, 3=SCALE_OUTER, 4=TO_WIDTH, 5=TO_HEIGHT, 6=MAX_ONLY
    float boundsX{0.0f};
    float boundsY{0.0f};
    uint32_t boundsAlignment{0}; // 0=OBS_ALIGN_CENTER
    int cropLeft{0};
    int cropTop{0};
    int cropRight{0};
    int cropBottom{0};
};

struct TrackedWindowConfig {
    uintptr_t hwnd{0};
    bool clientArea{false};
    uint32_t canvasBaseWidth{0};
    uint32_t canvasBaseHeight{0};
    SceneItemTransform itemTransform{};
    uint32_t sourceWidthHint{0};
    uint32_t sourceHeightHint{0};
};

struct ObsWindowTargetParts {
    std::string title;
    std::string windowClass;
    std::string exeName;
};

inline std::string DecodeObsEscapedField(std::string_view input) {
    std::string out;
    out.reserve(input.size());
    for (size_t i = 0; i < input.size(); ++i) {
        if (input[i] == '#' && i + 2 < input.size()) {
            const auto hexVal = [](char c) -> int {
                if (c >= '0' && c <= '9') return c - '0';
                if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
                if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
                return -1;
            };
            const int hi = hexVal(input[i + 1]);
            const int lo = hexVal(input[i + 2]);
            if (hi >= 0 && lo >= 0) {
                out.push_back(static_cast<char>((hi << 4) | lo));
                i += 2;
                continue;
            }
        }
        out.push_back(input[i]);
    }
    return out;
}

inline ObsWindowTargetParts ParseObsWindowSetting(std::string_view encoded) {
    ObsWindowTargetParts parts{};
    const size_t p1 = encoded.find(':');
    if (p1 == std::string_view::npos) {
        parts.title = DecodeObsEscapedField(encoded);
        return parts;
    }
    const size_t p2 = encoded.find(':', p1 + 1);
    parts.title = DecodeObsEscapedField(encoded.substr(0, p1));
    if (p2 == std::string_view::npos) {
        parts.windowClass = DecodeObsEscapedField(encoded.substr(p1 + 1));
    } else {
        parts.windowClass = DecodeObsEscapedField(encoded.substr(p1 + 1, p2 - p1 - 1));
        parts.exeName = DecodeObsEscapedField(encoded.substr(p2 + 1));
    }
    return parts;
}

inline bool CaseInsensitiveContains(std::string_view haystack, std::string_view needle) {
    if (needle.empty()) return false;
    if (haystack.size() < needle.size()) return false;
    for (size_t i = 0; i <= haystack.size() - needle.size(); ++i) {
        bool match = true;
        for (size_t j = 0; j < needle.size(); ++j) {
            const unsigned char a = static_cast<unsigned char>(haystack[i + j]);
            const unsigned char b = static_cast<unsigned char>(needle[j]);
            if (std::tolower(a) != std::tolower(b)) {
                match = false;
                break;
            }
        }
        if (match) return true;
    }
    return false;
}

inline float AlignOffset(float containerSpan, float contentSpan, uint32_t alignMask, uint32_t negFlag, uint32_t posFlag) {
    if ((alignMask & negFlag) != 0) return 0.0f;
    if ((alignMask & posFlag) != 0) return containerSpan - contentSpan;
    return (containerSpan - contentSpan) * 0.5f;
}

inline void ComputeItemCanvasPlacement(
    float effectiveW,
    float effectiveH,
    const SceneItemTransform& xf,
    float& outX,
    float& outY,
    float& outW,
    float& outH
) {
    constexpr uint32_t kAlignLeft = (1u << 0);
    constexpr uint32_t kAlignRight = (1u << 1);
    constexpr uint32_t kAlignTop = (1u << 2);
    constexpr uint32_t kAlignBottom = (1u << 3);

    float renderedW = effectiveW * std::abs(xf.scaleX);
    float renderedH = effectiveH * std::abs(xf.scaleY);

    if (xf.boundsType != 0 && xf.boundsX > 1.0f && xf.boundsY > 1.0f && effectiveW > 0.0f && effectiveH > 0.0f) {
        const float boxW = xf.boundsX;
        const float boxH = xf.boundsY;
        const float boxX = xf.posX - ((xf.alignment & kAlignLeft) ? 0.0f : ((xf.alignment & kAlignRight) ? boxW : (boxW * 0.5f)));
        const float boxY = xf.posY - ((xf.alignment & kAlignTop) ? 0.0f : ((xf.alignment & kAlignBottom) ? boxH : (boxH * 0.5f)));

        switch (xf.boundsType) {
            case 1: // OBS_BOUNDS_STRETCH
                renderedW = boxW;
                renderedH = boxH;
                break;
            case 2: { // OBS_BOUNDS_SCALE_INNER
                const float s = std::min(boxW / effectiveW, boxH / effectiveH);
                renderedW = effectiveW * s;
                renderedH = effectiveH * s;
                break;
            }
            case 3: { // OBS_BOUNDS_SCALE_OUTER
                const float s = std::max(boxW / effectiveW, boxH / effectiveH);
                renderedW = effectiveW * s;
                renderedH = effectiveH * s;
                break;
            }
            case 4: { // OBS_BOUNDS_SCALE_TO_WIDTH
                const float s = boxW / effectiveW;
                renderedW = effectiveW * s;
                renderedH = effectiveH * s;
                break;
            }
            case 5: { // OBS_BOUNDS_SCALE_TO_HEIGHT
                const float s = boxH / effectiveH;
                renderedW = effectiveW * s;
                renderedH = effectiveH * s;
                break;
            }
            case 6: { // OBS_BOUNDS_MAX_ONLY
                const float s = std::min({1.0f, boxW / effectiveW, boxH / effectiveH});
                renderedW = effectiveW * s;
                renderedH = effectiveH * s;
                break;
            }
            default:
                break;
        }

        outX = boxX + AlignOffset(boxW, renderedW, xf.boundsAlignment, kAlignLeft, kAlignRight);
        outY = boxY + AlignOffset(boxH, renderedH, xf.boundsAlignment, kAlignTop, kAlignBottom);
        outW = renderedW;
        outH = renderedH;
        return;
    }

    if (renderedW < 1.0f) renderedW = effectiveW;
    if (renderedH < 1.0f) renderedH = effectiveH;

    outX = xf.posX - ((xf.alignment & kAlignLeft) ? 0.0f : ((xf.alignment & kAlignRight) ? renderedW : (renderedW * 0.5f)));
    outY = xf.posY - ((xf.alignment & kAlignTop) ? 0.0f : ((xf.alignment & kAlignBottom) ? renderedH : (renderedH * 0.5f)));
    outW = renderedW;
    outH = renderedH;
}

inline DisplayCanvasGeometry ComputeCanvasMappingFromCaptureItem(
    const CaptureRect& desktopRect,
    const SceneItemTransform& xf,
    uint32_t canvasBaseW,
    uint32_t canvasBaseH,
    uint32_t outputW,
    uint32_t outputH
) {
    DisplayCanvasGeometry out{};
    out.outputWidth = (outputW > 0) ? outputW : ((canvasBaseW > 0) ? canvasBaseW : 1920);
    out.outputHeight = (outputH > 0) ? outputH : ((canvasBaseH > 0) ? canvasBaseH : 1080);

    const uint32_t safeBaseW = (canvasBaseW > 0) ? canvasBaseW : 1920;
    const uint32_t safeBaseH = (canvasBaseH > 0) ? canvasBaseH : 1080;

    if (desktopRect.width == 0 || desktopRect.height == 0) {
        out.sourceWidth = safeBaseW;
        out.sourceHeight = safeBaseH;
        return out;
    }

    const int cropL = std::max(0, xf.cropLeft);
    const int cropT = std::max(0, xf.cropTop);
    const int cropR = std::max(0, xf.cropRight);
    const int cropB = std::max(0, xf.cropBottom);

    const int rawW = static_cast<int>(desktopRect.width);
    const int rawH = static_cast<int>(desktopRect.height);
    const float effectiveW = static_cast<float>(std::max(1, rawW - cropL - cropR));
    const float effectiveH = static_cast<float>(std::max(1, rawH - cropT - cropB));

    float itemX = 0.0f, itemY = 0.0f, itemW = effectiveW, itemH = effectiveH;
    ComputeItemCanvasPlacement(effectiveW, effectiveH, xf, itemX, itemY, itemW, itemH);

    const float scaleX = std::max(0.01f, itemW / effectiveW);
    const float scaleY = std::max(0.01f, itemH / effectiveH);

    const float croppedDesktopX = static_cast<float>(desktopRect.x + cropL);
    const float croppedDesktopY = static_cast<float>(desktopRect.y + cropT);

    out.sourceX = static_cast<int32_t>(std::llround(croppedDesktopX - (itemX / scaleX)));
    out.sourceY = static_cast<int32_t>(std::llround(croppedDesktopY - (itemY / scaleY)));
    out.sourceWidth = static_cast<uint32_t>(std::max<long long>(1LL, std::llround(static_cast<double>(safeBaseW) / scaleX)));
    out.sourceHeight = static_cast<uint32_t>(std::max<long long>(1LL, std::llround(static_cast<double>(safeBaseH) / scaleY)));
    return out;
}

#ifdef _WIN32
inline bool TryQueryWindowCaptureRect(
    HWND hwnd,
    bool clientArea,
    uint32_t hintW,
    uint32_t hintH,
    CaptureRect& outRect
) {
    if (!hwnd || !IsWindow(hwnd) || !IsWindowVisible(hwnd) || IsIconic(hwnd)) {
        return false;
    }

    RECT clientRc{};
    CaptureRect clientCap{};
    bool hasClient = false;
    if (GetClientRect(hwnd, &clientRc)) {
        POINT tl{clientRc.left, clientRc.top};
        if (ClientToScreen(hwnd, &tl)) {
            const int cw = clientRc.right - clientRc.left;
            const int ch = clientRc.bottom - clientRc.top;
            if (cw > 0 && ch > 0) {
                clientCap.x = static_cast<int32_t>(tl.x);
                clientCap.y = static_cast<int32_t>(tl.y);
                clientCap.width = static_cast<uint32_t>(cw);
                clientCap.height = static_cast<uint32_t>(ch);
                hasClient = true;
            }
        }
    }

    if (clientArea && hasClient) {
        outRect = clientCap;
        return true;
    }

    RECT frameRc{};
    bool hasFrame = false;
    typedef HRESULT (WINAPI *PFN_DwmGetWindowAttribute)(HWND, DWORD, PVOID, DWORD);
    static PFN_DwmGetWindowAttribute pfnDwmGetWindowAttribute = []() -> PFN_DwmGetWindowAttribute {
        HMODULE hDwm = LoadLibraryW(L"dwmapi.dll");
        return hDwm ? reinterpret_cast<PFN_DwmGetWindowAttribute>(GetProcAddress(hDwm, "DwmGetWindowAttribute")) : nullptr;
    }();
    constexpr DWORD kDwmwaExtendedFrameBounds = 9;
    if (pfnDwmGetWindowAttribute &&
        SUCCEEDED(pfnDwmGetWindowAttribute(hwnd, kDwmwaExtendedFrameBounds, &frameRc, sizeof(frameRc)))) {
        if ((frameRc.right - frameRc.left) > 0 && (frameRc.bottom - frameRc.top) > 0) {
            hasFrame = true;
        }
    }
    if (!hasFrame && GetWindowRect(hwnd, &frameRc)) {
        if ((frameRc.right - frameRc.left) > 0 && (frameRc.bottom - frameRc.top) > 0) {
            hasFrame = true;
        }
    }

    CaptureRect frameCap{};
    if (hasFrame) {
        frameCap.x = static_cast<int32_t>(frameRc.left);
        frameCap.y = static_cast<int32_t>(frameRc.top);
        frameCap.width = static_cast<uint32_t>(frameRc.right - frameRc.left);
        frameCap.height = static_cast<uint32_t>(frameRc.bottom - frameRc.top);
    }

    if (hintW > 0 && hintH > 0 && hasClient) {
        const bool clientMatches =
            std::abs(static_cast<int>(clientCap.width) - static_cast<int>(hintW)) <= 4 &&
            std::abs(static_cast<int>(clientCap.height) - static_cast<int>(hintH)) <= 4;
        const bool frameMatches = hasFrame &&
            std::abs(static_cast<int>(frameCap.width) - static_cast<int>(hintW)) <= 4 &&
            std::abs(static_cast<int>(frameCap.height) - static_cast<int>(hintH)) <= 4;
        if (clientMatches && !frameMatches) {
            outRect = clientCap;
            return true;
        }
    }

    if (hasFrame) {
        outRect = frameCap;
        return true;
    }
    if (hasClient) {
        outRect = clientCap;
        return true;
    }
    return false;
}
#endif

} // namespace tracemotion
