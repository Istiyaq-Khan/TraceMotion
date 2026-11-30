const fs = require('fs');
const path = require('path');
const assert = require('assert');

const jsxPath = path.resolve(__dirname, '../after-effects-importer/TraceMotionImporter.jsx');
const aeDir = path.resolve(__dirname, '../after-effects-importer');
const code = fs.readFileSync(jsxPath, 'utf8');

assert(!code.includes('D:/all my code') && !code.includes('D:\\\\all my code'), 'TraceMotionImporter.jsx must not contain hardcoded developer workspace paths');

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
    const initW = bounds ? (bounds[2] - bounds[0]) : 120;
    const initH = bounds ? (bounds[3] - bounds[1]) : 22;
    const ctrl = {
        type: type,
        text: text || "",
        value: 0,
        visible: true,
        bounds: bounds ? bounds.slice() : [0, 0, initW, initH],
        preferredSize: makeDimension(initW, initH),
        minimumSize: makeDimension(40, 18),
        maximumSize: makeDimension(4000, 4000),
        size: makeDimension(initW, initH),
        margins: [0, 0, 0, 0],
        spacing: 4,
        orientation: 'column',
        children: [],
        graphics: {
            font: {},
            newBrush: () => ({}),
            newPen: () => ({}),
            measureString: (s) => [String(s || "").length * 6, 18],
            drawString: () => {},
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
        notify: function () {},
        add: function (childType, childBounds, childText) {
            const c = makeControl(childType, childBounds, childText);
            ctrl.children.push(c);
            return c;
        }
    };

    ctrl.layout = {
        layout: function () {
            // Simulate ScriptUI propagating container preferredSize/children heights
            let yCursor = 0;
            let maxW = ctrl.preferredSize[0] || 120;
            for (const ch of ctrl.children) {
                if (ch.visible === false) continue;
                if (ch.layout) ch.layout.layout();
                const cw = ch.preferredSize[0] || 120;
                const chH = ch.preferredSize[1] || 20;
                if (ctrl.orientation === 'column') {
                    ch.bounds = [0, yCursor, cw, yCursor + chH];
                    ch.size = makeDimension(cw, chH);
                    yCursor += chH + (typeof ctrl.spacing === 'number' ? ctrl.spacing : 4);
                    if (cw > maxW) maxW = cw;
                }
            }
            if (ctrl.orientation === 'column' && ctrl.children.length > 0) {
                ctrl.preferredSize = makeDimension(ctrl.preferredSize[0] || maxW, Math.max(24, yCursor));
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
    return {
        name: path.basename(cleanPath),
        fsName: cleanPath,
        exists: exists,
        parent: null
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
        parent: (parentDir && parentDir !== cleanDir) ? makeMockFolder(parentDir) : null
    };
}

const mockFileCtor = function (name) { return makeMockFile(name); };
const mockFolderCtor = function (name) { return makeMockFolder(name); };
mockFolderCtor.current = makeMockFolder(aeDir);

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
        newFont: function () { return {}; },
        newImage: function () { return {}; }
    },
    Panel: function () {},
    Window: function (type, title, bounds) {
        return makeControl('window', bounds || [0, 0, 350, 650], title);
    },
    app: { project: null },
    $: { os: "Windows 11", global: {} }
};

// Verify strict ES3 execution and responsive panel layout across narrow, medium, and wide widths
const fn = new Function('thisObj', 'window', 'app', 'Panel', 'Window', 'ScriptUI', 'File', 'Folder', '$', code);
const exported = fn.call(
    mockPanel,
    mockPanel,
    mockContext,
    mockContext.app,
    mockContext.Panel,
    mockContext.Window,
    mockContext.ScriptUI,
    mockContext.File,
    mockContext.Folder,
    mockContext.$
);

const TM = mockContext.$.global.TraceMotion || exported;
const win = TM.buildUI(mockPanel);
assert(win && typeof win._layoutResponsive === 'function', 'Panel should expose _layoutResponsive');

// Test text centering calculation (Windows leading compensation)
const tabTextPos = TM.computeCenteredTextPosition([40, 18], 0, 0, 100, 28, 'center', false);
assert(tabTextPos[0] === 30, `Tab X should be horizontally centered (got ${tabTextPos[0]})`);
assert(tabTextPos[1] <= 3 && tabTextPos[1] >= -1, `Windows tab Y must compensate top leading so text sits vertically centered (got ${tabTextPos[1]})`);

const pillTextPos = TM.computeCenteredTextPosition([80, 16], 6, 5, 100, 20, 'center', false);
assert(pillTextPos[1] <= 5 && pillTextPos[1] >= 2, `Preview pill Y must compensate top leading (got ${pillTextPos[1]})`);

// Test responsive widths: Narrow (250), Standard (350), Medium (480), Just-Below-Wide (559), Wide (740)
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
        const frameW = refs.tabFrame.bounds[2] - refs.tabFrame.bounds[0];
        assert(Math.abs(frameW - vpW) <= 2, `At width ${w}, tabFrame width (${frameW}) must match scrollViewport width (${vpW})`);
        assert(refs.bgDropdown.preferredSize[0] >= vpW - 4, `At width ${w}, bgDropdown (${refs.bgDropdown.preferredSize[0]}) must fill vpW (${vpW})`);
        assert(refs.tileRow1.preferredSize[0] >= vpW - 4, `At width ${w}, tileRow1 must fill vpW`);
        assert(refs.radSlider.preferredSize[0] > 60, `At width ${w}, radSlider must expand (got ${refs.radSlider.preferredSize[0]})`);

        win._selectTab('setup');
        win._layoutResponsive();
        const vpWSetup = refs.scrollViewport.bounds[2] - refs.scrollViewport.bounds[0];
        assert(refs.autoCard.preferredSize[0] >= vpWSetup - 4, `At width ${w}, autoCard (${refs.autoCard.preferredSize[0]}) must fill setup viewport (${vpWSetup})`);
        assert(refs.zDepthSlider.preferredSize[0] > 60, `At width ${w}, zDepthSlider must expand`);

        win._selectTab('cursor');
        win._layoutResponsive();
        const vpWCursor = refs.scrollViewport.bounds[2] - refs.scrollViewport.bounds[0];
        assert(refs.cursorDropdown.preferredSize[0] >= vpWCursor - 4, `At width ${w}, cursorDropdown must fill cursor viewport`);
        assert(refs.chkVectorSvg && refs.chkVectorSvg.preferredSize[0] >= vpWCursor - 4, `At width ${w}, chkVectorSvg must fill cursor viewport`);
    } else {
        assert(refs.tabBar.visible === false, 'Tab bar must hide in wide 2-column mode');
        assert(refs.tabSetup.visible && refs.tabCursor.visible && refs.tabFrame.visible, 'All 3 sections visible in wide mode');
        const setupW = refs.tabSetup.bounds[2] - refs.tabSetup.bounds[0];
        const frameW = refs.tabFrame.bounds[2] - refs.tabFrame.bounds[0];
        assert(setupW >= 250 && frameW >= 250, `Wide columns must expand cleanly (setup=${setupW}, frame=${frameW})`);
        assert(refs.bgDropdown.preferredSize[0] === frameW, 'Wide bgDropdown must match right column width');
    }
}

