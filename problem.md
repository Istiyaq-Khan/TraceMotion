# TraceMotion Known Problems & Engineering Audit (`problem.md`)

This document tracks every defect, UX gap, and architectural limitation identified from a full line-by-line audit of the TraceMotion codebase (`obs-telemetry-recorder/`, `after-effects-importer/`, `scripts/`, tests, and CI/build workflows). Contributors can check this file via [CONTRIBUTING.md](CONTRIBUTING.md) to pick up open items or understand past fixes.

**Status Legend:**
- `[FIXED]` — Verified fix implemented and covered by automated tests.
- `[IN PROGRESS]` — Currently being fixed in the active sprint.
- `[OPEN]` — Remaining enhancement or edge case ready for community contribution.

---

## 1. OBS Telemetry Recorder (`obs-telemetry-recorder/`)

### P1.1 `[FIXED]` Missing Scroll Wheel Capture (`WM_MOUSEWHEEL` / `WM_MOUSEHWHEEL`)
- **Files:** `obs-telemetry-recorder/include/telemetry_common.hpp` (lines 14–21, 70–76), `obs-telemetry-recorder/src/telemetry_worker.cpp` (lines 381–398, 605–619)
- **Root Cause:** `InteractionType` only defines `Move`, `Click`, `DoubleClick`, `RightClick`, `MiddleClick`, and `MouseUp`. `TelemetryWorker::OnLowLevelMouseHook()` ignores `WM_MOUSEWHEEL` and `WM_MOUSEHWHEEL` (`default: return;`), and `CursorSample` has no scroll delta fields.
- **Impact:** `.cursor.json` recordings produced by OBS contain zero scroll events, so After Effects' **Scroll 2x Speed-Up** and **Scroll Auto-Zoom (Smooth Recovery)** never activate.
- **Fix Direction:** Add `InteractionType::Scroll`, read signed wheel delta from `static_cast<int16_t>(HIWORD(info.mouseData))` on `WM_MOUSEWHEEL` / `WM_MOUSEHWHEEL`, and serialize `isScrolling`, `scrollDelta`, `deltaY` (and `deltaX` for horizontal wheel) in `.cursor.json`.

### P1.2 `[FIXED]` Missing Privacy-Safe Typing Activity & Caret Follow Coordinates
- **Files:** `obs-telemetry-recorder/include/telemetry_common.hpp`, `obs-telemetry-recorder/include/telemetry_worker.hpp`, `obs-telemetry-recorder/src/telemetry_worker.cpp`
- **Root Cause:** No `WH_KEYBOARD_LL` hook or Windows text caret tracker exists. `.cursor.json` never emits `typing` events, `isTyping`, or caret coordinates (`typingX`, `typingY`).
- **Impact:** **Typing Auto-Zoom & Camera Follow** cannot tell when the user is actually typing or pan in the direction the user is typing because the mouse cursor remains stationary.
- **Fix Direction:** Add a `WH_KEYBOARD_LL` activity hook that ignores passive modifier keys and **never stores key codes or characters** (zero keylogging), plus a worker-thread caret tracker (`GetGUIThreadInfo` + `IUIAutomation` `TextPattern2` / `TextPattern` fallback, falling back to last text-click/focus bounds) emitting normalized `typingX`, `typingY` and `isTyping: true`.

### P1.3 `[FIXED]` Every Left Click Duplicated as `click` + `double-click` and Duplicate `mouseup`
- **Files:** `obs-telemetry-recorder/src/telemetry_worker.cpp` (lines 375–457, 482–525)
- **Root Cause:** `LowLevelMouseProc` (`WM_LBUTTONDOWN`) records `Click` and sets `lastLeftClickTimeMs_`. Approximately 16ms later, the 60 Hz `WorkerLoop` polls `GetAsyncKeyState(VK_LBUTTON)`, sees `isLDown && !wasLDown`, and calls `SamplePositionAndState(Click)` a second time—which triggers `timeMs - lastLeftClickTimeMs_ <= 350` and emits a false `double-click`. Button releases similarly emit two `mouseup` entries, and `Move` dedup fails at matching `timeMs`.
- **Impact:** Observed in real telemetry (`click: 21, double-click: 21, mouseup: 42`): every click spawns overlapping double-ripples and double click-bounce animations in After Effects.
- **Fix Direction:** Synchronize an atomic button mask (`hookButtonMask_`) updated by `WH_MOUSE_LL` so `WorkerLoop` only falls back to `GetAsyncKeyState` if the hook is inactive, and prevent same-millisecond `Move` duplicates over button events.

