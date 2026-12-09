const fs = require('fs');
const path = require('path');
const os = require('os');
const assert = require('assert');
const { loadBundledExtendScript, assertStrictEs3AndCleanPaths } = require('./lib_load_jsx');

const jsxPath = path.resolve(__dirname, '../after-effects-importer/TraceMotionImporter.jsx');
const aeDir = path.resolve(__dirname, '../after-effects-importer');
const { code, loadedFiles } = loadBundledExtendScript(jsxPath);

assert(loadedFiles.length >= 14, `Expected entry point + 13 .jsxinc modules (loaded ${loadedFiles.length})`);
assertStrictEs3AndCleanPaths(loadedFiles);

function makeDimension(w, h) {
    const arr = [w, h];
    Object.defineProperty(arr, 'width', {
        get: () => arr[0],
        set: (v) => { arr[0] = v; },
        enumerable: true,
        configurable: true
    });
    Object.defineProperty(arr, 'height', {
        get: () => arr[1],
        set: (v) => { arr[1] = v; },
        enumerable: true,
        configurable: true
    });
    return arr;
}

function makeControl(type, bounds, text) {
    const hasExplicitBounds = Array.isArray(bounds) && bounds.length === 4;
    const initW = hasExplicitBounds ? (bounds[2] - bounds[0]) : -1;
    const initH = hasExplicitBounds ? (bounds[3] - bounds[1]) : -1;
    const drawLog = [];
    const ctrl = {
        type: type,
        text: text || "",
        value: 0,
        visible: true,
        enabled: true,
        items: [],
        selection: null,
        bounds: hasExplicitBounds ? bounds.slice() : undefined,
        preferredSize: makeDimension(initW, initH),
        minimumSize: makeDimension(40, 18),
        maximumSize: makeDimension(4000, 4000),
        // Mirror real AE 2020 ScriptUI: controls without explicit bounds start with size === undefined before layout!
        size: hasExplicitBounds ? makeDimension(initW, initH) : undefined,
        margins: [0, 0, 0, 0],
        spacing: 4,
        orientation: 'column',
        children: [],
        _drawLog: drawLog,
        graphics: {
            font: {},
            BrushType: { SOLID_COLOR: 1 },
            PenType: { SOLID_COLOR: 1 },
            newBrush: () => ({}),
            newPen: () => ({}),
            // Simulate Windows AE 2020 returning different raw heights for strings with vs without descenders
            measureString: (s) => {
                const str = String(s || "");
                const hasDesc = /[gjpqy]/.test(str);
                return [str.length * 6, hasDesc ? 18 : 14];
            },
            drawString: (s, pen, x, y) => { drawLog.push({ text: s, x: x, y: y }); },
            drawImage: () => {},
            newPath: () => {},
            moveTo: () => {},
            lineTo: () => {},
            closePath: () => {},
            fillPath: () => {},
            strokePath: () => {},
            rectPath: () => {},
            ellipsePath: () => {}
        },
        addEventListener: function () {},
        notify: function (evName) {
            if (evName === 'onDraw' && typeof ctrl.onDraw === 'function') {
                ctrl.onDraw();
            }
        },
        update: function () {},
        removeAll: function () {
            ctrl.items = [];
            ctrl.selection = null;
        },
        add: function (childType, childBounds, childText) {
            if (childType === 'item') {
                const it = { text: String(childBounds || ''), index: ctrl.items.length };
                ctrl.items.push(it);
                return it;
            }
            const c = makeControl(childType, childBounds, childText);
            if (childType === 'dropdownlist' && Array.isArray(childText)) {
                for (let i = 0; i < childText.length; i++) {
                    c.items.push({ text: childText[i], index: i });
                }
            }
            ctrl.children.push(c);
            return c;
        }
    };

    Object.defineProperty(ctrl, 'selection', {
        get: () => ctrl._sel || null,
        set: (v) => {
            if (typeof v === 'number') {
                ctrl._sel = ctrl.items[v] || { index: v, text: '' };
            } else {
                ctrl._sel = v;
            }
        },
        enumerable: true,
        configurable: true
    });

    ctrl.layout = {
        layout: function () {
            const maxAllowedH = (ctrl.maximumSize && ctrl.maximumSize[1] >= 0) ? ctrl.maximumSize[1] : 4000;
            if (maxAllowedH === 0) {
                ctrl.preferredSize = makeDimension(ctrl.preferredSize[0] > 0 ? ctrl.preferredSize[0] : 120, 0);
                ctrl.bounds = [0, 0, ctrl.preferredSize[0], 0];
                ctrl.size = makeDimension(ctrl.preferredSize[0], 0);
                return;
            }
            const mPad = (typeof ctrl.margins === 'number') ? ctrl.margins * 2 : (Array.isArray(ctrl.margins) ? (ctrl.margins[1] + ctrl.margins[3]) : 0);
            let yCursor = (typeof ctrl.margins === 'number') ? ctrl.margins : (Array.isArray(ctrl.margins) ? ctrl.margins[1] : 0);
            let maxW = (ctrl.preferredSize && ctrl.preferredSize[0] > 0) ? ctrl.preferredSize[0] : 120;
            for (const ch of ctrl.children) {
                if (ch.visible === false) continue;
                if (ch.layout && ch.children.length > 0) ch.layout.layout();
                const chMaxH = (ch.maximumSize && ch.maximumSize[1] >= 0) ? ch.maximumSize[1] : 4000;
                const cw = (ch.preferredSize && ch.preferredSize[0] > 0) ? ch.preferredSize[0] : 120;
                const chH = chMaxH === 0 ? 0 : ((ch.preferredSize && ch.preferredSize[1] >= 0) ? ch.preferredSize[1] : 20);
                if (ctrl.orientation === 'column') {
                    ch.bounds = [0, yCursor, cw, yCursor + chH];
                    ch.size = makeDimension(cw, chH);
                    if (chH > 0) {
                        yCursor += chH + (typeof ctrl.spacing === 'number' ? ctrl.spacing : 4);
                    }
                    if (cw > maxW) maxW = cw;
                } else {
                    ch.bounds = [0, 0, cw, chH];
                    ch.size = makeDimension(cw, chH);
                }
            }
            if (ctrl.orientation === 'column' && ctrl.children.length > 0) {
                const totalH = Math.min(maxAllowedH, Math.max(24, yCursor + Math.round(mPad * 0.5)));
                ctrl.preferredSize = makeDimension((ctrl.preferredSize && ctrl.preferredSize[0] > 0) ? ctrl.preferredSize[0] : maxW, totalH);
            }
        },
        resize: function () {}
    };
    return ctrl;
}

