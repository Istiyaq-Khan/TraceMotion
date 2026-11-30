const fs = require('fs');
const path = require('path');
const assert = require('assert');

const jsxPath = path.resolve(__dirname, '../after-effects-importer/TraceMotionImporter.jsx');
const code = fs.readFileSync(jsxPath, 'utf8');

class MockProp {
    constructor(name) {
        this.name = name;
        this.numKeys = 0;
        this.keys = [];
        this.value = null;
        this.expression = "";
        this.interpCalls = [];
        this.easeCalls = [];
    }
    setValue(v) { this.value = v; }
    setValueAtTime(t, v) {
        const existingIdx = this.keys.findIndex(k => Math.abs(k.t - t) < 1e-6);
        if (existingIdx >= 0) {
            this.keys[existingIdx].v = v;
        } else {
            this.keys.push({ t, v });
            this.keys.sort((a, b) => a.t - b.t);
        }
        this.numKeys = this.keys.length;
        this.value = v;
    }
    keyValue(kIdx) {
        return this.keys[kIdx - 1] ? this.keys[kIdx - 1].v : this.value;
    }
    nearestKeyIndex(t) {
        if (this.keys.length === 0) return 1;
        let best = 0;
        let bestD = Infinity;
        for (let i = 0; i < this.keys.length; i++) {
            const d = Math.abs(this.keys[i].t - t);
            if (d < bestD) { bestD = d; best = i; }
        }
        return best + 1;
    }
    setInterpolationTypeAtKey(kIdx, type) {
        this.interpCalls.push({ kIdx, type });
    }
    setTemporalEaseAtKey(kIdx, inEase, outEase) {
        this.easeCalls.push({ kIdx, inEase, outEase });
    }
    setSpatialContinuousAtKey() {}
    setSpatialAutoBezierAtKey() {}
    setSpatialTangentsAtKey() {}
    removeKey(kIdx) {
        if (this.keys.length > 0 && kIdx >= 1 && kIdx <= this.keys.length) {
            this.keys.splice(kIdx - 1, 1);
            this.numKeys = this.keys.length;
        }
    }
    property(name) { return this.addProperty(name); }
    addProperty(name) {
        return new MockProp(name);
    }
}

class MockLayer {
    constructor(name) {
        this.name = name;
        this.parent = null;
        this.guideLayer = false;
        this.motionBlur = false;
        this.timeRemapEnabled = false;
        this.outPoint = 0;
        this.width = 1920;
        this.height = 1080;
        this.transform = {
            anchorPoint: new MockProp("Anchor Point"),
            position: new MockProp("Position"),
            scale: new MockProp("Scale"),
            rotation: new MockProp("Rotation"),
            opacity: new MockProp("Opacity")
        };
        this.props = {
            "ADBE Time Remapping": new MockProp("ADBE Time Remapping")
        };
        this.effects = {};
    }
    property(name) {
        if (!this.props[name]) this.props[name] = new MockProp(name);
        return this.props[name];
    }
    effect(name) {
        if (!this.effects[name]) {
            const sliderProp = new MockProp(name);
            this.effects[name] = () => sliderProp;
        }
        return this.effects[name];
    }
    moveBefore() {}
    setTrackMatte() {}
}

class MockComp {
    constructor(name, w, h, dur) {
        this.name = name || "Test Comp";
        this.width = w || 1920;
        this.height = h || 1080;
        this.duration = dur || 20.0;
        this.createdLayers = [];
        this.layers = {
            addNull: () => { const l = new MockLayer("Null"); this.createdLayers.push(l); return l; },
            addShape: () => { const l = new MockLayer("Shape"); this.createdLayers.push(l); return l; },
            addSolid: () => { const l = new MockLayer("Solid"); this.createdLayers.push(l); return l; },
            add: (item) => { const l = new MockLayer(item ? item.name : "Layer"); this.createdLayers.push(l); return l; }
        };
    }
    layer(name) {
        return this.createdLayers.find(l => l.name === name) || null;
    }
}

