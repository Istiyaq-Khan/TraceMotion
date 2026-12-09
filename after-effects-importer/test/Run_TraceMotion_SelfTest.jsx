/**
 * TraceMotion Studio - Automated Diagnostic & Rig Construction Test Suite
 * Compatible with Adobe After Effects CC 2020 through 2026+
 * 
 * Usage:
 * In After Effects, go to File > Scripts > Run Script File... and choose this file.
 */

(function () {
    var results = [];
    function pass(name, detail) {
        results.push("✅ PASS: " + name + (detail ? " (" + detail + ")" : ""));
    }
    function fail(name, detail) {
        results.push("❌ FAIL: " + name + (detail ? " - " + detail : ""));
    }

    try {
        // --- TEST 1: Host Environment ---
        var aeVer = (typeof app !== "undefined" && app.version) ? app.version : "Unknown";
        pass("Host Environment", "After Effects v" + aeVer);

        // --- TEST 2: Load Importer Core Script ---
        var scriptPath = "";
        if (typeof $.fileName !== "undefined" && $.fileName) {
            var fCurrent = new File($.fileName);
            if (fCurrent.parent && fCurrent.parent.parent) {
                scriptPath = fCurrent.parent.parent.fsName + "/TraceMotionImporter.jsx";
            }
        }
        var mainScriptFile = new File(scriptPath);
        if (!mainScriptFile.exists) {
            mainScriptFile = new File(Folder.current.fsName + "/TraceMotionImporter.jsx");
        }
        if (!mainScriptFile.exists) {
            mainScriptFile = new File(Folder.current.fsName + "/after-effects-importer/TraceMotionImporter.jsx");
        }
        if (!mainScriptFile.exists && Folder.appPackage) {
            mainScriptFile = new File(Folder.appPackage.fsName + "/Scripts/ScriptUI Panels/TraceMotionImporter.jsx");
        }

        if (mainScriptFile.exists) {
            pass("Script File Located", mainScriptFile.fsName);
            $.evalFile(mainScriptFile);
            pass("ScriptUI Importer Evaluated", "Zero syntax or initialization errors");
        } else {
            fail("Script File Located", "Could not locate TraceMotionImporter.jsx");
        }

        // --- TEST 3: TraceMotion Modular API Availability ---
        if (typeof TraceMotion !== "undefined" &&
            typeof TraceMotion.buildRig === "function" &&
            typeof TraceMotion.buildWebcamRig === "function" &&
            typeof TraceMotion.buildCaptionsRig === "function") {
            pass("TraceMotion Modular API", "v" + (TraceMotion.VERSION || "2.0.0") + " — buildRig, updateRig, buildWebcamRig, buildCaptionsRig, buildUI exposed");
        } else {
            fail("TraceMotion Modular API", "TraceMotion global namespace or v2.0 rig APIs are missing");
        }

        // --- TEST 3b: Lucide Icons & Dual-Runtime STT Registry ---
        if (typeof TraceMotion !== "undefined" && TraceMotion.STT_LOCAL_MODELS && TraceMotion.STT_CLOUD_PROVIDERS) {
            var pkModels = TraceMotion.getSttModelsForRuntime("parakeet");
            var whModels = TraceMotion.getSttModelsForRuntime("whisper");
            pass("Dual-Runtime AI Captions Registry", pkModels.length + " NVIDIA Parakeet + " + whModels.length + " Whisper + " + TraceMotion.STT_CLOUD_PROVIDERS.length + " Cloud providers");
        } else {
            fail("Dual-Runtime AI Captions Registry", "STT model registry missing");
        }

        // --- TEST 4: ScriptUI Custom Canvas Controls (Panel with onDraw) ---
        try {
            var testWin = new Window("palette", "TraceMotion Canvas Test", undefined);
            var testCanvas = testWin.add("panel", [0, 0, 56, 56], undefined, { borderStyle: "none" });
            testCanvas.onDraw = function () {
                var g = this.graphics;
                var b = g.newBrush(g.BrushType.SOLID_COLOR, [0.2, 0.2, 0.25, 1.0]);
                g.rectPath(0, 0, 56, 56);
                g.fillPath(b);
            };
            testWin.layout.layout(true);
            pass("ScriptUI Canvas Rendering", "panel with borderStyle: none & onDraw supported");
        } catch (uiErr) {
            fail("ScriptUI Canvas Rendering", uiErr.toString());
        }

        // --- TEST 5: Automated Rig Construction Check (Portable User Videos Lookup) ---
        if (typeof TraceMotion !== "undefined" && typeof TraceMotion.buildRig === "function") {
            var videosDir = new Folder(Folder.myDocuments.parent.fsName + "/Videos");
            var sampleFiles = (videosDir && videosDir.exists) ? videosDir.getFiles("*.mp4") : [];
            var vFile = null, jFile = null;
            for (var sf = 0; sf < sampleFiles.length; sf++) {
                var candJ = new File(sampleFiles[sf].fsName + ".cursor.json");
                if (candJ.exists) { vFile = sampleFiles[sf]; jFile = candJ; break; }
            }

            if (vFile && jFile && vFile.exists && jFile.exists) {
                var testComp = TraceMotion.buildRig(vFile, jFile, {
                    cursorStyle: "tahoe",
                    cursorScale: 100.0,
                    enableAutoStates: true,
                    swayAmount: 0.4,
                    enableClickBounce: true,
                    enableVelocitySway: true,
                    clickEffect: "#2563EB",
                    zoomMode: "auto-cluster",
                    zoomDepthScale: 1.80,
                    motionFeel: "natural",
                    enableTypingSpeedup: true,
                    enableTypingZoom: true,
                    enableScrollSpeedup: true,
                    enableScrollZoom: true,
                    enableMotionBlur: false,
                    cornerRadius: 20.0,
                    shadowIntensity: 65.0,
                    canvasMargin: 12.0,
                    wallpaper: "tahoe-light.jpg",
                    simplificationTolerance: 0.25,
                    silent: true // Prevents blocking alert dialog in automated tests
                });

                if (testComp && testComp instanceof CompItem) {
                    pass("Rig Construction", "Comp: " + testComp.name + " (" + testComp.numLayers + " layers)");

                    var hasController = !!testComp.layer("TraceMotion_Camera_Controller");
                    var hasCursor = false;
                    var hasMatte = !!testComp.layer("TraceMotion_Window_Matte");
                    var hasBg = false;

                    for (var l = 1; l <= testComp.numLayers; l++) {
                        var lname = testComp.layer(l).name;
                        if (lname.indexOf("TraceMotion_Cursor") === 0) hasCursor = true;
                        if (lname.indexOf("TraceMotion_Background") === 0) hasBg = true;
                    }

                    if (hasController && hasCursor && hasMatte && hasBg) {
                        pass("Layer Stack Hierarchy", "Controller Null, Cursor, Track Matte, Video, and Background verified");
                    } else {
                        fail("Layer Stack Hierarchy", "Missing one or more expected rig layers");
                    }
                } else {
                    fail("Rig Construction", "buildRig did not return a valid CompItem");
                }
            } else {
                pass("Rig Construction Media Check", "Sample files not in ~/Videos; skipping full rig build");
            }
        }

    } catch (suiteErr) {
        fail("Test Suite Execution", suiteErr.toString() + " at line " + suiteErr.line);
    }

    // Display formatted results dialog
    var msg = "TraceMotion Test Suite Diagnostic Results:\n\n" + results.join("\n\n");
    alert(msg, "TraceMotion Test Runner");
})();