### P1.4 `[FIXED]` GDI Cursor Bitmap Inspection Executed Inside `WH_MOUSE_LL` Callback
- **Files:** `obs-telemetry-recorder/src/telemetry_worker.cpp` (lines 271–299, 375–438)
- **Root Cause:** `OnLowLevelMouseHook` calls `SamplePositionAndState`, which calls `QueryCurrentCursorType()`, potentially running `GetIconInfo` + `GetBitmapBits` pixel scanning on a cache miss inside the low-level mouse hook callback.
- **Impact:** Risks hitting Windows' `LowLevelHooksTimeout` (~300ms), causing Windows to silently detach the mouse hook during heavy load.
- **Fix Direction:** In the hook callback, read only `lastKnownCursorType_` (or cache-hit fast path), delegating dynamic GDI cursor bitmap classification exclusively to the 60 Hz `WorkerLoop` thread.

### P1.5 `[FIXED]` Broken CMake Fallback Include Path & `std::tolower` Signed-Char UB
- **Files:** `obs-telemetry-recorder/CMakeLists.txt` (line 118), `obs-telemetry-recorder/src/telemetry_worker.cpp` (line 565)
- **Root Cause:** `CMakeLists.txt` standalone fallback points to `${CMAKE_CURRENT_SOURCE_DIR}/../../deps/obs/include` (two directories too high) instead of `${CMAKE_CURRENT_SOURCE_DIR}/deps/obs/include`. `telemetry_worker.cpp` passes `char` directly to `tolower(c)` without casting to `unsigned char`.
- **Fix Direction:** Fix the CMake include path and cast `static_cast<unsigned char>(c)`.

### P1.6 `[FIXED]` Multi-Monitor & Window Capture Source Crop Offset (`sourceX`, `sourceY`) Hardcoded to `0`
- **Files:** `obs-telemetry-recorder/src/main.cpp`, `obs-telemetry-recorder/include/telemetry_geometry.hpp`, `obs-telemetry-recorder/include/telemetry_worker.hpp`, `obs-telemetry-recorder/src/telemetry_worker.cpp`
- **Root Cause:** `main.cpp` only queried `obs_get_video_info` for canvas width/height, leaving `canvas.sourceX = 0` and `canvas.sourceY = 0`.
- **Impact:** Recording a secondary monitor or cropped Window Capture source clamped normalized cursor coordinates `[0, 1]` to the primary monitor's `(0, 0)` origin rather than the captured source rectangle.
- **Fix Applied:** Enumerated active scene sources via `obs_frontend_get_current_scene()` / `obs_scene_enum_items()` (including groups), resolved Win32 monitor bounds (`EnumDisplayMonitors` / `GetMonitorInfoW` / `EnumDisplayDevicesW` using `monitor_id` / `monitor` / resolution) and Window/Game Capture `HWND` rects (`ParseObsWindowSetting`, `EnumWindows`, `DwmGetWindowAttribute` / `GetClientRect`), applied scene-item crop & transform mapping onto the canvas, and added live tracked-window rect updates while recording.

---

## 2. After Effects Importer & Rig (`after-effects-importer/TraceMotionImporter.jsx`)

### P2.1 `[FIXED]` Four Typing & Scroll Automation Checkboxes Appear Ignored / Unreliable
- **Files:** `after-effects-importer/TraceMotionImporter.jsx` (lines 686–1026, 1081–1297, 1302–1430, 1758–1795, 1905–1983)
- **Root Causes:**
  1. **Index-limited text-click lookahead (`line 917`):** `for (var near = ...; near < Math.min(rawSamples.length, c + 8); near++)` only looks ~100ms ahead at 60Hz (+ duplicate samples), missing text fields where `cursorType` changes from `pointer`/`arrow` to `text` 150–500ms after click (e.g., missing a 22.6s typing session in real telemetry).
  2. **No stationary I-beam dwell fallback:** Typing without a nearby preceding `text` click (e.g. Tab-focus or mouse already in field) is never detected when legacy `.cursor.json` files lack keyboard events.
  3. **Short scroll zoom dropped after 2x speed-up (`line 1322`):** A short scroll burst (`350ms`) compressed at 2x becomes `0.175s` in comp time and is discarded by `if (tEnd - tStart < 0.20) continue;`.
  4. **Scroll samples treated as base dwell (`line 1170`):** When `Scroll Auto-Zoom` is OFF (`enableScrollZoom === false`), stationary mouse scrolling still triggers false `base` dwell zoom clusters.
  5. **Scroll ignores pointer motion & `Follow` mode ignores scroll/caret (`lines 1392, 1905–1962`):** `continuous` ("Follow") mode ignores `enableScrollZoom` and uses stationary cursor position instead of `typingX`/`typingY`.
  6. **Time Remap end-keyframe overwrite (`line 1777`):** If a speedup segment reaches `duration`, `trProp.setValueAtTime(plannedCompDuration, duration - frameDurSec * 0.5)` overwrites the segment end keyframe.