// Rich telemetry exercising: delayed text click, explicit typing with moving caret, short scroll burst, and close clicks
const richTelemetryJson = JSON.stringify({
    samples: [
        { timeMs: 0, cx: 0.50, cy: 0.50, interactionType: "move", cursorType: "arrow" },
        // Click 1 & Click 2 close together (< 1.5s gap) for bridge test
        { timeMs: 600, cx: 0.25, cy: 0.25, interactionType: "click", cursorType: "pointer" },
        { timeMs: 660, cx: 0.25, cy: 0.25, interactionType: "mouseup", cursorType: "pointer" },
        { timeMs: 2600, cx: 0.80, cy: 0.20, interactionType: "click", cursorType: "pointer" },
        { timeMs: 2660, cx: 0.80, cy: 0.20, interactionType: "mouseup", cursorType: "pointer" },
        // Short scroll burst (300ms) at 5000..5300ms
        { timeMs: 5000, cx: 0.45, cy: 0.55, interactionType: "scroll", cursorType: "arrow", isScrolling: true, scrollDelta: -120, deltaY: 120 },
        { timeMs: 5150, cx: 0.46, cy: 0.56, interactionType: "scroll", cursorType: "arrow", isScrolling: true, scrollDelta: -120, deltaY: 120 },
        { timeMs: 5300, cx: 0.47, cy: 0.57, interactionType: "scroll", cursorType: "arrow", isScrolling: true, scrollDelta: -120, deltaY: 120 },
        { timeMs: 5500, cx: 0.47, cy: 0.57, interactionType: "move", cursorType: "arrow" },
        // Typing burst with caret moving horizontally from 0.22 -> 0.72 (9000..13000ms)
        { timeMs: 9000, cx: 0.22, cy: 0.48, interactionType: "typing", cursorType: "text", isTyping: true, typingX: 0.22, typingY: 0.48 },
        { timeMs: 10000, cx: 0.22, cy: 0.48, interactionType: "typing", cursorType: "text", isTyping: true, typingX: 0.35, typingY: 0.48 },
        { timeMs: 11000, cx: 0.22, cy: 0.48, interactionType: "typing", cursorType: "text", isTyping: true, typingX: 0.50, typingY: 0.48 },
        { timeMs: 12000, cx: 0.22, cy: 0.48, interactionType: "typing", cursorType: "text", isTyping: true, typingX: 0.64, typingY: 0.48 },
        { timeMs: 13000, cx: 0.22, cy: 0.48, interactionType: "typing", cursorType: "text", isTyping: true, typingX: 0.72, typingY: 0.48 },
        { timeMs: 15000, cx: 0.50, cy: 0.50, interactionType: "move", cursorType: "arrow" }
    ]
});

// Legacy telemetry without explicit typing events (click pointer -> 280ms later text dwell)
const legacyTelemetrySamples = [
    { timeMs: 0, cx: 0.50, cy: 0.50, interactionType: "move", cursorType: "arrow" },
    { timeMs: 1000, cx: 0.42, cy: 0.58, interactionType: "click", cursorType: "pointer" },
    { timeMs: 1100, cx: 0.42, cy: 0.58, interactionType: "mouseup", cursorType: "pointer" },
    { timeMs: 1280, cx: 0.42, cy: 0.58, interactionType: "move", cursorType: "text" },
    { timeMs: 3200, cx: 0.42, cy: 0.58, interactionType: "move", cursorType: "text" },
    { timeMs: 4000, cx: 0.70, cy: 0.70, interactionType: "move", cursorType: "arrow" }
];

const aeDir = path.resolve(__dirname, '../after-effects-importer');
let lastComp = null;
let rejectSvgImport = false;

const mockContext = {
    Array: Array,
    Math: Math,
    String: String,
    Number: Number,
    Boolean: Boolean,
    RegExp: RegExp,
    Date: Date,
    JSON: JSON,
    File: function (name) {
        const cleanName = String(name || '');
        const realExists = fs.existsSync(cleanName) && fs.statSync(cleanName).isFile();
        const isAssetLookup = cleanName.indexOf('assets') >= 0;
        return {
            name: path.basename(cleanName),
            fsName: cleanName,
            exists: isAssetLookup ? realExists : true,
            open: function () {},
            read: function () {
                if (realExists) return fs.readFileSync(cleanName, 'utf8');
                return richTelemetryJson;
            },
            close: function () {}
        };
    },
    Folder: Object.assign(function (name) {
        const cleanDir = String(name || '');
        return {
            name: path.basename(cleanDir),
            fsName: cleanDir,
            exists: fs.existsSync(cleanDir) && fs.statSync(cleanDir).isDirectory(),
            getFiles: function () { return []; }
        };
    }, {
        current: {
            name: path.basename(aeDir),
            fsName: aeDir,
            exists: fs.existsSync(aeDir)
        }
    }),
    KeyframeEase: function (s, i) { this.speed = s; this.influence = i; },
    KeyframeInterpolationType: { LINEAR: 1, BEZIER: 2, HOLD: 3 },
    TrackMatteType: { ALPHA: 1 },
    ImportOptions: function (f) { this.file = f; },
    ScriptUI: { newFont: () => ({}), newImage: () => ({}) },
    Panel: function () {},
    Window: function () {
        return {
            add: () => ({ add: () => ({ preferredSize: {}, graphics: {} }), preferredSize: {}, size: [320, 100], graphics: {}, addEventListener: () => {} }),
            graphics: {}, layout: { resize: () => {}, layout: () => {} }, center: () => {}, show: () => {}
        };
    },
    app: {
        version: "17.0x96",
        project: {
            items: { addComp: (name, w, h, pa, dur) => { lastComp = new MockComp(name, w, h, dur); return lastComp; } },
            importFile: (opts) => {
                const fname = opts && opts.file ? opts.file.name : "Video";
                if (rejectSvgImport && fname.toLowerCase().endsWith('.svg')) {
                    throw new Error("SVG unsupported on AE 2020");
                }
                if (fname === "wispysky.mp4") {
                    return { name: fname, width: 1920, height: 1080, duration: 5.0, frameRate: 30, mainSource: { loop: 1 } };
                }
                if (fname.toLowerCase().endsWith('.png') || fname.toLowerCase().endsWith('.svg')) {
                    return { name: fname, width: 512, height: 512, duration: 0, frameRate: 60 };
                }
                return { name: fname, width: 1920, height: 1080, duration: 20.0, frameRate: 60 };
            }
        },
        beginUndoGroup: () => {},
        endUndoGroup: () => {}
    },
    alert: (msg, title) => { console.log(`[ALERT: ${title}] ${msg}`); },
    confirm: () => true,
    $: { global: {} }
};

