#!/usr/bin/env node
/**
 * TraceMotion Lucide Icon Rasterizer
 * Generates crisp 32x32 (2x Retina for 16x16 ScriptUI display) PNG icons
 * using official Lucide 24x24 SVG paths (stroke-width="2", round caps/joins).
 */
const fs = require('fs');
const path = require('path');

function loadSharp() {
    const candidates = [
        'sharp',
        process.env.SHARP_PATH || ''
    ].filter(Boolean);
    for (const mod of candidates) {
        try {
            return require(mod);
        } catch (e) {}
    }
    throw new Error('Could not load sharp. Install sharp or set SHARP_PATH.');
}

const sharp = loadSharp();
const outDir = path.resolve(__dirname, '../assets/icons');

// Official Lucide 24x24 icon paths (MIT License - https://lucide.dev)
const LUCIDE_ICONS = {
    'sliders-horizontal':
        '<line x1="21" x2="14" y1="4" y2="4"/><line x1="10" x2="3" y1="4" y2="4"/>' +
        '<line x1="21" x2="12" y1="12" y2="12"/><line x1="8" x2="3" y1="12" y2="12"/>' +
        '<line x1="21" x2="16" y1="20" y2="20"/><line x1="12" x2="3" y1="20" y2="20"/>' +
        '<line x1="14" x2="14" y1="2" y2="6"/><line x1="8" x2="8" y1="10" y2="14"/>' +
        '<line x1="16" x2="16" y1="18" y2="22"/>',
    'mouse-pointer-2':
        '<path d="M4.037 4.688a.495.495 0 0 1 .651-.651l16 6.5a.5.5 0 0 1-.063.947l-6.124 1.58a2 2 0 0 0-1.438 1.435l-1.579 6.126a.5.5 0 0 1-.947.063z"/>',
    'frame':
        '<line x1="22" x2="2" y1="6" y2="6"/><line x1="22" x2="2" y1="18" y2="18"/>' +
        '<line x1="6" x2="6" y1="2" y2="22"/><line x1="18" x2="18" y1="2" y2="22"/>',
    'video':
        '<path d="m16 13 5.223 3.482a.5.5 0 0 0 .777-.416V7.87a.5.5 0 0 0-.752-.432L16 10.5"/>' +
        '<rect x="2" y="6" width="14" height="12" rx="2"/>',
    'captions':
        '<rect width="18" height="14" x="3" y="5" rx="2" ry="2"/>' +
        '<path d="M7 15h4M15 15h2M7 11h2M13 11h4"/>',
    'download':
        '<path d="M21 15v4a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2v-4"/>' +
        '<polyline points="7 10 12 15 17 10"/><line x1="12" x2="12" y1="15" y2="3"/>',
    'trash-2':
        '<path d="M3 6h18"/><path d="M19 6v14c0 1-1 2-2 2H7c-1 0-2-1-2-2V6"/>' +
        '<path d="M8 6V4c0-1 1-2 2-2h4c1 0 2 1 2 2v2"/>' +
        '<line x1="10" x2="10" y1="11" y2="17"/><line x1="14" x2="14" y1="11" y2="17"/>',
    'sparkles':
        '<path d="M9.937 15.5A2 2 0 0 0 8.5 14.063l-6.135-1.582a.5.5 0 0 1 0-.962L8.5 9.936A2 2 0 0 0 9.937 8.5l1.582-6.135a.5.5 0 0 1 .963 0L14.063 8.5A2 2 0 0 0 15.5 9.937l6.135 1.581a.5.5 0 0 1 0 .964L15.5 14.063a2 2 0 0 0-1.437 1.437l-1.582 6.135a.5.5 0 0 1-.963 0z"/>',
    'folder-open':
        '<path d="m6 14 1.5-2.9A2 2 0 0 1 9.24 10H20a2 2 0 0 1 1.94 2.5l-1.54 6a2 2 0 0 1-1.95 1.5H4a2 2 0 0 1-2-2V5a2 2 0 0 1 2-2h3.9a2 2 0 0 1 1.69.9l.81 1.2a2 2 0 0 0 1.67.9H18a2 2 0 0 1 2 2v2"/>',
    'refresh-cw':
        '<path d="M3 12a9 9 0 0 1 9-9 9.75 9.75 0 0 1 6.74 2.74L21 8"/>' +
        '<path d="M21 3v5h-5"/>' +
        '<path d="M21 12a9 9 0 0 1-9 9 9.75 9.75 0 0 1-6.74-2.74L3 16"/>' +
        '<path d="M8 16H3v5"/>',
    'rotate-ccw':
        '<path d="M3 12a9 9 0 1 0 9-9 9.75 9.75 0 0 0-6.74 2.74L3 8"/>' +
        '<path d="M3 3v5h5"/>',
    'cpu':
        '<rect width="16" height="16" x="4" y="4" rx="2"/><rect width="6" height="6" x="9" y="9" rx="1"/>' +
        '<path d="M15 2v2"/><path d="M15 20v2"/><path d="M2 15h2"/><path d="M2 9h2"/>' +
        '<path d="M20 15h2"/><path d="M20 9h2"/><path d="M9 2v2"/><path d="M9 20v2"/>',
    'cloud':
        '<path d="M17.5 19H9a7 7 0 1 1 6.71-9h1.79a4.5 4.5 0 1 1 0 9Z"/>',
    'circle':
        '<circle cx="12" cy="12" r="9"/>',
    'squircle':
        '<path d="M12 3c7.2 0 9 1.8 9 9s-1.8 9-9 9-9-1.8-9-9 1.8-9 9-9"/>',
    'rectangle-horizontal':
        '<rect width="20" height="12" x="2" y="6" rx="2"/>',
    'square':
        '<rect width="18" height="18" x="3" y="3" rx="1"/>',
    'pill':
        '<rect width="20" height="12" x="2" y="6" rx="6"/>',
    'flip-horizontal-2':
        '<path d="m3 7 5 5-5 5V7"/><path d="m21 7-5 5 5 5V7"/>' +
        '<path d="M12 20v2"/><path d="M12 14v2"/><path d="M12 8v2"/><path d="M12 2v2"/>',
    'zoom-in':
        '<circle cx="11" cy="11" r="8"/><line x1="21" x2="16.65" y1="21" y2="16.65"/>' +
        '<line x1="11" x2="11" y1="8" y2="14"/><line x1="8" x2="14" y1="11" y2="11"/>',
    'check-circle-2':
        '<circle cx="12" cy="12" r="10"/><path d="m9 12 2 2 4-4"/>',
    'alert-circle':
        '<circle cx="12" cy="12" r="10"/><line x1="12" x2="12" y1="8" y2="12"/>' +
        '<line x1="12" x2="12.01" y1="16" y2="16"/>'
};

const PALETTES = {
    white: '#FFFFFF',
    slate: '#CBD5E1',
    accent: '#60A5FA',
    emerald: '#34D399',
    danger: '#FCA5A5'
};

async function run() {
    fs.mkdirSync(outDir, { recursive: true });
    let count = 0;

    for (const [name, inner] of Object.entries(LUCIDE_ICONS)) {
        for (const [variant, stroke] of Object.entries(PALETTES)) {
            const svg =
                `<svg xmlns="http://www.w3.org/2000/svg" width="32" height="32" viewBox="0 0 24 24" ` +
                `fill="none" stroke="${stroke}" stroke-width="2" stroke-linecap="round" stroke-linejoin="round">` +
                `${inner}</svg>`;
            const dest = path.join(outDir, `${name}_${variant}.png`);
            await sharp(Buffer.from(svg), { density: 192 })
                .resize(32, 32)
                .png()
                .toFile(dest);
            count++;
        }
    }
    console.log(`Generated ${count} Lucide 2x PNG icons in ${outDir}`);
}

run().catch((err) => {
    console.error(err);
    process.exit(1);
});