// Test 13-state cursor pack file resolution (.png and .svg) and animated wallpaper lookup
const all13States = [
    'arrow', 'pointer', 'text', 'crosshair',
    'open-hand', 'closed-hand', 'resize-ew', 'resize-ns',
    'resize-nwse', 'resize-nesw', 'not-allowed', 'wait', 'help'
];
for (const pack of ['tahoe', 'macos', 'windows11']) {
    for (const st of all13States) {
        const pngFile = TM.getCursorAssetFile(pack, st, false);
        assert(pngFile && pngFile.exists && pngFile.name.endsWith('.png'), `Missing PNG for ${pack}/${st}: ${pngFile && pngFile.fsName}`);
        const svgFile = TM.getCursorAssetFile(pack, st, true);
        assert(svgFile && svgFile.exists && svgFile.name.endsWith('.svg'), `Missing SVG for ${pack}/${st}: ${svgFile && svgFile.fsName}`);
    }
}
const customSvg = TM.getCursorAssetFile('custom', 'arrow', true);
assert(customSvg && customSvg.exists && customSvg.name === 'minimal-cursor.svg', 'Figma Minimal SVG cursor must resolve');

const wispyWp = TM.getWallpaperAssetFile('wispysky.mp4');
assert(wispyWp && wispyWp.exists && wispyWp.name === 'wispysky.mp4', 'wispysky.mp4 video wallpaper must resolve cleanly');
assert(TM.RECORDLY_WALLPAPERS.some(w => w.id === 'wispysky' && w.isVideo === true), 'RECORDLY_WALLPAPERS must include wispysky motion entry');

// Test compact short height (310x320)
win.size = makeDimension(310, 320);
win.bounds = [0, 0, 310, 320];
win._selectTab('setup');
win._layoutResponsive();
assert((win._refs.previewCanvas.bounds[3] - win._refs.previewCanvas.bounds[1]) === 38, 'Short dock must compact preview canvas to 38px');

console.log('ES3 Execution, Text Centering, 13-State Cursors, Video Wallpaper & Responsive Layout Tests passed successfully!');
