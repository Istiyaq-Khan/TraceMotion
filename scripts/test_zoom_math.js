const assert = require('assert');

// Test zoom-compensated straight-line camera rig math
function testCameraRig() {
    const footageW = 1920;
    const footageH = 1080;
    const compW = 1920;
    const compH = 1080;
    const stageCenterX = compW / 2;
    const stageCenterY = compH / 2;
    const centerPt = [footageW / 2, footageH / 2];

    const targetZoomScale = 1.80;
    const marginPct = 12;
    const base = 1.0 - Math.min(0.4, marginPct / 100.0);
    const zMax = targetZoomScale * 100.0;
    const denom = 1.0 - (100.0 / zMax);

    // Top-right corner target (user-reported problematic corner)
    const focus = [1700, 150];

    console.log("Testing Zoom-Compensated Straight-Line Trajectory:");
    const steps = 10;
    const rigXs = [];
    const rigYs = [];

    for (let i = 0; i <= steps; i++) {
        const t = i / steps;
        const z = 100 + (zMax - 100) * t;
        const curScale = base * (z / 100.0);
        const progress = (z <= 100.01) ? 0.0 : Math.max(0.0, Math.min(1.0, (1.0 - (100.0 / z)) / denom));

        const targetFocus = [
            centerPt[0] + (focus[0] - centerPt[0]) * progress,
            centerPt[1] + (focus[1] - centerPt[1]) * progress
        ];

        const rigPos = [
            stageCenterX - targetFocus[0] * curScale,
            stageCenterY - targetFocus[1] * curScale
        ];
        rigXs.push(rigPos[0]);
        rigYs.push(rigPos[1]);

        const screenFocusX = rigPos[0] + focus[0] * curScale;
        const screenFocusY = rigPos[1] + focus[1] * curScale;
        console.log(`t=${t.toFixed(1)}: z=${z.toFixed(0)}%, progress=${progress.toFixed(3)} | Focus on screen: (${screenFocusX.toFixed(1)}, ${screenFocusY.toFixed(1)})`);
    }

    // Verify constant per-step rig velocity (zero quadratic lag/whip)
    const dx0 = rigXs[1] - rigXs[0];
    const dy0 = rigYs[1] - rigYs[0];
    for (let i = 2; i < rigXs.length; i++) {
        const dx = rigXs[i] - rigXs[i - 1];
        const dy = rigYs[i] - rigYs[i - 1];
        assert(Math.abs(dx - dx0) < 1e-6, `X velocity must remain strictly constant (got ${dx} vs ${dx0})`);
        assert(Math.abs(dy - dy0) < 1e-6, `Y velocity must remain strictly constant (got ${dy} vs ${dy0})`);
    }
    console.log("Zoom-compensated straight-line camera math verified (zero quadratic whip)!");
}

testCameraRig();
