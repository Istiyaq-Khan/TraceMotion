# TraceMotion Known Problems (`problem.md`)

This document tracks the active issues observed in **Adobe After Effects 2020 (v17.x)** after the v2.0 upgrade. All previous v1.x resolved items have been cleared so this list reflects only the current open problems requiring fixes and re-testing.

**Status Legend:**
- `[OPEN]` — Active issue reported and awaiting fix.
- `[IN PROGRESS]` — Currently being investigated or fixed.
- `[FIXED]` — Verified fixed in Adobe After Effects 2020.

---

## 1. Adobe After Effects 2020 ScriptUI Panel (`after-effects-importer/`)

### P1.1 `[IN PROGRESS]` Script Execution Crash on Launch (`Unable to execute script at line 344. undefined is not an object`)
- **Reported Symptom:** Opening `Window -> TraceMotionImporter.jsx` in After Effects 2020 immediately displays a modal alert:
  > `Unable to execute script at line 344. undefined is not an object`
- **Verified Code Location:** [tm_ui_navigation.jsxinc](file:///d:/all%20my%20code/TraceMotion/after-effects-importer/tm_modules/tm_ui_navigation.jsxinc#L334-L360) (`setCtrlBoxWidth`) called from [tm_tab_setup.jsxinc](file:///d:/all%20my%20code/TraceMotion/after-effects-importer/tm_modules/tm_tab_setup.jsxinc#L279).
- **Root Cause:** In `setCtrlBoxWidth(ctrl, w, h)`, when `h` is `undefined`, line 344 executed `ctrl.size[0] = cw;`. Before a ScriptUI panel completes its first layout pass in After Effects 2020, `ctrl.size` is `undefined`, causing `undefined is not an object` and aborting `layoutResponsive()` mid-execution.
- **Fix Applied (Awaiting AE 2020 Verification):** Replaced `setCtrlBoxWidth` with a null/try-guarded `preferredSize` setter (`[cw, ch]` for fixed controls, `[cw, -1]` + `maximumSize = [cw, 4000]` for auto-height containers), normalized tab `.preferredSize`/`.maximumSize` mutations across all 5 tab modules, and hardened `scripts/test_es3_panel.js` so un-laid-out controls start with `size === undefined`.

### P1.2 `[IN PROGRESS]` Setup, Webcam, Captions (and Other Tab Bodies) Render Completely Blank — Blocking All Feature Testing
- **Reported Symptom:** Inside the docked `TraceMotionImporter` panel, the top preview canvas, 5 tab buttons (`Setup`, `Cursor`, `Frame`, `Webcam`, `Captions`), and bottom bar appear, but the entire central body area is completely empty/blank—nothing renders inside the **Setup**, **Webcam**, or **Captions** views.
- **Impact:** None of the **Setup**, **Webcam** (Dual-Mode shapes & animations), or **Captions** (Parakeet / Whisper / Cloud API + Download/Delete) workflows could be tested yet inside After Effects 2020.
- **Root Cause:** Triggered by `P1.1` (only `Setup`, `Webcam`, and `Captions` passed `undefined` heights for card containers), plus a secondary `-1` truthy height squash (`activeGrp.preferredSize[1] || 360`) and conflicting `orientation` properties on manual-bounds containers (`tabBar`, `bodyHost`, `scrollViewport`, `bottomBar`).
- **Fix Applied (Awaiting AE 2020 Verification):** Removed conflicting container orientations, restored explicit bounds + `measureSectionHeight()` (measuring both `preferredSize[1]` and laid-out child bottom bounds) + `applySectionLayout()`, and wired `win.onShow` to re-run `layoutResponsive()`.

### P1.3 `[IN PROGRESS]` Poor Text Rendering, UTF-8 Mojibake (`â€¢`), and Button Label / Stray Artifact Issues
- **Reported Symptom:** Text in the ScriptUI panel does not render cleanly and looks broken in multiple places:
  1. **Corrupted Characters (`â€¢`):** The top preview HUD pill renders `1.80x â€¢ tahoe â€¢ Tahoe Light` instead of clean bullet separators (`•`).
  2. **Stray Trailing Dot on `Reset` Button (`Reset   .`):** The bottom-right `Reset` button renders a stray `.` to the right of its label.
  3. **Inconsistent Button Text Alignment & Aesthetics:** Button text (`Update`, `Reset`, tab labels) appears slightly mis-centered vertically/horizontally relative to its icons and overall panel polish does not look crisp.
- **Verified Code Locations:**
  - [tm_ui_navigation.jsxinc](file:///d:/all%20my%20code/TraceMotion/after-effects-importer/tm_modules/tm_ui_navigation.jsxinc#L102-L165): Invalid `"dialog"` font family, raw UTF-8 `" • "`/`"—"`, and unmeasured HUD badge width.
  - [tm_icons.jsxinc](file:///d:/all%20my%20code/TraceMotion/after-effects-importer/tm_modules/tm_icons.jsxinc#L107-L330): Per-string `measureString` height variance, missing full-surface background clear before pill fill, and uncalibrated Windows button Y alignment.
- **Fix Applied (Awaiting AE 2020 Verification):** Switched to `makeSafeUiFont("Segoe UI", "Helvetica Neue", ...)` with `ScriptUI.FontStyle`, normalized vertical baselines via cached `"Ag"` reference measurement, added Windows optical button Y nudge (`-2px`), full `[0, 0, w, h]` surface clear + hover feedback in `createLucideButton`, replaced all raw non-ASCII bytes across all `.jsx`/`.jsxinc` files with pure ASCII / `\u2022`, and enforced 7-bit ASCII in `scripts/lib_load_jsx.js`.