### P2.2 `[FIXED]` Jerky / Multi-Step Camera Zoom ("Zoom -> Move -> Zoom Again") & Static Typing Camera
- **Files:** `after-effects-importer/TraceMotionImporter.jsx` (lines 1209–1255, 1302–1430, 1678–1700, 1905–1962)
- **Root Causes:**
  1. **Quadratic pan-vs-zoom curve (`line 1698`):** `progress = (z - 100.0) / maxZoomDeltaVal` creates a `z * (z - 100)` non-linear screen-space trajectory where the image zooms early and pans rapidly late ("first zoom, then move").
  2. **Extreme symmetric `84%` ease (`line 1360`):** `new KeyframeEase(0, 84.0)` on both ends stalls the first 35% of the transition and slams ~67% of the zoom/pan across the middle 20%.
  3. **`LINEAR` temporal reset (`line 1427`):** `pProp.setInterpolationTypeAtKey(pk, KeyframeInterpolationType.LINEAR)` called *after* `SafeProp.setTemporalEase()` erases temporal easing on `Camera Focus` pans.
  4. **Unnecessary 100% zoom-out bounce (`lines 1362–1411`):** Every cluster unconditionally returns to `100%` before the next cluster starts, even across short gaps (`< 1.5s`), creating a "zoom in -> zoom out -> move -> zoom in" bounce.
  5. **Merged base clusters drop later click targets (`lines 1209–1230`):** Merging clicks within `2500ms` collapses all positions to `bestCx, bestCy` instead of panning to subsequent clicks.
  6. **Short single-click rush:** `padMs = 500` yields a `1.0s` span compressed to `0.35s` zoom-in/out transitions.
  7. **Typing follow uses stale/frozen center (`lines 1381–1403`):** Needs smooth caret-trajectory following (`typingX`, `typingY`) starting from `points[0]` with proper Bezier pan easing.

### P2.3 `[FIXED]` Owner-Drawn Text Sinking to Bottom of Buttons & Preview Pills
- **Files:** `after-effects-importer/TraceMotionImporter.jsx` (lines 2501–2505, 2672–2682, 2704–2730)
- **Root Cause:** `g.measureString(text, font)` in Windows After Effects ScriptUI returns the full line-box height (~16–18px) where top leading occupies ~55% above cap height and the visual glyph center sits near `~0.70 * m[1]`. Using `Math.max(1/2, Math.round((h - m[1]) / 2))` places the text near the bottom edge of `Setup`, `Cursor`, `Frame`, `Preview: ...`, and `1.80x Auto` (confirmed pixel-by-pixel on Windows AE 2020 screenshot).
- **Fix Direction:** Add a platform-aware `drawCenteredText()` helper compensating for ScriptUI leading without downward `Math.max` clamping, and bump HUD pill height from `18px` to `20px`.

### P2.4 `[FIXED]` Body Controls Not Responsive at Intermediate Panel Widths (`240px`–`559px`)
- **Files:** `after-effects-importer/TraceMotionImporter.jsx` (lines 2745–3399)
- **Root Cause:** Only `previewCanvas`, `tabButtons`, and `bottomBar` buttons compute explicit `.bounds` from `innerW`. `bodyHost`, `scrollViewport`, `tabSetup`, `tabCursor`, and `tabFrame` were initialized with `[0, 0, 314, ...]` bounds and rely on `grp.layout.layout(true)` without propagating `targetW` to child `preferredSize.width` or equal-width tile/swatch/slider rows—leaving controls stuck around ~220px wide with large empty gaps on the right until the `>= 560px` two-column breakpoint triggers.
- **Fix Direction:** Implement deterministic width propagation in `layoutResponsive()` for every card, dropdown, slider, radio row, and button row inside `tabSetup`, `tabCursor`, and `tabFrame`.

