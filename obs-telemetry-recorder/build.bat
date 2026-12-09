@echo off
setlocal enabledelayedexpansion

echo ==========================================================
echo  TraceMotion OBS Plugin - Portable Native Build
echo ==========================================================

set "SCRIPT_DIR=%~dp0"
cd /d "%SCRIPT_DIR%"

rem 1. Discover Visual Studio & MSVC x64 compiler portably (via vswhere.exe)
where cl.exe >nul 2>&1
if %ERRORLEVEL% equ 0 (
    echo [1/3] Using active MSVC environment from PATH...
    goto :msvc_ready
)

set "VSWHERE="
if exist "%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if "%VSWHERE%"=="" if exist "%ProgramFiles%\Microsoft Visual Studio\Installer\vswhere.exe" set "VSWHERE=%ProgramFiles%\Microsoft Visual Studio\Installer\vswhere.exe"
if "%VSWHERE%"=="" (
    for /f "usebackq delims=" %%w in (`where vswhere.exe 2^>nul`) do (
        if "!VSWHERE!"=="" set "VSWHERE=%%w"
    )
)

set "VS_INSTALL="
if "%VSWHERE%"=="" goto :probe_standard_vs

for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath 2^>nul`) do (
    if exist "%%i\VC\Auxiliary\Build\vcvarsall.bat" set "VS_INSTALL=%%i"
)
if not "%VS_INSTALL%"=="" goto :found_vs

for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -property installationPath 2^>nul`) do (
    if exist "%%i\VC\Auxiliary\Build\vcvarsall.bat" set "VS_INSTALL=%%i"
)
if not "%VS_INSTALL%"=="" goto :found_vs

:probe_standard_vs
if defined VSINSTALLDIR if exist "%VSINSTALLDIR%VC\Auxiliary\Build\vcvarsall.bat" set "VS_INSTALL=%VSINSTALLDIR%"
if not "%VS_INSTALL%"=="" goto :found_vs

for %%r in ("%ProgramFiles%\Microsoft Visual Studio" "%ProgramFiles(x86)%\Microsoft Visual Studio" "D:\apps\Microsoft Visual Studio") do (
    for %%y in (18 2022 2019) do (
        for %%e in (Enterprise Professional Community BuildTools Preview) do (
            if "!VS_INSTALL!"=="" if exist "%%~r\%%y\%%e\VC\Auxiliary\Build\vcvarsall.bat" set "VS_INSTALL=%%~r\%%y\%%e"
        )
    )
)

:found_vs
if "%VS_INSTALL%"=="" (
    echo [ERROR] Could not locate any Visual Studio installation with C++ Build Tools.
    exit /b 1
)

set "VCVARS=%VS_INSTALL%\VC\Auxiliary\Build\vcvarsall.bat"
set "VC_VER="
if exist "%VS_INSTALL%\VC\Tools\MSVC" (
    for /f "usebackq delims=" %%v in (`dir /b /ad /o-n "%VS_INSTALL%\VC\Tools\MSVC" 2^>nul`) do (
        if "!VC_VER!"=="" (
            if exist "%VS_INSTALL%\VC\Tools\MSVC\%%v\bin\HostX64\x64\cl.exe" (
                set "VC_VER=%%v"
            ) else if exist "%VS_INSTALL%\VC\Tools\MSVC\%%v\bin\Hostx86\x64\cl.exe" (
                set "VC_VER=%%v"
            )
        )
    )
)

echo [1/3] Initializing Visual Studio (%VS_INSTALL%)...
if "%VC_VER%"=="" goto :call_vcvars_default
call "%VCVARS%" x64 -vcvars_ver=%VC_VER% >nul 2>&1
if %ERRORLEVEL% equ 0 goto :after_vcvars

:call_vcvars_default
call "%VCVARS%" x64 >nul 2>&1

:after_vcvars
where cl.exe >nul 2>&1
if %ERRORLEVEL% equ 0 goto :msvc_ready

if not "%VC_VER%"=="" if exist "%VS_INSTALL%\VC\Tools\MSVC\%VC_VER%\bin\HostX64\x64\cl.exe" (
    set "PATH=%VS_INSTALL%\VC\Tools\MSVC\%VC_VER%\bin\HostX64\x64;!PATH!"
    set "INCLUDE=%VS_INSTALL%\VC\Tools\MSVC\%VC_VER%\include;!INCLUDE!"
    set "LIB=%VS_INSTALL%\VC\Tools\MSVC\%VC_VER%\lib\x64;!LIB!"
)

where cl.exe >nul 2>&1
if %ERRORLEVEL% neq 0 (
    echo [ERROR] cl.exe was not found after initializing Visual Studio (%VS_INSTALL%).
    exit /b 1
)

:msvc_ready

rem 2. Regenerate OBS import libraries from .def definitions so new exports stay synced
echo [2/3] Generating OBS import libraries...
if not exist "deps\obs\lib" mkdir "deps\obs\lib"
if not exist "deps\obs\lib\obs.def" (
    echo [ERROR] Missing deps\obs\lib\obs.def
    exit /b 1
)
lib /nologo /def:deps\obs\lib\obs.def /machine:x64 /out:deps\obs\lib\obs.lib >nul
if %ERRORLEVEL% neq 0 exit /b %ERRORLEVEL%

if not exist "deps\obs\lib\obs-frontend-api.def" (
    echo [ERROR] Missing deps\obs\lib\obs-frontend-api.def
    exit /b 1
)
lib /nologo /def:deps\obs\lib\obs-frontend-api.def /machine:x64 /out:deps\obs\lib\obs-frontend-api.lib >nul
if %ERRORLEVEL% neq 0 exit /b %ERRORLEVEL%

rem 3. Compile and Link tracemotion-obs.dll
echo [3/3] Compiling and linking tracemotion-obs.dll (C++20 Release)...
if not exist "build" mkdir "build"

cl.exe /nologo /LD /std:c++20 /O2 /EHsc /utf-8 /DWIN32_LEAN_AND_MEAN /DNOMINMAX /Iinclude /Ideps\obs\include ^
    src\main.cpp src\telemetry_worker.cpp src\webcam_recorder.cpp ^
    /Febuild\tracemotion-obs.dll /Fobuild\ ^
    /link /nologo /LIBPATH:deps\obs\lib obs.lib obs-frontend-api.lib winmm.lib user32.lib gdi32.lib ole32.lib oleaut32.lib mf.lib mfplat.lib mfreadwrite.lib mfuuid.lib

if %ERRORLEVEL% neq 0 (
    echo.
    echo [ERROR] Compilation failed.
    exit /b %ERRORLEVEL%
)

echo.
echo ==========================================================
echo  BUILD SUCCEEDED!
echo  Binary: %SCRIPT_DIR%build\tracemotion-obs.dll
echo ==========================================================
echo.
echo To install into OBS Studio, run this in PowerShell:
echo   Copy-Item "%SCRIPT_DIR%build\tracemotion-obs.dll" "C:\Program Files\obs-studio\obs-plugins\64bit\"
echo.

endlocal