const mockPanel = makeControl('panel', [0, 0, 350, 650], 'TraceMotion Studio');
mockPanel.toString = () => '[object Panel]';

function makeMockFile(filePath) {
    const cleanPath = String(filePath || '');
    const exists = fs.existsSync(cleanPath) && fs.statSync(cleanPath).isFile();
    const parentDir = cleanPath ? path.dirname(cleanPath) : '';
    return {
        name: path.basename(cleanPath),
        fsName: cleanPath,
        exists: exists,
        parent: (parentDir && parentDir !== cleanPath) ? makeMockFolder(parentDir) : null,
        open: function () { return false; },
        read: function () { return ''; },
        write: function () {},
        close: function () {}
    };
}

function makeMockFolder(dirPath) {
    const cleanDir = String(dirPath || '');
    const exists = fs.existsSync(cleanDir) && fs.statSync(cleanDir).isDirectory();
    const parentDir = cleanDir ? path.dirname(cleanDir) : '';
    return {
        name: path.basename(cleanDir),
        fsName: cleanDir,
        exists: exists,
        parent: (parentDir && parentDir !== cleanDir) ? makeMockFolder(parentDir) : null,
        create: function () { fs.mkdirSync(cleanDir, { recursive: true }); return true; },
        getFiles: function () {
            if (!exists) return [];
            return fs.readdirSync(cleanDir).map(n => {
                const full = path.join(cleanDir, n);
                return fs.statSync(full).isDirectory() ? makeMockFolder(full) : makeMockFile(full);
            });
        }
    };
}

const tmpAppData = fs.mkdtempSync(path.join(os.tmpdir(), 'tm-es3-test-'));
const mockFileCtor = function (name) { return makeMockFile(name); };
const mockFolderCtor = function (name) { return makeMockFolder(name); };
mockFolderCtor.current = makeMockFolder(aeDir);
mockFolderCtor.userData = makeMockFolder(tmpAppData);

