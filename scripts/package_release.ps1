# =====================================================================
# TraceMotion - Local Release Packaging Script
# Generates the exact clean release ZIPs for GitHub Releases
# =====================================================================

param (
    [string]$Version = "v2.0.0",
    [switch]$SkipObsBuild = $false
)

$ErrorActionPreference = "Stop"
$rootDir = (Get-Item $PSScriptRoot).Parent.FullName
Set-Location $rootDir

Write-Host "==========================================================" -ForegroundColor Cyan
Write-Host " Packaging TraceMotion Release: $Version" -ForegroundColor Cyan
Write-Host "==========================================================" -ForegroundColor Cyan

# 1. Run validation tests first
Write-Host "`n[1/4] Running automated validation tests..." -ForegroundColor Yellow
& node "$rootDir/scripts/test_es3_panel.js"
if ($LASTEXITCODE -ne 0) {
    Write-Error "test_es3_panel.js failed! Aborting release packaging."
}
& node "$rootDir/scripts/test_build_rig.js"
if ($LASTEXITCODE -ne 0) {
    Write-Error "test_build_rig.js failed! Aborting release packaging."
}
& node "$rootDir/scripts/test_zoom_math.js"
if ($LASTEXITCODE -ne 0) {
    Write-Error "test_zoom_math.js failed! Aborting release packaging."
}
& node "$rootDir/scripts/test_webcam_math.js"
if ($LASTEXITCODE -ne 0) {
    Write-Error "test_webcam_math.js failed! Aborting release packaging."
}
& node "$rootDir/scripts/test_captions_pipeline.js"
if ($LASTEXITCODE -ne 0) {
    Write-Error "test_captions_pipeline.js failed! Aborting release packaging."
}
Write-Host "All 5 validation suites passed cleanly!" -ForegroundColor Green

# 2. Build OBS Studio Native Plugin via portable build.bat
$dllSrc = "$rootDir/obs-telemetry-recorder/build/tracemotion-obs.dll"
if (-not $SkipObsBuild) {
    Write-Host "`n[2/4] Building OBS Studio Plugin (tracemotion-obs.dll)..." -ForegroundColor Yellow
    & cmd /c "`"$rootDir\obs-telemetry-recorder\build.bat`""
    if ($LASTEXITCODE -ne 0) {
        Write-Error "obs-telemetry-recorder\build.bat failed! Aborting release packaging."
    }
}
if (-not (Test-Path $dllSrc)) {
    Write-Error "Could not find built plugin at $dllSrc"
}

# 3. Prepare dist directory
$distDir = Join-Path $rootDir "dist"
if (Test-Path $distDir) {
    Remove-Item -Path $distDir -Recurse -Force
}
New-Item -ItemType Directory -Path $distDir | Out-Null

# 4. Package After Effects ScriptUI Panel ZIP
Write-Host "`n[3/4] Packaging After Effects ScriptUI Panel..." -ForegroundColor Yellow
$aeStaging = Join-Path $distDir "TraceMotion-AfterEffects-Panel"
New-Item -ItemType Directory -Path $aeStaging | Out-Null
Copy-Item "$rootDir/after-effects-importer/TraceMotionImporter.jsx" -Destination $aeStaging
Copy-Item -Path "$rootDir/after-effects-importer/tm_modules" -Destination $aeStaging -Recurse
Copy-Item -Path "$rootDir/after-effects-importer/tm_backend" -Destination $aeStaging -Recurse
Copy-Item -Path "$rootDir/after-effects-importer/assets" -Destination $aeStaging -Recurse

$aeInstallTxt = @"
TraceMotion Studio v2.0 - After Effects Panel Installation
==========================================================

1. Copy 'TraceMotionImporter.jsx' AND the folders 'tm_modules', 'tm_backend', and 'assets'
   into your After Effects ScriptUI Panels directory:
   - Windows: C:\Program Files\Adobe\Adobe After Effects <version>\Support Files\Scripts\ScriptUI Panels\
   - macOS:   /Applications/Adobe After Effects <version>/Scripts/ScriptUI Panels/

2. In After Effects, navigate to:
   - Edit > Preferences > Scripting & Expressions
   - Ensure 'Allow Scripts to Write Files and Access Network' is CHECKED (required for AI Auto-Captions local model downloads & Cloud API calls).

3. Restart After Effects.
4. Launch TraceMotion from the menu: Window > TraceMotionImporter.jsx
"@
Set-Content -Path (Join-Path $aeStaging "HOW_TO_INSTALL_AE.txt") -Value $aeInstallTxt

$aeZip = Join-Path $distDir "TraceMotion-AfterEffects-Panel-$Version.zip"
Compress-Archive -Path "$aeStaging/*" -DestinationPath $aeZip -Force
$aeSizeMB = [math]::Round((Get-Item $aeZip).Length / 1MB, 2)
Write-Host "  -> Created: $aeZip ($aeSizeMB MB)" -ForegroundColor Green

# 5. Package OBS Studio Plugin ZIP
Write-Host "`n[4/4] Packaging OBS Studio Plugin..." -ForegroundColor Yellow
$obsStaging = Join-Path $distDir "TraceMotion-OBS-Plugin"
New-Item -ItemType Directory -Path $obsStaging | Out-Null

Copy-Item $dllSrc -Destination $obsStaging
Copy-Item -Path "$rootDir/obs-telemetry-recorder/data" -Destination $obsStaging -Recurse
Copy-Item "$rootDir/install_obs_plugin.bat" -Destination $obsStaging
Copy-Item "$rootDir/HOW_TO_INSTALL.txt" -Destination $obsStaging

$obsZip = Join-Path $distDir "TraceMotion-OBS-Plugin-Windows-x64-$Version.zip"
Compress-Archive -Path "$obsStaging/*" -DestinationPath $obsZip -Force
$obsSizeKB = [math]::Round((Get-Item $obsZip).Length / 1KB, 2)
Write-Host "  -> Created: $obsZip ($obsSizeKB KB)" -ForegroundColor Green

# Cleanup staging folders
Remove-Item -Path $aeStaging -Recurse -Force
Remove-Item -Path $obsStaging -Recurse -Force

Write-Host "`n==========================================================" -ForegroundColor Green
Write-Host " Release packaging complete! Files ready in dist/:" -ForegroundColor Green
Get-ChildItem -Path $distDir -File | ForEach-Object {
    Write-Host "   - $($_.Name) ($([math]::Round($_.Length / 1MB, 2)) MB)" -ForegroundColor Cyan
}
Write-Host "==========================================================" -ForegroundColor Green
