/**
 * 1:1 Recordly Auto-Captions Math, SRT/JSON Parsing & Model Registry Unit Tests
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

// 1. Caption Scaled Font Size, Padding & Box Radius (Recordly captionStyle.ts)
assertApprox(TM.getCaptionScaledFontSize(30, 1920, 62), 30, 0.01, 'Default 30px @ 1920w/62% stays 30px');
assertApprox(TM.getCaptionScaledFontSize(30, 3840, 62), 60, 0.01, '30px scales to 60px at 4K');
assertApprox(TM.getCaptionScaledFontSize(30, 400, 40), 14, 0.01, 'Minimum caption font size floor is 14px');

const pad30 = TM.getCaptionPadding(30);
assertApprox(pad30.x, 33, 0.01, 'Caption padX = 1.1 * fs');
assertApprox(pad30.y, 23.4, 0.01, 'Caption padY = 0.78 * fs');
assertApprox(TM.getCaptionScaledRadius(17.5, 60), 35, 0.01, 'Scaled radius doubles at 60px font');

// 2. 180ms Enter/Exit Animation Curves (1:1 Recordly captionRenderer.ts)
const noneMid = TM.getCaptionAnimTransform('none', 0.5, 1.0, false);
assert(noneMid.opacity === 100 && noneMid.scale === 100 && noneMid.translateY === 0, 'none animation must stay static');

const fadeStart = TM.getCaptionAnimTransform('fade', 0.0, 1.0, false);
const fadeEnd = TM.getCaptionAnimTransform('fade', 1.0, 1.0, false);
const fadeDisappear = TM.getCaptionAnimTransform('fade', 1.0, 0.0, true);
assertApprox(fadeStart.opacity, 30, 0.01, 'fade enter at t=0 -> opacity 30% (Recordly continuous block)');
assertApprox(fadeEnd.opacity, 100, 0.01, 'fade enter at t=1 -> opacity 100%');
assertApprox(fadeDisappear.opacity, 0, 0.01, 'fade exit when willDisappear=true -> opacity 0%');

const riseStart = TM.getCaptionAnimTransform('rise', 0.0, 1.0, false);
assertApprox(riseStart.opacity, 25, 0.01, 'rise enter starts at 25% opacity');
assertApprox(riseStart.translateY, 18.0, 0.01, 'rise enter starts at +18px translateY');
assertApprox(riseStart.scale, 98.5, 0.01, 'rise enter starts at 98.5% scale');

const popStart = TM.getCaptionAnimTransform('pop', 0.0, 1.0, false);
const popEnd = TM.getCaptionAnimTransform('pop', 1.0, 1.0, false);
assertApprox(popStart.scale, 94.0, 0.01, 'pop enter starts at scale 94%');
assertApprox(popStart.translateY, 8.0, 0.01, 'pop enter starts at +8px translateY');
assertApprox(popEnd.scale, 100.0, 0.01, 'pop enter finishes at scale 100%');

// 3. SRT Parser -> Cues + Page Word Interpolation
const sampleSrt = [
    '1',
    '00:00:01,000 --> 00:00:03,000',
    'Welcome to TraceMotion Studio',
    '',
    '2',
    '00:00:03,500 --> 00:00:05,200',
    'Local Parakeet AI captions',
    ''
].join('\n');
const srtCues = TM.parseSrtToCues(sampleSrt);
assert.strictEqual(srtCues.length, 2, 'SRT parser must extract 2 cues');
assert.strictEqual(srtCues[0].startMs, 1000);
assert.strictEqual(srtCues[0].endMs, 3000);
const srtPages = TM.buildCaptionPagesFromCues(srtCues, 1920, { fontSize: 30, maxWidth: 62, maxRows: 1 });
assert(srtPages.length === 2, 'SRT cues should produce 2 single-row pages');
assert.strictEqual(srtPages[0].words.length, 4, 'Page wrapper must synthesize proportional word timings from SRT cue');
assert.strictEqual(srtPages[0].words[0].text, 'Welcome');
assert.strictEqual(srtPages[0].words[3].endMs, 3000);

// 4. JSON Parser + DP Balanced Line Wrapper Pagination
const sampleJson = JSON.stringify({
    version: 1,
    cues: [
        {
            id: 'cue-1', startMs: 0, endMs: 4000,
            text: 'This is a longer demonstration sentence that should cleanly wrap across multiple balanced pages in single row mode',
            words: 'This is a longer demonstration sentence that should cleanly wrap across multiple balanced pages in single row mode'.split(' ').map((w, i) => ({
                text: w, startMs: i * 200, endMs: i * 200 + 180, leadingSpace: i > 0
            }))
        }
    ]
});
const jsonCues = TM.parseCaptionsJsonToCues(sampleJson);
assert.strictEqual(jsonCues.length, 1);
const pages1Row = TM.buildCaptionPagesFromCues(jsonCues, 1920, { fontSize: 30, maxWidth: 62, maxRows: 1 });
const pages2Row = TM.buildCaptionPagesFromCues(jsonCues, 1920, { fontSize: 30, maxWidth: 62, maxRows: 2 });
assert(pages1Row.length >= 2, `Long sentence at maxRows=1 must paginate into multiple pages (got ${pages1Row.length})`);
assert(pages2Row.length <= pages1Row.length, 'maxRows=2 must fit in fewer or equal pages than maxRows=1');

// 5. Dual Local Runtime + Cloud API Model Registry Integrity
const parakeetModels = TM.getSttModelsForRuntime('parakeet');
const whisperModels = TM.getSttModelsForRuntime('whisper');
assert(parakeetModels.length >= 3, 'Must expose at least 3 NVIDIA Parakeet / Nemotron CPU models');
assert(whisperModels.length >= 5, 'Must expose tiny/base/small/medium/large-v3-turbo Whisper models');
assert(TM.STT_CLOUD_PROVIDERS.some(p => p.id === 'nvidia-nim'), 'Cloud providers must include NVIDIA NIM');
assert(TM.STT_CLOUD_PROVIDERS.some(p => p.id === 'openai'), 'Cloud providers must include OpenAI');
assert(TM.STT_CLOUD_PROVIDERS.some(p => p.id === 'groq'), 'Cloud providers must include Groq');
assert(TM.STT_CLOUD_PROVIDERS.some(p => p.id === 'gemini'), 'Cloud providers must include Gemini');
assert(TM.STT_CLOUD_PROVIDERS.some(p => p.id === 'custom'), 'Cloud providers must include Custom OpenAI-compatible');

console.log('1:1 Recordly Auto-Captions Math, SRT/JSON Parser, DP Wrapping & Dual-Runtime Registry Tests PASSED!');
