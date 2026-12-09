/**
 * TraceMotion Studio - Modular Motion Rig, Webcam & AI Auto-Captions Engine
 * Target: Adobe After Effects CC 2020 (v17.x) through CC 2026+ (Strict ECMAScript 3)
 *
 * Architecture:
 *   Single entry point loading 13 focused .jsxinc modules via ExtendScript //@include:
 *   - tm_es3_utils.jsxinc       : ES3 polyfills, safe JSON parser, spring physics, RDP, OS helpers
 *   - tm_config_models.jsxinc   : Persistent prefs, 13-state cursor manifest, 41 wallpapers, STT model registry
 *   - tm_icons.jsxinc           : Lucide 2x PNG icons + vector fallback, squircle path & centered text helpers
 *   - tm_telemetry.jsxinc       : Typing/scroll/click detection, Recordly smart zoom & sidecar auto-pairing
 *   - tm_rig_webcam.jsxinc      : 1:1 Recordly webcam shapes (n=4.5 squircle), 2-stage shadow & React-to-Zoom rig
 *   - tm_rig_captions.jsxinc    : 1:1 Recordly caption layout, 180ms animations & kinetic active-word rig
 *   - tm_rig_core.jsxinc        : Master camera rig, 13-state cursor stack, ripples, window matte & orchestration
 *   - tm_tab_setup.jsxinc       : Setup tab (source pairing, zoom mode, motion feel, 4-toggle automation, sync)
 *   - tm_tab_cursor.jsxinc      : Cursor tab (13-state packs, scale, vector SVG toggle, click ripple color)
 *   - tm_tab_frame.jsxinc       : Frame tab (41 wallpapers, corner radius, window margin, drop shadow)
 *   - tm_tab_webcam.jsxinc      : Webcam tab (dual-mode capture sync, 5 shapes, 3x3 anchor grid, behavior toggles)
 *   - tm_tab_captions.jsxinc    : Captions tab (Parakeet/Whisper/Cloud, Download->Delete manager, Recordly styling)
 *   - tm_ui_navigation.jsxinc   : Dark-studio dockable panel, live preview canvas & responsive 5-tab / 2-column shell
 */

(function (thisObj) {
    var TM = {};
    TM.VERSION = "2.0.0";
    // Capture entry script path BEFORE //@include directives shift $.fileName into tm_modules/
    TM._entryFile = (typeof $.fileName !== "undefined" && $.fileName) ? new File($.fileName) : null;

    //@include "tm_modules/tm_es3_utils.jsxinc"
    //@include "tm_modules/tm_config_models.jsxinc"
    //@include "tm_modules/tm_icons.jsxinc"
    //@include "tm_modules/tm_telemetry.jsxinc"
    //@include "tm_modules/tm_rig_webcam.jsxinc"
    //@include "tm_modules/tm_rig_captions.jsxinc"
    //@include "tm_modules/tm_rig_core.jsxinc"
    //@include "tm_modules/tm_tab_setup.jsxinc"
    //@include "tm_modules/tm_tab_cursor.jsxinc"
    //@include "tm_modules/tm_tab_frame.jsxinc"
    //@include "tm_modules/tm_tab_webcam.jsxinc"
    //@include "tm_modules/tm_tab_captions.jsxinc"
    //@include "tm_modules/tm_ui_navigation.jsxinc"

    // Export public API & test hooks onto $.global.TraceMotion
    TM.JSONParser = JSONParser;
    TM.SafeProp = SafeProp;
    TM.CURSOR_MANIFEST = CURSOR_MANIFEST;
    TM.RECORDLY_WALLPAPERS = RECORDLY_WALLPAPERS;
    TM.STT_LOCAL_MODELS = STT_LOCAL_MODELS;
    TM.STT_CLOUD_PROVIDERS = STT_CLOUD_PROVIDERS;
    TM.WEBCAM_SHAPE_PRESETS = WEBCAM_SHAPE_PRESETS;
    TM.WEBCAM_POSITION_GRID = WEBCAM_POSITION_GRID;
    TM.SQUIRCLE_EXPONENT = SQUIRCLE_EXPONENT;

    // Asset & Model Resolvers
    TM.getCursorAssetFile = getCursorAssetFile;
    TM.getWallpaperAssetFile = getWallpaperAssetFile;
    TM.getWallpaperMeta = getWallpaperMeta;
    TM.getSttModelById = getSttModelById;
    TM.getSttModelsForRuntime = getSttModelsForRuntime;
    TM.getCloudProviderById = getCloudProviderById;
    TM.isLocalSttModelDownloaded = isLocalSttModelDownloaded;
    TM.getSttModelLocalPath = getSttModelLocalPath;
    TM.getSttModelsRootDir = getSttModelsRootDir;

    // Geometry, Telemetry & Math Exports (for unit testing & external scripting)
    TM.computeCenteredTextPosition = computeCenteredTextPosition;
    TM.computeSquirclePoints = computeSquirclePoints;
    TM.getCursorSpringConfig = getCursorSpringConfig;
    TM.stepSpringValue = stepSpringValue;
    TM.rdpSimplify = rdpSimplify;
    TM.detectTelemetryInteractions = detectTelemetryInteractions;
    TM.buildRecordlyZoomClusters = buildRecordlyZoomClusters;
    TM.discoverRecordingSidecars = discoverRecordingSidecars;

    // Webcam Math & Rig Exports
    TM.getWebcamPositionCoords = getWebcamPositionCoords;
    TM.scaleWebcamOverlayPixels = scaleWebcamOverlayPixels;
    TM.getWebcamCornerRadiusPx = getWebcamCornerRadiusPx;
    TM.getWebcamOverlayScale = getWebcamOverlayScale;
    TM.getWebcamOverlaySizePx = getWebcamOverlaySizePx;
    TM.getWebcamOverlayPositionPx = getWebcamOverlayPositionPx;
    TM.getWebcamShadowMetrics = getWebcamShadowMetrics;
    TM.buildWebcamRig = buildWebcamRig;

    // Captions Math & Rig Exports
    TM.getCaptionScaledFontSize = getCaptionScaledFontSize;
    TM.getCaptionPadding = getCaptionPadding;
    TM.getCaptionScaledRadius = getCaptionScaledRadius;
    TM.getCaptionAnimTransform = getCaptionAnimTransform;
    TM.parseSrtContentToCues = parseSrtContentToCues;
    TM.parseSrtToCues = parseSrtContentToCues;
    TM.parseCaptionsJsonToCues = parseCaptionsJsonToCues;
    TM.loadCaptionCuesFromFile = loadCaptionCuesFromFile;
    TM.buildCaptionPagesFromCues = buildCaptionPagesFromCues;
    TM.buildCaptionsRig = buildCaptionsRig;

    // Core Rig & UI Exports (plus legacy v1 aliases buildRig / updateRig)
    TM.buildTraceMotionRig = buildTraceMotionRig;
    TM.buildRig = buildTraceMotionRig;
    TM.updateActiveTraceMotionRig = updateActiveTraceMotionRig;
    TM.updateRig = updateActiveTraceMotionRig;
    TM.buildUI = buildUI;
    TM._pollCaptionJob = pollCaptionWorkerJob;

    if (typeof $ !== "undefined" && $.global) {
        $.global.TraceMotion = TM;
    }

    // Auto-launch UI panel when executed directly inside After Effects
    var isNodeTestHost = (typeof app === "undefined" || app === null || !app.project);
    if (!isNodeTestHost) {
        buildUI(thisObj);
    }

    return TM;
})(this);