const fn = new Function('window', 'app', 'File', 'Folder', 'KeyframeEase', 'KeyframeInterpolationType', 'TrackMatteType', 'ImportOptions', 'ScriptUI', 'Panel', 'Window', 'alert', 'confirm', '$', code);
fn.call({}, mockContext, mockContext.app, mockContext.File, mockContext.Folder, mockContext.KeyframeEase, mockContext.KeyframeInterpolationType, mockContext.TrackMatteType, mockContext.ImportOptions, mockContext.ScriptUI, mockContext.Panel, mockContext.Window, mockContext.alert, mockContext.confirm, mockContext.$);

const TM = mockContext.$.global.TraceMotion;
console.log("TraceMotion exports:", Object.keys(TM));

const videoF = new mockContext.File("mock_video.mp4");
const jsonF = new mockContext.File("mock_video.mp4.cursor.json");

function makeBaseOpts(overrides) {
    return Object.assign({
        zoomMode: "auto-cluster",
        zoomDepthScale: 1.80,
        motionFeel: "natural",
        enableAutoStates: true,
        enableVelocitySway: true,
        enableClickBounce: true,
        enableMotionBlur: true,
        enableTypingSpeedup: true,
        enableTypingZoom: true,
        enableScrollSpeedup: true,
        enableScrollZoom: true,
        cursorStyle: "tahoe",
        cursorScale: 100,
        clickEffect: "#2563EB",
        wallpaper: "tahoe-light.jpg",
        cornerRadius: 20,
        canvasMargin: 12,
        shadowIntensity: 65,
        silent: true
    }, overrides || {});
}

// 1. All 4 toggles ON
TM.buildRig(videoF, jsonF, makeBaseOpts());
const ctrlAllOn = lastComp.layer("TraceMotion_Camera_Controller");
const rigAllOn = lastComp.layer("TraceMotion_Camera_Rig");
const vidAllOn = lastComp.layer("Clean_Screen_Capture");
assert(vidAllOn.timeRemapEnabled === true, "Time Remapping must be enabled when Typing/Scroll 2x are ON");
assert(rigAllOn.transform.position.expression.indexOf("100.0 / zClamped") >= 0, "Camera Rig must use zoom-compensated straight-line progress formula");

const pProp = ctrlAllOn.effect("Camera Focus")("Point");
const zProp = ctrlAllOn.effect("Zoom Scale")("Slider");
assert(pProp.interpCalls.every(c => c.type !== 1), "Camera Focus keys must NOT be overwritten with LINEAR after setTemporalEase");

// Verify typing caret follow pans Camera Focus across typingX (0.278..0.722 clamped at 1.8x -> ~533..1386 px)
const typingFocusXs = pProp.keys.filter(k => k.t >= 7.0 && k.t <= 14.0).map(k => k.v[0]);
assert(typingFocusXs.length >= 3, "Typing Auto-Zoom & Follow must emit pan keyframes across typing waypoints");
assert(Math.max(...typingFocusXs) - Math.min(...typingFocusXs) > 500, `Typing follow must pan horizontally with caret (Xs=${typingFocusXs})`);

// Verify short scroll burst survived 2x compression in Zoom Scale
const scrollZoomKeys = zProp.keys.filter(k => k.t >= 4.0 && k.t <= 6.2 && k.v > 150);
assert(scrollZoomKeys.length >= 2, "Short Scroll Auto-Zoom burst must survive 2x compression and reach zoom depth");