const mockContext = {
    Array: Array,
    Math: Math,
    String: String,
    Number: Number,
    Boolean: Boolean,
    RegExp: RegExp,
    Date: Date,
    JSON: JSON,
    File: mockFileCtor,
    Folder: mockFolderCtor,
    ScriptUI: {
        BrushType: { SOLID_COLOR: 1 },
        PenType: { SOLID_COLOR: 1 },
        FontStyle: { REGULAR: 0, BOLD: 1, ITALIC: 2, BOLDITALIC: 3 },
        newFont: function (name, style, size) { return { name: name, style: style, size: size }; },
        newImage: function () { return {}; }
    },
    Panel: function () {},
    Window: function (type, title, bounds) {
        return makeControl('window', bounds || [0, 0, 350, 650], title);
    },
    app: { project: null },
    $: { os: "Windows 11", global: {}, fileName: jsxPath, getenv: () => "" }
};

const fn = new Function('thisObj', 'window', 'app', 'Panel', 'Window', 'ScriptUI', 'File', 'Folder', '$', code);
const exported = fn.call(
    mockPanel, mockPanel, mockContext, mockContext.app, mockContext.Panel,
    mockContext.Window, mockContext.ScriptUI, mockContext.File, mockContext.Folder, mockContext.$
);

const TM = mockContext.$.global.TraceMotion || exported;
const win = TM.buildUI(mockPanel);
assert(win && typeof win._layoutResponsive === 'function', 'Panel should expose _layoutResponsive');

// 1. Test text centering calculation (Windows leading compensation)
const tabTextPos = TM.computeCenteredTextPosition([40, 18], 0, 0, 100, 28, 'center', false);
assert(tabTextPos[0] === 30, `Tab X should be horizontally centered (got ${tabTextPos[0]})`);
assert(tabTextPos[1] <= 3 && tabTextPos[1] >= -1, `Windows tab Y must compensate top leading (got ${tabTextPos[1]})`);

// 2. Test responsive widths across ALL 5 tabs: Setup, Cursor, Frame, Webcam, Captions
const widths = [250, 350, 480, 559, 740];
for (const w of widths) {
    win.size = makeDimension(w, 650);
    win.bounds = [0, 0, w, 650];
    win._selectTab('frame');
    win._layoutResponsive();

    const refs = win._refs;
    const vpW = refs.scrollViewport.bounds[2] - refs.scrollViewport.bounds[0];
    const isWide = w >= 560;

    if (!isWide) {
        assert(refs.tabButtons.length === 5, 'Must render 5 navigation tabs (Setup, Cursor, Frame, Webcam, Captions)');
        const frameW = refs.tabFrame.bounds[2] - refs.tabFrame.bounds[0];
        assert(Math.abs(frameW - vpW) <= 2, `At width ${w}, tabFrame width (${frameW}) must match scrollViewport width (${vpW})`);
        assert(refs.bgDropdown.preferredSize[0] >= vpW - 4, `At width ${w}, bgDropdown must fill vpW`);
        assert(refs.tileRow1.preferredSize[0] >= vpW - 4, `At width ${w}, tileRow1 must fill vpW`);
        assert(refs.radSlider.preferredSize[0] > 60, `At width ${w}, radSlider must expand`);

        win._selectTab('setup');
        win._layoutResponsive();
        const vpWSetup = refs.scrollViewport.bounds[2] - refs.scrollViewport.bounds[0];
        assert(refs.srcCard.preferredSize[0] >= vpWSetup - 4 && refs.srcCard.bounds && (refs.srcCard.bounds[3] - refs.srcCard.bounds[1]) > 40, `At width ${w}, srcCard must render visibly with non-collapsed height`);
        assert(refs.autoCard.preferredSize[0] >= vpWSetup - 4 && refs.autoCard.bounds && (refs.autoCard.bounds[3] - refs.autoCard.bounds[1]) > 60, `At width ${w}, autoCard must fill setup viewport with non-collapsed height`);
        assert(refs.zDepthSlider.preferredSize[0] > 60, `At width ${w}, zDepthSlider must expand`);

        win._selectTab('cursor');
        win._layoutResponsive();
        const vpWCursor = refs.scrollViewport.bounds[2] - refs.scrollViewport.bounds[0];
        assert(refs.cursorDropdown.preferredSize[0] >= vpWCursor - 4, `At width ${w}, cursorDropdown must fill cursor viewport`);
        assert(refs.chkVectorSvg && refs.chkVectorSvg.preferredSize[0] >= vpWCursor - 4, `At width ${w}, chkVectorSvg must fill cursor viewport`);

        win._selectTab('webcam');
        win._layoutResponsive();
        const vpWWb = refs.scrollViewport.bounds[2] - refs.scrollViewport.bounds[0];
        const wbW = refs.tabWebcam.bounds[2] - refs.tabWebcam.bounds[0];
        assert(Math.abs(wbW - vpWWb) <= 2, `At width ${w}, tabWebcam width (${wbW}) must match viewport (${vpWWb})`);
        assert(refs.wbSrcCard && refs.wbSrcCard.bounds && (refs.wbSrcCard.bounds[3] - refs.wbSrcCard.bounds[1]) > 35, `At width ${w}, wbSrcCard must render visibly`);
        assert(refs.wbAnimCard && refs.wbAnimCard.bounds && (refs.wbAnimCard.bounds[3] - refs.wbAnimCard.bounds[1]) > 60, `At width ${w}, wbAnimCard must render visibly`);
        assert(refs.wbWidthSlider.preferredSize[0] > 40, `At width ${w}, wbWidthSlider must expand`);

        win._selectTab('captions');
        win._layoutResponsive();
        const vpWCap = refs.scrollViewport.bounds[2] - refs.scrollViewport.bounds[0];
        const capW = refs.tabCaptions.bounds[2] - refs.tabCaptions.bounds[0];
        assert(Math.abs(capW - vpWCap) <= 2, `At width ${w}, tabCaptions width (${capW}) must match viewport (${vpWCap})`);
        assert(refs.engCard && refs.engCard.bounds && (refs.engCard.bounds[3] - refs.engCard.bounds[1]) > 80, `At width ${w}, engCard must render visibly`);
        assert(refs.styleCard && refs.styleCard.bounds && (refs.styleCard.bounds[3] - refs.styleCard.bounds[1]) > 80, `At width ${w}, styleCard must render visibly`);
        assert(refs.modelActionBtn.preferredSize[0] >= vpWCap - 24, `At width ${w}, Download/Delete button must fill captions card`);
    } else {
        assert(refs.tabBar.visible === false, 'Tab bar must hide in wide 2-column mode');
        assert(refs.tabSetup.visible && refs.tabCursor.visible && refs.tabFrame.visible && refs.tabWebcam.visible && refs.tabCaptions.visible, 'All 5 sections visible in wide mode');
        const setupW = refs.tabSetup.bounds[2] - refs.tabSetup.bounds[0];
        const frameW = refs.tabFrame.bounds[2] - refs.tabFrame.bounds[0];
        assert(setupW >= 250 && frameW >= 250, `Wide columns must expand cleanly (setup=${setupW}, frame=${frameW})`);
        assert(refs.bgDropdown.preferredSize[0] === frameW, 'Wide bgDropdown must match right column width');
    }
}

