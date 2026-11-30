# TraceMotion OBS Plugin - Portable CMake Build Helper Script
param(
    [string]$ObsDir = "C:\Program Files\obs-studio",
    [string]$Generator = "Auto",
    [string]$Config = "Release"
)

$ErrorActionPreference = "Stop"
$ScriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$BuildDir = Join-Path $ScriptDir "build"

function Resolve-VisualStudioInfo {
    $vswhereCandidates = @(
        "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe",
        "$env:ProgramFiles\Microsoft Visual Studio\Installer\vswhere.exe"
    )
    $vswhere = $vswhereCandidates | Where-Object { Test-Path $_ } | Select-Object -First 1
    if (-not $vswhere) { return $null }

    $rawJson = & $vswhere -latest -products * -format json 2>$null
    if (-not $rawJson) { return $null }
    $arr = $rawJson | ConvertFrom-Json
    $inst = if ($arr -is [array]) { $arr[0] } else { $arr }
    if (-not $inst) { return $null }

    $major = 0
    if ($inst.installationVersion -match '^(\d+)\.') {
        $major = [int]$Matches[1]
    }
    $genName = switch ($major) {
        18 { "Visual Studio 18 2026" }
        17 { "Visual Studio 17 2022" }
        16 { "Visual Studio 16 2019" }
        default { "Visual Studio 17 2022" }
    }

    $toolsetVer = $null
    $msvcRoot = Join-Path $inst.installationPath "VC\Tools\MSVC"
    if (Test-Path $msvcRoot) {
        $validTool = Get-ChildItem $msvcRoot -Directory | Sort-Object Name -Descending | Where-Object {
            Test-Path (Join-Path $_.FullName "bin\HostX64\x64\cl.exe")
        } | Select-Object -First 1
        if ($validTool) { $toolsetVer = $validTool.Name }
    }

    return [PSCustomObject]@{
        InstallationPath = $inst.installationPath
        Generator        = $genName
        ToolsetVersion   = $toolsetVer
    }
}

Write-Host "==========================================================" -ForegroundColor Cyan
Write-Host " TraceMotion OBS Plugin - Portable CMake Build" -ForegroundColor Cyan
Write-Host "==========================================================" -ForegroundColor Cyan

$vsInfo = Resolve-VisualStudioInfo
if ($Generator -eq "Auto") {
    $Generator = if ($vsInfo) { $vsInfo.Generator } else { "Visual Studio 17 2022" }
}

if (Test-Path $BuildDir) {
    Write-Host "[1/3] Cleaning previous/corrupted build cache..." -ForegroundColor Yellow
    Remove-Item -Recurse -Force $BuildDir
}
New-Item -ItemType Directory -Path $BuildDir | Out-Null
Set-Location $BuildDir

Write-Host "[2/3] Configuring CMake with generator: $Generator..." -ForegroundColor Green
$cmakeArgs = @("..", "-G", $Generator, "-A", "x64", "-DOBS_DIR=$ObsDir")
if ($vsInfo -and $vsInfo.ToolsetVersion) {
    $cmakeArgs += @("-T", "version=$($vsInfo.ToolsetVersion)")
}

& cmake @cmakeArgs
if ($LASTEXITCODE -ne 0) {
    Write-Host ""
    Write-Host "CMake Configuration Failed! Falling back to portable native build.bat..." -ForegroundColor Yellow
    Set-Location $ScriptDir
    & cmd /c "`"$ScriptDir\build.bat`""
    exit $LASTEXITCODE
}

Write-Host "[3/3] Compiling TraceMotion DLL ($Config)..." -ForegroundColor Green
cmake --build . --config $Config

$DllPath = Join-Path $BuildDir "$Config\tracemotion-obs.dll"
if (Test-Path $DllPath) {
    Write-Host ""
    Write-Host "BUILD SUCCEEDED!" -ForegroundColor Green
    Write-Host "Output binary: $DllPath" -ForegroundColor White
    Write-Host ""
    Write-Host "To install into OBS Studio, run:" -ForegroundColor Cyan
    Write-Host "  Copy-Item '$DllPath' '$ObsDir\obs-plugins\64bit\'" -ForegroundColor White
} else {
    Write-Host ""
    Write-Host "Build finished. Check $BuildDir for build outputs." -ForegroundColor Yellow
}