### P2.5 `[FIXED]` Incomplete Preference Persistence & Reset Behavior + `Update` Feedback
- **Files:** `after-effects-importer/TraceMotionImporter.jsx` (lines 1474–1494, 2906–2913, 2967–2974, 3481–3526)
- **Root Cause:** `Motion Feel` radio buttons and `Fine-Tune Physics` checkboxes (`Auto States`, `Velocity Sway`, `Click Bounce`, `Motion Blur`) do not persist via `savePref`/`getBoolPref`. `btnReset.onClick` forgets to save reset values for 9 preferences. `btnUpdateRig` does not inform users when structural options (Time-Remap toggles, Cursor Pack, Zoom Mode, Wallpaper) require `Generate Rig`.

### P2.6 `[FIXED]` Unmapped Cursor States (`resize-nwse`, `resize-nesw`, `help`), Animated `.mp4` Wallpaper, & Vector SVG Toggle
- **Files:** `after-effects-importer/TraceMotionImporter.jsx` (`CURSOR_MANIFEST`, `RECORDLY_WALLPAPERS`, `resolveAssetFile`, `buildTraceMotionRig`, `buildUI`)
- **Fixes Applied:**
  - Mapped all 13 cursor states (`resize-nwse`, `resize-nesw`, `help` plus the original 10) across `tahoe`, `macos`, and `windows11`, aligning filenames and hotspot anchors (`altPng`/`altSvg`) to the actual bundled assets on disk.
  - Added `{ id: "wispysky", filename: "wispysky.mp4", isVideo: true }` to `RECORDLY_WALLPAPERS` with footage looping (`mainSource.loop`), muted audio, full-comp `outPoint`, and clean gradient fallback in the ScriptUI preview canvas.
  - Added `isSvgImportSupported()` (`AE 24.0+`) and the **Vector SVG Cursors (AE 2024+)** preference toggle (`preferVectorSvg` with automatic `.png` fallback + `collapseTransformation = true`).
  - Consolidated cursor/preview/wallpaper file discovery into shared relative `resolveAssetFile()` / `getAssetSearchRoots()` helpers and removed hardcoded developer workspace paths (`D:/all my code/...`).

---

## 3. Tests, Build Scripts & CI (`scripts/`, `after-effects-importer/test/`)

### P3.1 `[FIXED]` Outdated Option Keys & Stale Media Paths in AE Self-Test Runners
- **Files:** `after-effects-importer/test/Run_TraceMotion_SelfTest.jsx` (lines 72–115), `after-effects-importer/test/test_headless_runner.jsx` (lines 5, 24, 61–97)
- **Root Cause:** Both JSX test scripts pass legacy option names (`cursorScalePct`, `dynamicCursorStates`, `createClickBounce`, `clickEffect: "ripple"`, `backgroundPreset: "tahoe-dawn"`) that `buildTraceMotionRig()` no longer reads (`cursorScale`, `enableAutoStates`, `enableClickBounce`, `clickEffect: "#2563EB"`, `wallpaper`), check for `"TraceMotion_Background"` exact match (fails when a wallpaper image is named `"TraceMotion_Background [file.jpg]"`), and hardcode a missing `C:/Users/istiy/Videos/2026-11-03 18-25-30.mp4` path.

### P3.2 `[FIXED]` Insufficient Automated Test Coverage in Node.js Test Scripts
- **Files:** `scripts/test_es3_panel.js`, `scripts/test_build_rig.js`, `scripts/test_zoom_math.js`
- **Root Cause:** `test_es3_panel.js` only checks initial `Panel` execution without testing `layoutResponsive()` across narrow/medium/wide widths or checking control bounds and text centering. `test_build_rig.js` does not assert Time-Remap values, all 4 typing/scroll toggles ON/OFF, moving `typingX`/`typingY` camera follow, short scroll survival, or zoom smoothness invariants.
- **Fix Direction:** Expand all three Node.js test scripts so CI validates responsive layout bounds, 4-toggle behavior, caret follow, and straight-line zoom math on every push.

### P3.3 `[FIXED]` Portable Visual Studio Discovery in `obs-telemetry-recorder/build.bat` & `package_release.ps1`
- **Files:** `obs-telemetry-recorder/build.bat`, `obs-telemetry-recorder/build.ps1`, `scripts/package_release.ps1`
- **Fixes Applied:** Updated `build.bat` and `build.ps1` to dynamically discover any Visual Studio 2019/2022/2026 installation via `vswhere.exe` (falling back across standard installation roots and active `cl.exe` in `PATH`), select the newest complete MSVC toolset containing `cl.exe`, regenerate OBS `.lib` import libraries from `.def` files automatically, and updated `package_release.ps1` to run all 3 Node test scripts and rebuild `tracemotion-obs.dll` via `build.bat`.