// Verify close click clusters bridged smoothly without returning to 100% between t=0.6s and t=2.6s
const bounceBetweenClicks = zProp.keys.filter(k => k.t > 1.0 && k.t < 2.6 && k.v <= 100.5);
assert(bounceBetweenClicks.length === 0, "Close click clusters must bridge smoothly without bouncing down to 100%");

// 2. Typing 2x only vs Scroll 2x only vs All OFF
TM.buildRig(videoF, jsonF, makeBaseOpts({ enableTypingSpeedup: false, enableScrollSpeedup: false }));
assert(lastComp.layer("Clean_Screen_Capture").timeRemapEnabled === false, "Disabling both 2x toggles must disable Time Remapping");

TM.buildRig(videoF, jsonF, makeBaseOpts({ enableTypingSpeedup: true, enableScrollSpeedup: false }));
const savedTypingOnly = 20.0 - lastComp.duration;
assert(savedTypingOnly > 1.8 && savedTypingOnly < 2.6, `Typing 2x only should save ~2.09s (got ${savedTypingOnly.toFixed(2)}s)`);
assert(lastComp.layer("Clean_Screen_Capture").property("ADBE Time Remapping").keys.length >= 4, "Typing 2x must emit Time Remapping keyframes");

TM.buildRig(videoF, jsonF, makeBaseOpts({ enableTypingSpeedup: false, enableScrollSpeedup: true }));
const savedScrollOnly = 20.0 - lastComp.duration;
assert(savedScrollOnly > 0.15 && savedScrollOnly < 0.6, `Scroll 2x only should save ~0.26s (got ${savedScrollOnly.toFixed(2)}s)`);
assert(lastComp.layer("Clean_Screen_Capture").property("ADBE Time Remapping").keys.length >= 4, "Scroll 2x must emit Time Remapping keyframes");

// 3. Static mode with Typing Zoom OFF + Scroll Zoom OFF -> zero zoom keys above 100
TM.buildRig(videoF, jsonF, makeBaseOpts({ zoomMode: "static", enableTypingZoom: false, enableScrollZoom: false }));
const staticZ = lastComp.layer("TraceMotion_Camera_Controller").effect("Zoom Scale")("Slider");
assert(staticZ.value === 100 && staticZ.keys.length === 0, "Static mode with both priority zoom toggles OFF must stay at 100%");

// 4. Continuous ("Follow") mode smooth ramp + caret follow
TM.buildRig(videoF, jsonF, makeBaseOpts({ zoomMode: "continuous" }));
const contZ = lastComp.layer("TraceMotion_Camera_Controller").effect("Zoom Scale")("Slider");
assert(contZ.keys.length === 4 && contZ.keys[0].v === 100 && contZ.keys[1].v === 180 && contZ.keys[3].v === 100, "Follow mode must ramp smoothly 100 -> 180 -> 100");

// 5. Delayed text-click heuristic check (280ms delay between pointer click and text cursor)
const legacyAnalysis = TM.detectTelemetryInteractions(legacyTelemetrySamples, 5.0, { enableTypingSpeedup: true, enableScrollSpeedup: true });
assert(legacyAnalysis.typingIntervals.length === 1, "Heuristic typing must catch delayed pointer->text transition within 600ms");

// 6. All 13 Cursor States + Vector SVG toggle (AE 2024+) + SVG->PNG fallback (AE 2020) + wispysky.mp4 Motion Wallpaper looping
mockContext.app.version = "24.2x120";
rejectSvgImport = false;
TM.buildRig(videoF, jsonF, makeBaseOpts({ preferVectorSvg: true, wallpaper: "wispysky.mp4" }));
for (const state of ["resize-nwse", "resize-nesw", "help", "arrow", "pointer", "text"]) {
    const curL = lastComp.layer("Cursor_" + state);
    assert(curL, `13-state cursor layer Cursor_${state} must exist`);
    assert(curL.collapseTransformation === true, `Vector SVG Cursor_${state} should enable collapseTransformation`);
}
const wpBgLayer = lastComp.layer("TraceMotion_Background [wispysky.mp4]");
assert(wpBgLayer, "wispysky.mp4 animated wallpaper layer must be created");
assert(wpBgLayer.outPoint === lastComp.duration, "Motion wallpaper outPoint must span comp duration");
assert(wpBgLayer.audioEnabled === false, "Motion wallpaper audio must be muted");

mockContext.app.version = "17.0x96";
rejectSvgImport = true;
TM.buildRig(videoF, jsonF, makeBaseOpts({ preferVectorSvg: true }));
assert(lastComp.layer("Cursor_help"), "SVG import failure must fall back cleanly to PNG cursor assets");

console.log("buildTraceMotionRig, 13-state SVG/PNG, wispysky.mp4 & 4-toggle regression suite passed flawlessly!");
