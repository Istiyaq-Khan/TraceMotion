# Contributing to TraceMotion

Thank you for helping improve **TraceMotion**! Whether you are fixing a bug, improving camera physics, or expanding OBS telemetry capture, this guide covers everything you need to get started.

---

## Current Known Problems & Bug Tracker

Before picking up an issue or opening a pull request, please review **[problem.md](problem.md)** — our live engineering audit of known bugs, root causes, exact file/line references, and open contributor tasks across the OBS C++ plugin, After Effects importer, and test suite.

---

## Repository Architecture

1. **`obs-telemetry-recorder/` (C++20 Native OBS Studio Plugin — Windows x64)**
   - Hooks into OBS Studio's recording lifecycle (`src/main.cpp`), captures 60 Hz cursor telemetry (`src/telemetry_worker.cpp`, `include/telemetry_common.hpp`, `include/telemetry_worker.hpp`), detects Coupled/Dual-Canvas OBS webcam sources, and supports opt-in Media Foundation H.264 Separate Webcam recording (`src/webcam_recorder.cpp`, `include/webcam_recorder.hpp`) writing `<video>.cursor.json` and `<video>.recordly-session.json`.
2. **`after-effects-importer/` (Modular Adobe After Effects ScriptUI & Rig Generator — Strict ES3 ExtendScript)**
   - `TraceMotionImporter.jsx` is a slim entry point loading 13 focused `.jsxinc` modules under `tm_modules/` via `//@include` (`tm_es3_utils`, `tm_config_models`, `tm_icons`, `tm_telemetry`, `tm_rig_webcam`, `tm_rig_captions`, `tm_rig_core`, `tm_tab_setup`, `tm_tab_cursor`, `tm_tab_frame`, `tm_tab_webcam`, `tm_tab_captions`, `tm_ui_navigation`).
   - `tm_backend/tm_captions_cli.ps1` provides zero-dependency Windows PowerShell 5.1 local model management (`sherpa-onnx` NVIDIA Parakeet CPU + `whisper.cpp`) and Cloud STT API execution.
   - `assets/cursors/`, `assets/wallpapers/`, and `assets/icons/` contain 13-state cursor packs, 41 Recordly wallpapers, and 2× Retina Lucide PNG icons.
3. **`scripts/` & `after-effects-importer/test/`**
   - Shared `//@include` ES3 validator (`scripts/lib_load_jsx.js`) and 5 Node.js CI test suites (`test_es3_panel.js`, `test_build_rig.js`, `test_zoom_math.js`, `test_webcam_math.js`, `test_captions_pipeline.js`) run in GitHub Actions (`.github/workflows/ci.yml`), plus ExtendScript self-tests (`after-effects-importer/test/`).

---

## Development Setup & Build Instructions

### Prerequisites
- **Node.js 20+** (for running the After Effects ExtendScript & layout test suite)
- **Windows 10/11 (x64)** + **Visual Studio 2022 / 2026** (MSVC C++20 Desktop Development workload) and optionally **CMake 3.20+** (for building the OBS plugin)
- **Adobe After Effects CC 2020 – 2026+** and **OBS Studio 30.0+ / 33.0+** (for end-to-end manual verification)

### Building the OBS Plugin
- **1-Click Native Build:** Run `obs-telemetry-recorder\build.bat` (outputs `obs-telemetry-recorder\build\tracemotion-obs.dll`).
- **CMake Build:**
  ```powershell
  cd obs-telemetry-recorder
  mkdir build
  cd build
  cmake .. -A x64 -DOBS_DIR="C:/Program Files/obs-studio"
  cmake --build . --config Release
  ```
- **Installing Locally:** Close OBS Studio, then right-click `install_obs_plugin.bat` and select **Run as administrator**.

### Running Automated Tests
Run all CI validation checks from the repository root:
```powershell
node scripts/test_es3_panel.js
node scripts/test_build_rig.js
node scripts/test_zoom_math.js
node scripts/test_webcam_math.js
node scripts/test_captions_pipeline.js
```

### Testing in After Effects
Copy `after-effects-importer/TraceMotionImporter.jsx` plus `tm_modules/`, `tm_backend/`, and `assets/` into your After Effects `ScriptUI Panels` folder (or run `after-effects-importer/test/Run_TraceMotion_SelfTest.jsx` via `File > Scripts > Run Script File...`).

---

## Coding Standards & Critical Constraints

1. **Strict ECMAScript 3 (ES3) in `TraceMotionImporter.jsx` & `tm_modules/*.jsxinc`:**
   - Adobe After Effects CC 2020 runs on an ES3 ExtendScript engine.
   - **Never** use ES5/ES6+ syntax (`let`, `const`, arrow functions `=>`, template literals, `Array.prototype.map`/`forEach`/`find`, `Object.keys` without polyfill, trailing commas in literals, etc.).
   - Keep `SafeProp` and `safeIsValid()` checks around After Effects `Property`/`Layer` access to avoid `"Object is invalid"` crashes on stale references after `addProperty()`.
2. **Privacy & Hook Safety in `obs-telemetry-recorder`:**
   - Low-level hooks (`WH_MOUSE_LL`, `WH_KEYBOARD_LL`) must return immediately without blocking or doing heavy GDI/COM work on the hook thread.
   - **Never** log, store, or serialize virtual key codes, scan codes, or typed characters—capture only typing timing and normalized caret position (`typingX`, `typingY`).
3. **Pull Request Checklist:**
   - Verify `node scripts/test_es3_panel.js`, `node scripts/test_build_rig.js`, and `node scripts/test_zoom_math.js` pass.
   - If modifying `obs-telemetry-recorder/`, verify `obs-telemetry-recorder\build.bat` compiles with zero errors.
   - Update **[problem.md](problem.md)** if you resolve an open item or uncover a new issue.