// 3. Test Captions Download -> Delete dynamic button transition on local disk presence
const parakeetModel = TM.getSttModelById('parakeet-tdt-0.6b-v3-int8');
assert(parakeetModel && parakeetModel.runtime === 'parakeet', 'Default Parakeet model must be registered');
assert(TM.isLocalSttModelDownloaded(parakeetModel.id) === false, 'Model must start not-downloaded in fresh temp dir');
assert(win._refs.modelActionBtn._label.indexOf('Download Model') === 0, 'Uninstalled model must show Download Model button');
assert(win._refs.modelActionBtn._iconName === 'download', 'Uninstalled model button must use Lucide download icon');
assert(win._refs.btnGenCap.enabled === false, 'Generate Captions must be disabled until local model is downloaded');

// Simulate downloaded Parakeet ONNX files on disk
const mockModelDir = TM.getSttModelLocalPath(parakeetModel.id);
fs.mkdirSync(mockModelDir, { recursive: true });
fs.writeFileSync(path.join(mockModelDir, 'tokens.txt'), 'a\nb\n');
fs.writeFileSync(path.join(mockModelDir, 'encoder.int8.onnx'), Buffer.alloc(16));
win._captionsTab.refreshModelState();

assert(TM.isLocalSttModelDownloaded(parakeetModel.id) === true, 'Model with tokens.txt + .onnx must detect as downloaded');
assert(win._refs.modelActionBtn._label.indexOf('Delete Model') === 0, 'Downloaded model must automatically switch button to Delete Model');
assert(win._refs.modelActionBtn._iconName === 'trash-2', 'Downloaded model button must switch to Lucide trash-2 icon');
assert(win._refs.modelActionBtn._tone === 'danger', 'Downloaded model button must use danger tone');
assert(win._refs.btnGenCap.enabled === true, 'Generate Captions must enable once local model is downloaded');

