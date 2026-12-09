#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace tracemotion {

constexpr uint32_t TELEMETRY_SCHEMA_VERSION = 2;
constexpr uint32_t DEFAULT_SAMPLE_RATE_HZ = 60;
constexpr uint32_t DOUBLE_CLICK_TIME_THRESHOLD_MS = 350;
constexpr float DOUBLE_CLICK_DISTANCE_THRESHOLD = 0.04f; // Normalized screen coordinates

enum class InteractionType : uint8_t {
    Move = 0,
    Click = 1,
    DoubleClick = 2,
    RightClick = 3,
    MiddleClick = 4,
    MouseUp = 5,
    Scroll = 6,
    Typing = 7
};

inline constexpr std::string_view ToString(InteractionType type) noexcept {
    switch (type) {
        case InteractionType::Move: return "move";
        case InteractionType::Click: return "click";
        case InteractionType::DoubleClick: return "double-click";
        case InteractionType::RightClick: return "right-click";
        case InteractionType::MiddleClick: return "middle-click";
        case InteractionType::MouseUp: return "mouseup";
        case InteractionType::Scroll: return "scroll";
        case InteractionType::Typing: return "typing";
        default: return "move";
    }
}

enum class CursorVisualType : uint8_t {
    Arrow = 0,
    Text = 1,
    Pointer = 2,
    Crosshair = 3,
    OpenHand = 4,
    ClosedHand = 5,
    ResizeEW = 6,
    ResizeNS = 7,
    ResizeNWSE = 8,
    ResizeNESW = 9,
    NotAllowed = 10,
    Wait = 11,
    Help = 12
};

inline constexpr std::string_view ToString(CursorVisualType type) noexcept {
    switch (type) {
        case CursorVisualType::Arrow: return "arrow";
        case CursorVisualType::Text: return "text";
        case CursorVisualType::Pointer: return "pointer";
        case CursorVisualType::Crosshair: return "crosshair";
        case CursorVisualType::OpenHand: return "open-hand";
        case CursorVisualType::ClosedHand: return "closed-hand";
        case CursorVisualType::ResizeEW: return "resize-ew";
        case CursorVisualType::ResizeNS: return "resize-ns";
        case CursorVisualType::ResizeNWSE: return "resize-nwse";
        case CursorVisualType::ResizeNESW: return "resize-nesw";
        case CursorVisualType::NotAllowed: return "not-allowed";
        case CursorVisualType::Wait: return "wait";
        case CursorVisualType::Help: return "help";
        default: return "arrow";
    }
}

struct CursorSample {
    uint32_t timeMs{0};
    float cx{0.5f};
    float cy{0.5f};
    InteractionType interaction{InteractionType::Move};
    CursorVisualType cursorType{CursorVisualType::Arrow};
    int32_t scrollDelta{0};
    int32_t scrollDeltaX{0};
    bool isTyping{false};
    bool hasTypingPos{false};
    float typingX{0.5f};
    float typingY{0.5f};
};

struct DisplayCanvasGeometry {
    uint32_t outputWidth{1920};
    uint32_t outputHeight{1080};
    int32_t sourceX{0};
    int32_t sourceY{0};
    uint32_t sourceWidth{1920};
    uint32_t sourceHeight{1080};
};

enum class WebcamMode : uint8_t {
    None = 0,
    Separate = 1,
    CoupledCanvas = 2
};

inline constexpr std::string_view ToString(WebcamMode mode) noexcept {
    switch (mode) {
        case WebcamMode::Separate: return "separate";
        case WebcamMode::CoupledCanvas: return "coupled-canvas";
        default: return "none";
    }
}

struct CanvasRectPx {
    int32_t x{0};
    int32_t y{0};
    uint32_t width{0};
    uint32_t height{0};
};

struct WebcamTelemetryMetadata {
    WebcamMode mode{WebcamMode::None};
    std::string fileName;
    std::string sourceName;
    int64_t timeOffsetMs{0};
    uint32_t width{0};
    uint32_t height{0};
    uint32_t fps{30};
    bool hasCanvasRect{false};
    CanvasRectPx canvasRect{};
    bool hasScreenRect{false};
    CanvasRectPx screenRect{};
};

} // namespace tracemotion
