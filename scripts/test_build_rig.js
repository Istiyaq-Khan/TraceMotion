const fs = require('fs');
const path = require('path');
const assert = require('assert');
const { loadBundledExtendScript } = require('./lib_load_jsx');

const jsxPath = path.resolve(__dirname, '../after-effects-importer/TraceMotionImporter.jsx');
const { code } = loadBundledExtendScript(jsxPath);

class MockProp {
    constructor(name) {
        this.name = name;
        this.numKeys = 0;
        this.keys = [];
        this.value = null;
        this.expression = "";
        this.interpCalls = [];
        this.easeCalls = [];
        this.subProps = {};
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
    keyValue(kIdx) { return this.keys[kIdx - 1] ? this.keys[kIdx - 1].v : this.value; }
    nearestKeyIndex(t) {
        if (this.keys.length === 0) return 1;
        let best = 0, bestD = Infinity;
        for (let i = 0; i < this.keys.length; i++) {
            const d = Math.abs(this.keys[i].t - t);
            if (d < bestD) { bestD = d; best = i; }
        }
        return best + 1;
    }
    setInterpolationTypeAtKey(kIdx, type) { this.interpCalls.push({ kIdx, type }); }
    setTemporalEaseAtKey(kIdx, inEase, outEase) { this.easeCalls.push({ kIdx, inEase, outEase }); }
    setSpatialContinuousAtKey() {}
    setSpatialAutoBezierAtKey() {}
    setSpatialTangentsAtKey() {}
    removeKey(kIdx) {
        if (this.keys.length > 0 && kIdx >= 1 && kIdx <= this.keys.length) {
            this.keys.splice(kIdx - 1, 1);
            this.numKeys = this.keys.length;
        }
    }
    property(name) {
        if (!this.subProps[name]) this.subProps[name] = new MockProp(name);
        return this.subProps[name];
    }
    addProperty(name) {
        const p = new MockProp(name);
        this.subProps[name] = p;
        return p;
    }
}

class MockLayer {
    constructor(name) {
        this.name = name;
        this.parent = null;
        this.guideLayer = false;
        this.motionBlur = false;
        this.timeRemapEnabled = false;
        this.inPoint = 0;
        this.outPoint = 0;
        this.startTime = 0;
        this.width = 1920;
        this.height = 1080;
        this.trackMatteType = 0;
        this.transform = {
            anchorPoint: new MockProp("Anchor Point"),
            position: new MockProp("Position"),
            scale: new MockProp("Scale"),
            rotation: new MockProp("Rotation"),
            opacity: new MockProp("Opacity")
        };
        this.props = {
            "ADBE Time Remapping": new MockProp("ADBE Time Remapping"),
            "ADBE Text Properties": new MockProp("ADBE Text Properties")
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
    moveAfter() {}
    moveToBeginning() {}
    setTrackMatte(matteLayer, matteType) { this.trackMatteLayer = matteLayer; this.trackMatteType = matteType; }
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
            addText: (txt) => {
                const l = new MockLayer("Text");
                l.property("ADBE Text Properties").property("ADBE Text Document").setValue({ text: txt || "" });
                this.createdLayers.push(l);
                return l;
            },
            add: (item) => {
                const l = new MockLayer(item ? item.name : "Layer");
                if (item) { l.width = item.width || 1920; l.height = item.height || 1080; }
                this.createdLayers.push(l);
                return l;
            }
        };
    }
    layer(name) { return this.createdLayers.find(l => l.name === name) || null; }
}

const richTelemetryJson = JSON.stringify({
    samples: [
        { timeMs: 0, cx: 0.50, cy: 0.50, interactionType: "move", cursorType: "arrow" },
        { timeMs: 600, cx: 0.25, cy: 0.25, interactionType: "click", cursorType: "pointer" },
        { timeMs: 660, cx: 0.25, cy: 0.25, interactionType: "mouseup", cursorType: "pointer" },
        { timeMs: 2600, cx: 0.80, cy: 0.20, interactionType: "click", cursorType: "pointer" },
        { timeMs: 2660, cx: 0.80, cy: 0.20, interactionType: "mouseup", cursorType: "pointer" },
        { timeMs: 5000, cx: 0.45, cy: 0.55, interactionType: "scroll", cursorType: "arrow", isScrolling: true, scrollDelta: -120, deltaY: 120 },
        { timeMs: 5150, cx: 0.46, cy: 0.56, interactionType: "scroll", cursorType: "arrow", isScrolling: true, scrollDelta: -120, deltaY: 120 },
        { timeMs: 5300, cx: 0.47, cy: 0.57, interactionType: "scroll", cursorType: "arrow", isScrolling: true, scrollDelta: -120, deltaY: 120 },
        { timeMs: 5500, cx: 0.47, cy: 0.57, interactionType: "move", cursorType: "arrow" },
        { timeMs: 9000, cx: 0.22, cy: 0.48, interactionType: "typing", cursorType: "text", isTyping: true, typingX: 0.22, typingY: 0.48 },
        { timeMs: 10000, cx: 0.22, cy: 0.48, interactionType: "typing", cursorType: "text", isTyping: true, typingX: 0.35, typingY: 0.48 },
        { timeMs: 11000, cx: 0.22, cy: 0.48, interactionType: "typing", cursorType: "text", isTyping: true, typingX: 0.50, typingY: 0.48 },
        { timeMs: 12000, cx: 0.22, cy: 0.48, interactionType: "typing", cursorType: "text", isTyping: true, typingX: 0.64, typingY: 0.48 },
        { timeMs: 13000, cx: 0.22, cy: 0.48, interactionType: "typing", cursorType: "text", isTyping: true, typingX: 0.72, typingY: 0.48 },
        { timeMs: 15000, cx: 0.50, cy: 0.50, interactionType: "move", cursorType: "arrow" }
    ]
});

const coupledTelemetryJson = JSON.stringify({
    version: 2,
    webcam: {
        mode: "coupled-canvas",
        sourceName: "Logitech Brio",
        canvasRect: { x: 1920, y: 0, width: 1920, height: 1080 },
        screenRect: { x: 0, y: 0, width: 1920, height: 1080 }
    },
    samples: [
        { timeMs: 0, cx: 0.5, cy: 0.5, interactionType: "move", cursorType: "arrow" },
        { timeMs: 1200, cx: 0.4, cy: 0.4, interactionType: "click", cursorType: "pointer" }
    ]
});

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
let activeMockJson = richTelemetryJson;

const mockContext = {
    Array: Array, Math: Math, String: String, Number: Number, Boolean: Boolean, RegExp: RegExp, Date: Date, JSON: JSON,
    Shape: function () { this.vertices = []; this.closed = false; },
    TextDocument: function (txt) { this.text = txt || ""; },
    ParagraphJustification: { CENTER_JUSTIFY: 1, LEFT_JUSTIFY: 2, RIGHT_JUSTIFY: 3 },
    File: function (name) {
        const cleanName = String(name || '');
        const realExists = fs.existsSync(cleanName) && fs.statSync(cleanName).isFile();
        const isAssetLookup = cleanName.indexOf('assets') >= 0;
        return {
            name: path.basename(cleanName),
            fsName: cleanName,
            exists: isAssetLookup ? realExists : true,
            open: function () {},
            read: function () { return realExists ? fs.readFileSync(cleanName, 'utf8') : activeMockJson; },
            close: function () {}
        };
    },
    Folder: Object.assign(function (name) {
        const cleanDir = String(name || '');
        return {
            name: path.basename(cleanDir), fsName: cleanDir,
            exists: fs.existsSync(cleanDir) && fs.statSync(cleanDir).isDirectory(),
            getFiles: function () { return []; }
        };
    }, { current: { name: path.basename(aeDir), fsName: aeDir, exists: fs.existsSync(aeDir) } }),
    KeyframeEase: function (s, i) { this.speed = s; this.influence = i; },
    KeyframeInterpolationType: { LINEAR: 1, BEZIER: 2, HOLD: 3 },
    TrackMatteType: { ALPHA: 1 },
    ImportOptions: function (f) { this.file = f; },
    ScriptUI: { newFont: () => ({}), newImage: () => ({}) },
    Panel: function () {},
    Window: function () {
        const makeStub = () => {
            const s = {
                preferredSize: [100, 24], minimumSize: [40, 18], maximumSize: [4000, 4000], size: [320, 100], bounds: [0, 0, 320, 100],
                graphics: { BrushType: { SOLID_COLOR: 1 }, PenType: { SOLID_COLOR: 1 }, newBrush: () => ({}), newPen: () => ({}), measureString: () => [40, 14] },
                layout: { resize: () => {}, layout: () => {} },
                addEventListener: () => {}, notify: () => {}, removeAll: () => {}, center: () => {}, show: () => {}
            };
            s.add = () => makeStub();
            return s;
        };
        return makeStub();
    },
    app: {
        version: "17.0x96",
        project: {
            items: { addComp: (name, w, h, pa, dur) => { lastComp = new MockComp(name, w, h, dur); return lastComp; } },
            importFile: (opts) => {
                const fname = opts && opts.file ? opts.file.name : "Video";
                if (rejectSvgImport && fname.toLowerCase().endsWith('.svg')) throw new Error("SVG unsupported on AE 2020");
                if (fname === "wispysky.mp4") return { name: fname, width: 1920, height: 1080, duration: 5.0, frameRate: 30, mainSource: { loop: 1 } };
                if (fname === "dual_canvas.mp4") return { name: fname, width: 3840, height: 1080, duration: 10.0, frameRate: 60 };
                if (fname === "mock_video-webcam.mp4") return { name: fname, width: 1280, height: 720, duration: 20.0, frameRate: 30 };
                if (fname.toLowerCase().endsWith('.png') || fname.toLowerCase().endsWith('.svg')) return { name: fname, width: 512, height: 512, duration: 0, frameRate: 60 };
                return { name: fname, width: 1920, height: 1080, duration: 20.0, frameRate: 60 };
            }
        },
        beginUndoGroup: () => {},
        endUndoGroup: () => {}
    },
    alert: (msg, title) => { console.log(`[ALERT: ${title}] ${msg}`); },
    confirm: () => true,
    $: { global: {}, fileName: jsxPath }
};

const fn = new Function('window', 'app', 'File', 'Folder', 'Shape', 'TextDocument', 'ParagraphJustification', 'KeyframeEase', 'KeyframeInterpolationType', 'TrackMatteType', 'ImportOptions', 'ScriptUI', 'Panel', 'Window', 'alert', 'confirm', '$', code);
fn.call({}, mockContext, mockContext.app, mockContext.File, mockContext.Folder, mockContext.Shape, mockContext.TextDocument, mockContext.ParagraphJustification, mockContext.KeyframeEase, mockContext.KeyframeInterpolationType, mockContext.TrackMatteType, mockContext.ImportOptions, mockContext.ScriptUI, mockContext.Panel, mockContext.Window, mockContext.alert, mockContext.confirm, mockContext.$);

const TM = mockContext.$.global.TraceMotion;
const videoF = new mockContext.File("mock_video.mp4");
const jsonF = new mockContext.File("mock_video.mp4.cursor.json");
const wbF = new mockContext.File("mock_video-webcam.mp4");

function makeBaseOpts(overrides) {
    return Object.assign({
        zoomMode: "auto-cluster", zoomDepthScale: 1.80, motionFeel: "natural",
        enableAutoStates: true, enableVelocitySway: true, enableClickBounce: true, enableMotionBlur: true,
        enableTypingSpeedup: true, enableTypingZoom: true, enableScrollSpeedup: true, enableScrollZoom: true,
        cursorStyle: "tahoe", cursorScale: 100, clickEffect: "#2563EB", wallpaper: "tahoe-light.jpg",
        cornerRadius: 20, canvasMargin: 12, shadowIntensity: 65, silent: true
    }, overrides || {});
}

// 1. All 4 toggles ON
TM.buildRig(videoF, jsonF, makeBaseOpts());
const ctrlAllOn = lastComp.layer("TraceMotion_Camera_Controller");
const rigAllOn = lastComp.layer("TraceMotion_Camera_Rig");
assert(lastComp.layer("Clean_Screen_Capture").timeRemapEnabled === true, "Time Remapping must be enabled");
assert(rigAllOn.transform.position.expression.indexOf("100.0 / zClamped") >= 0, "Camera Rig must use zoom-compensated progress");
const pProp = ctrlAllOn.effect("Camera Focus")("Point");
const zProp = ctrlAllOn.effect("Zoom Scale")("Slider");
assert(pProp.interpCalls.every(c => c.type !== 1), "Camera Focus keys must NOT be overwritten with LINEAR");
const typingFocusXs = pProp.keys.filter(k => k.t >= 7.0 && k.t <= 14.0).map(k => k.v[0]);
assert(typingFocusXs.length >= 3 && (Math.max(...typingFocusXs) - Math.min(...typingFocusXs) > 500), "Typing follow must pan horizontally");
assert(zProp.keys.filter(k => k.t >= 4.0 && k.t <= 6.2 && k.v > 150).length >= 2, "Short scroll zoom must survive 2x compression");
assert(zProp.keys.filter(k => k.t > 1.0 && k.t < 2.6 && k.v <= 100.5).length === 0, "Close clicks must bridge smoothly");

// 2. Typing 2x / Scroll 2x / Static / Continuous
TM.buildRig(videoF, jsonF, makeBaseOpts({ enableTypingSpeedup: false, enableScrollSpeedup: false }));
assert(lastComp.layer("Clean_Screen_Capture").timeRemapEnabled === false, "Both 2x OFF must disable Time Remapping");
TM.buildRig(videoF, jsonF, makeBaseOpts({ zoomMode: "static", enableTypingZoom: false, enableScrollZoom: false }));
assert(lastComp.layer("TraceMotion_Camera_Controller").effect("Zoom Scale")("Slider").value === 100, "Static must stay at 100%");
TM.buildRig(videoF, jsonF, makeBaseOpts({ zoomMode: "continuous" }));
assert(lastComp.layer("TraceMotion_Camera_Controller").effect("Zoom Scale")("Slider").keys.length === 4, "Follow must ramp 100->180->100");
assert(TM.detectTelemetryInteractions(legacyTelemetrySamples, 5.0, { enableTypingSpeedup: true, enableScrollSpeedup: true }).typingIntervals.length === 1);

// 3. 13 Cursor States + SVG->PNG fallback + wispysky.mp4
mockContext.app.version = "24.2x120";
rejectSvgImport = false;
TM.buildRig(videoF, jsonF, makeBaseOpts({ preferVectorSvg: true, wallpaper: "wispysky.mp4" }));
assert(lastComp.layer("TraceMotion_Background [wispysky.mp4]"), "wispysky.mp4 layer must exist");
mockContext.app.version = "17.0x96";
rejectSvgImport = true;
TM.buildRig(videoF, jsonF, makeBaseOpts({ preferVectorSvg: true }));
assert(lastComp.layer("Cursor_help"), "AE 2020 must fall back to PNG cursors");

// 4. Separate-Mode Webcam Rig (1:1 Recordly Squircle + React to Zoom + 2-Stage Shadow + Synced Time Remap)
TM.buildRig(videoF, jsonF, makeBaseOpts({
    webcam: {
        enabled: true, mode: "separate", file: wbF, timeOffsetMs: -45,
        width: 40, height: 40, roundness: 100, margin: 24, shadow: 30,
        borderWidth: 3, borderColor: "#FFFFFF", positionPreset: "bottom-right",
        reactToZoom: true, mirror: true, enableEntrancePop: true, enableCursorDodge: true
    }
}));
const wbCtrl = lastComp.layer("TraceMotion_Webcam_Controller");
const wbMaster = lastComp.layer("TraceMotion_Webcam_Master");
const wbVid = lastComp.layer("TraceMotion_Webcam_Footage");
const wbMatte = lastComp.layer("TraceMotion_Webcam_Matte");
const wbShadow = lastComp.layer("TraceMotion_Webcam_Shadow");
const wbBorder = lastComp.layer("TraceMotion_Webcam_Border");
assert(wbCtrl && wbMaster && wbVid && wbMatte && wbShadow && wbBorder, "Separate Webcam rig must build all 6 layers (Controller, Master, Footage, Matte, Shadow, Border)");
assert(wbVid.timeRemapEnabled === true, "Webcam layer must share synced 2.0x Time Remap with screen recording");
assert(wbVid.transform.scale.expression.indexOf("1.0 / zSafe") >= 0, "Webcam scale expression must implement Recordly React-to-Zoom 1/z");
assert(wbVid.transform.scale.expression.indexOf("effect('Mirror')") >= 0, "Webcam scale expression must support Mirror");

// 5. Coupled-Canvas Dual-Canvas Webcam Mode (3840x1080 side-by-side split)
activeMockJson = coupledTelemetryJson;
const dualVidF = new mockContext.File("dual_canvas.mp4");
TM.buildRig(dualVidF, jsonF, makeBaseOpts({
    enableTypingSpeedup: false, enableScrollSpeedup: false,
    webcam: { enabled: true, mode: "coupled-canvas", roundness: 55, width: 40, height: 40 }
}));
assert(lastComp.width === 2036 && lastComp.height === 1146, `Coupled-canvas 3840x1080 with 1920x1080 screenRect must crop comp to screen aspect (got ${lastComp.width}x${lastComp.height})`);
assert(lastComp.layer("TraceMotion_Webcam_Footage"), "Coupled-canvas mode must extract webcam layer from same video footage");
activeMockJson = richTelemetryJson;

// 6. 1:1 Recordly Auto-Captions Rig (180ms anim + Dynamic Squircle BG + Kinetic Word Highlight)
const sampleCues = [
    {
        id: "cue-1", startMs: 1000, endMs: 3200, text: "Hello TraceMotion Studio",
        words: [
            { text: "Hello", startMs: 1000, endMs: 1600, leadingSpace: false },
            { text: "TraceMotion", startMs: 1650, endMs: 2400, leadingSpace: true },
            { text: "Studio", startMs: 2450, endMs: 3200, leadingSpace: true }
        ]
    }
];
TM.buildRig(videoF, jsonF, makeBaseOpts({
    captions: {
        enabled: true, cues: sampleCues, animationStyle: "rise",
        kineticWordHighlight: true, fontSize: 30, bottomOffset: 3,
        maxWidth: 62, maxRows: 1, boxRadius: 18, backgroundOpacity: 0.90
    }
}));
const capCtrl = lastComp.layer("TraceMotion_Captions_Controller");
const capText = lastComp.layer("TraceMotion_Captions_Text");
const capBg = lastComp.layer("TraceMotion_Captions_BG");
assert(capCtrl && capText && capBg, "Captions rig must build Controller, TraceMotion_Captions_Text, and TraceMotion_Captions_BG");
assert(capText.transform.opacity.keys.length >= 4, "180ms enter/exit fade must emit opacity keyframes");
assert(capCtrl.effect("Anim Offset Y")("Slider").keys.length >= 4, "Rise animation must emit Anim Offset Y slide keyframes");
assert(capCtrl.effect("Active Word Index")("Slider").keys.length >= 4, "Kinetic word highlight must emit Active Word Index HOLD keyframes");

console.log("buildTraceMotionRig, Dual-Mode Webcam, Auto-Captions & 4-Toggle Regression Suite PASSED!");
