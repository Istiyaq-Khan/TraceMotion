/**
 * 1:1 Recordly Webcam Math Parity Unit Tests
 * Validates exact parity with Recordly's webcamOverlay.ts, squircle.ts (n=4.5), and shadowProfile.ts.
 */
const path = require('path');
const assert = require('assert');
const { loadBundledExtendScript } = require('./lib_load_jsx');

const jsxPath = path.resolve(__dirname, '../after-effects-importer/TraceMotionImporter.jsx');
const { code } = loadBundledExtendScript(jsxPath);

const ctx = {
    Array, Math, String, Number, Boolean, RegExp, Date, JSON,
    File: function () { return { exists: false }; },
    Folder: Object.assign(function () { return { exists: false }; }, { current: { fsName: __dirname, exists: true } }),
    ScriptUI: { newFont: () => ({}), newImage: () => ({}) },
    Panel: function () {}, Window: function () {},
    app: { project: null },
    $: { global: {}, fileName: jsxPath }
};
const fn = new Function('window', 'app', 'File', 'Folder', 'ScriptUI', 'Panel', 'Window', '$', code);
fn.call({}, ctx, ctx.app, ctx.File, ctx.Folder, ctx.ScriptUI, ctx.Panel, ctx.Window, ctx.$);
const TM = ctx.$.global.TraceMotion;

function assertApprox(actual, expected, tol, msg) {
    assert(Math.abs(actual - expected) <= tol, `${msg}: expected ${expected} (±${tol}), got ${actual}`);
}

// 1. Squircle Exponent (Recordly squircle.ts: SQUIRCLE_EXPONENT = 4.5)
assert.strictEqual(TM.SQUIRCLE_EXPONENT, 4.5, 'Squircle exponent must equal Recordly 4.5');
const pts = TM.computeSquirclePoints(0, 0, 200, 200, 50, 10);
assert(pts.length === 41, `1 start point + 10 segments x 4 corners -> 41 squircle vertices (got ${pts.length})`);
// Zero radius falls back to sharp 4-point rectangle
const rectPts = TM.computeSquirclePoints(10, 20, 100, 80, 0, 10);
assert.strictEqual(rectPts.length, 4, 'Zero radius squircle must collapse cleanly to 4 rectangle vertices');

// 2. Corner Radius Formula: (min(w, h) / 2) * sqrt(roundness / 100)
assertApprox(TM.getWebcamCornerRadiusPx(0, 400, 400), 0, 0.001, '0% roundness -> 0px radius');
assertApprox(TM.getWebcamCornerRadiusPx(100, 400, 400), 200, 0.001, '100% roundness -> perfect circle radius (200px)');
assertApprox(TM.getWebcamCornerRadiusPx(25, 400, 400), 100, 0.001, '25% roundness -> sqrt(0.25)=0.5 -> 100px radius');
assertApprox(TM.getWebcamCornerRadiusPx(50, 400, 200), 100 * Math.SQRT1_2, 0.01, '50% roundness on 400x200 uses min dim');

// 3. React to Zoom scaling: reactToZoom ? 1 / zoomScale : 1
assertApprox(TM.getWebcamOverlayScale(2.0, true), 0.5, 0.0001, 'React to Zoom at 2.0x -> 0.5x scale');
assertApprox(TM.getWebcamOverlayScale(2.0, false), 1.0, 0.0001, 'React to Zoom OFF -> 1.0x scale');
assertApprox(TM.getWebcamOverlayScale(1.8, true), 1 / 1.8, 0.0001, 'React to Zoom at 1.8x -> 1/1.8 scale');

// 4. Overlay Size with 56px min floor & container margin clamp
assertApprox(TM.getWebcamOverlaySizePx(1920, 1080, 40, 24, 1.0, true), 432, 0.01, '40% of 1080px = 432px at 1.0x');
assertApprox(TM.getWebcamOverlaySizePx(1920, 1080, 40, 24, 2.0, true), 216, 0.01, '40% of 1080px at 2.0x zoom = 216px');
assertApprox(TM.getWebcamOverlaySizePx(300, 200, 10, 10, 4.0, true), 56, 0.01, 'Minimum webcam overlay floor must be 56px');

// 5. Margin viewport scaling (value * containerWidth / 1920)
assertApprox(TM.scaleWebcamOverlayPixels(24, 1920), 24, 0.001, '24px margin at 1920w stays 24px');
assertApprox(TM.scaleWebcamOverlayPixels(24, 3840), 48, 0.001, '24px margin at 4K (3840w) scales to 48px');
assertApprox(TM.scaleWebcamOverlayPixels(24, 960), 12, 0.001, '24px margin at 960w scales to 12px');

// 6. 9-Point Position Anchor Grid + Custom Position
const br = TM.getWebcamOverlayPositionPx(1920, 1080, 400, 400, 24, 'bottom-right', 0, 0);
assertApprox(br.x, 1920 - 400 - 24, 0.01, 'bottom-right X');
assertApprox(br.y, 1080 - 400 - 24, 0.01, 'bottom-right Y');
const ctr = TM.getWebcamOverlayPositionPx(1920, 1080, 400, 400, 24, 'center', 0, 0);
assertApprox(ctr.x, (1920 - 400) / 2, 0.01, 'center X');
assertApprox(ctr.y, (1080 - 400) / 2, 0.01, 'center Y');
const cust = TM.getWebcamOverlayPositionPx(1920, 1080, 400, 400, 24, 'custom', 0.25, 0.75);
assertApprox(cust.x, 24 + (1920 - 400 - 48) * 0.25, 0.01, 'custom X');
assertApprox(cust.y, 24 + (1080 - 400 - 48) * 0.75, 0.01, 'custom Y');

// 7. 2-Stage Drop Shadow (Recordly shadowProfile.ts: strength = clamp(shadow * 2, 0, 1))
const sh = TM.getWebcamShadowMetrics(400, 0.30);
assertApprox(sh.strength, 0.60, 0.001, 'shadow 0.30 -> strength 0.60');
assertApprox(sh.ambient.offsetY, 400 * 0.06 * 0.60, 0.01, 'ambient offsetY');
assertApprox(sh.ambient.blur, 400 * 0.22 * 0.60, 0.01, 'ambient blur');
assertApprox(sh.ambient.alpha, 0.90 * 0.60, 0.001, 'ambient alpha');
assertApprox(sh.contact.offsetY, 400 * 0.025 * 0.60, 0.01, 'contact offsetY');
assertApprox(sh.contact.blur, 400 * 0.07 * 0.60, 0.01, 'contact blur');
assertApprox(sh.contact.alpha, 0.80 * 0.60, 0.001, 'contact alpha');

console.log('1:1 Recordly Webcam Math Parity Tests (Squircle n=4.5, Roundness, React-to-Zoom, 9-Point Grid, 2-Stage Shadow) PASSED!');