// Simulate deletion
fs.rmSync(mockModelDir, { recursive: true, force: true });
win._captionsTab.refreshModelState();
assert(win._refs.modelActionBtn._label.indexOf('Download Model') === 0, 'After deletion, button must revert to Download Model');

// 4. Test Lucide 2x PNG icon pack assets on disk
const requiredIcons = [
    'sliders-horizontal', 'mouse-pointer-2', 'frame', 'video', 'captions',
    'download', 'trash-2', 'sparkles', 'refresh-cw', 'rotate-ccw',
    'circle', 'squircle', 'rectangle-horizontal', 'square', 'pill', 'folder-open'
];
for (const iconName of requiredIcons) {
    const iconPng = path.join(aeDir, 'assets', 'icons', `${iconName}_white.png`);
    assert(fs.existsSync(iconPng), `Missing Lucide 2x PNG icon: ${iconPng}`);
}

// 5. Test 13-state cursor pack & animated wallpaper lookup
const all13States = [
    'arrow', 'pointer', 'text', 'crosshair', 'open-hand', 'closed-hand',
    'resize-ew', 'resize-ns', 'resize-nwse', 'resize-nesw', 'not-allowed', 'wait', 'help'
];
for (const pack of ['tahoe', 'macos', 'windows11']) {
    for (const st of all13States) {
        const pngFile = TM.getCursorAssetFile(pack, st, false);
        assert(pngFile && pngFile.exists && pngFile.name.endsWith('.png'), `Missing PNG for ${pack}/${st}`);
        const svgFile = TM.getCursorAssetFile(pack, st, true);
        assert(svgFile && svgFile.exists && svgFile.name.endsWith('.svg'), `Missing SVG for ${pack}/${st}`);
    }
}
const wispyWp = TM.getWallpaperAssetFile('wispysky.mp4');
assert(wispyWp && wispyWp.exists && wispyWp.name === 'wispysky.mp4', 'wispysky.mp4 video wallpaper must resolve');

// 6. Compact short dock (310x320)
win.size = makeDimension(310, 320);
win.bounds = [0, 0, 310, 320];
win._selectTab('setup');
win._layoutResponsive();
assert((win._refs.previewCanvas.bounds[3] - win._refs.previewCanvas.bounds[1]) === 38, 'Short dock must compact preview canvas to 38px');

// 7. Verify consistent button baseline Y across descender ("Update") vs non-descender ("Reset") labels
win._refs.btnUpdate._drawLog.length = 0;
win._refs.btnReset._drawLog.length = 0;
win._refs.btnUpdate.notify('onDraw');
win._refs.btnReset.notify('onDraw');
assert(win._refs.btnUpdate._drawLog.length === 1 && win._refs.btnReset._drawLog.length === 1, 'Update and Reset buttons must draw labels cleanly');
assert(
    win._refs.btnUpdate._drawLog[0].y === win._refs.btnReset._drawLog[0].y,
    `Update (${win._refs.btnUpdate._drawLog[0].y}) and Reset (${win._refs.btnReset._drawLog[0].y}) must share identical vertical baseline`
);

// 8. Verify Setup accordion toggle & Captions Local <-> Cloud switching never crash
win._refs.setupCtrls.accBtn.onClick();
assert(win._state.accExpanded === true, 'Setup accordion should expand cleanly');
win._refs.setupCtrls.accBtn.onClick();
assert(win._state.accExpanded === false, 'Setup accordion should collapse cleanly');

win._selectTab('captions');
win._refs.engDropdown.selection = 2; // Cloud API
win._refs.engDropdown.onChange();
assert(win._state.capRuntime === 'cloud' && win._refs.cloudGrp.visible === true && win._refs.localGrp.visible === false, 'Captions Cloud toggle should show cloudGrp');
win._refs.engDropdown.selection = 0; // Parakeet
win._refs.engDropdown.onChange();
assert(win._state.capRuntime === 'parakeet' && win._refs.localGrp.visible === true && win._refs.cloudGrp.visible === false, 'Captions Local toggle should restore localGrp');

fs.rmSync(tmpAppData, { recursive: true, force: true });
console.log(`ES3 Modular Bundle (${loadedFiles.length} files), 5-Tab Responsive Layout, AE 2020 Pre-Layout Guards, Lucide Icons & Download->Delete State Tests PASSED!`);
