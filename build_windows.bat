@echo off
rem Builds the Windows x64 VST3 into OxoDrumsVST3\build, runs Steinberg's
rem validator, and installs OxoDrums.vst3 into the shared VST3 folder so DAWs
rem pick it up (falls back to %LOCALAPPDATA%\Programs\Common\VST3 when not
rem running as Administrator).
rem
rem   build_windows.bat [--skip-validator] [--no-install] [--pause] [--help]
rem
rem Locates the MSVC x64 toolchain (vcvars64.bat via vswhere), cmake and ninja
rem automatically, so it runs from a plain cmd/PowerShell window.
rem Fetches gitignored third_party deps (vst3sdk, nlohmann/json) if missing.
rem
rem --skip-validator: do not build or run Steinberg's validator.exe.
rem --no-install:     build only, do not copy into the VST3 folder.
rem --pause:          wait for a keypress before exiting.
setlocal EnableExtensions DisableDelayedExpansion
pushd "%~dp0" || exit /b 1

set "REPO_DIR=%~dp0"
if "%REPO_DIR:~-1%"=="\" set "REPO_DIR=%REPO_DIR:~0,-1%"
set "SRC_DIR=%REPO_DIR%\OxoDrumsVST3"
set "BUILD=%SRC_DIR%\build"
set "BUNDLE=OxoDrums.vst3"
set "VST3=%BUILD%\VST3\Release\%BUNDLE%"
set "LOG=%BUILD%\build.log"
set "EXIT_CODE=1"

set "SKIP_VALIDATOR="
set "INSTALL=1"
set "DO_PAUSE="

:args
if "%~1"=="" goto args_done
if /i "%~1"=="--skip-validator" (set "SKIP_VALIDATOR=1" & shift & goto args)
if /i "%~1"=="--no-install" (set "INSTALL=" & shift & goto args)
if /i "%~1"=="--install" (set "INSTALL=1" & shift & goto args)
if /i "%~1"=="--pause" (set "DO_PAUSE=1" & shift & goto args)
if /i "%~1"=="--no-pause" (set "DO_PAUSE=" & shift & goto args)
if /i "%~1"=="--help" goto usage
set "REASON=Unknown option %~1"
goto fail
:args_done

rem ---------------------------------------------------------- 1. toolchain
if /i "%VSCMD_ARG_TGT_ARCH%"=="x64" goto have_msvc
call :find_vs
if not defined VSPATH (set "REASON=No x64 MSVC toolchain found - install Visual Studio with C++ workload" & goto fail)
if not exist "%VSPATH%\VC\Auxiliary\Build\vcvars64.bat" (set "REASON=vcvars64.bat missing under %VSPATH%" & goto fail)
call "%VSPATH%\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 (set "REASON=vcvars64.bat failed" & goto fail)
if /i not "%VSCMD_ARG_TGT_ARCH%"=="x64" (set "REASON=x64 MSVC environment did not initialize" & goto fail)
:have_msvc

where cmake >nul 2>nul
if errorlevel 1 call :add_vs_tool "CMake\CMake\bin"
where ninja >nul 2>nul
if errorlevel 1 call :add_vs_tool "CMake\Ninja"
where cmake >nul 2>nul || (set "REASON=cmake not found on PATH - install via Visual Studio or winget" & goto fail)
where ninja >nul 2>nul || (set "REASON=ninja not found on PATH - install via Visual Studio or winget install Ninja-build.Ninja" & goto fail)

rem ------------------------------------------------------ 2. gitignored deps
set "SDK_DIR=%REPO_DIR%\third_party\vst3sdk"
if not exist "%SDK_DIR%\CMakeLists.txt" (
    echo ==^> Cloning VST3 SDK into third_party\vst3sdk...
    git clone --depth 1 --branch v3.7.12_build_20 --recurse-submodules --shallow-submodules https://github.com/steinbergmedia/vst3sdk.git "%SDK_DIR%"
    if errorlevel 1 (set "REASON=vst3sdk clone failed" & goto fail)
)
set "JSON_HPP=%REPO_DIR%\third_party\nlohmann_json\include\nlohmann\json.hpp"
if not exist "%JSON_HPP%" (
    echo ==^> Fetching nlohmann/json v3.12.0...
    mkdir "%REPO_DIR%\third_party\nlohmann_json\include\nlohmann" 2>nul
    curl -fL https://github.com/nlohmann/json/releases/download/v3.12.0/json.hpp -o "%JSON_HPP%"
    if errorlevel 1 (set "REASON=nlohmann/json download failed" & goto fail)
)

rem -------------------------------------------------------------- 3. build
if not exist "%BUILD%" mkdir "%BUILD%"
>"%LOG%" echo Oxo Drums Windows VST3 build log

echo [1/3] Configuring (Ninja, MSVC x64, Release)...
cmake -S "%SRC_DIR%" -B "%BUILD%" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_POLICY_VERSION_MINIMUM=3.5 -DSMTG_CREATE_PLUGIN_LINK=OFF -DSMTG_RUN_VST_VALIDATOR=OFF >>"%LOG%" 2>&1
if errorlevel 1 (set "REASON=CMake configuration failed" & goto fail_log)

set "TARGETS=OxoDrumsVST3 validator"
if defined SKIP_VALIDATOR set "TARGETS=OxoDrumsVST3"
echo [2/3] Building %BUNDLE%...
cmake --build "%BUILD%" --config Release --target %TARGETS% --parallel >>"%LOG%" 2>&1
if errorlevel 1 (set "REASON=Build failed" & goto fail_log)

if not exist "%VST3%\Contents\x86_64-win\%BUNDLE%" (set "REASON=Build product missing: %VST3%" & goto fail_log)

if defined SKIP_VALIDATOR (
    echo [3/3] Skipping Steinberg validator ^(--skip-validator^)
    goto validated
)
set "VALIDATOR="
for /f "delims=" %%F in ('dir /b /s "%BUILD%\validator.exe" 2^>nul') do if not defined VALIDATOR set "VALIDATOR=%%F"
if not defined VALIDATOR (set "REASON=validator.exe not found under %BUILD%" & goto fail_log)
echo [3/3] Steinberg validator...
set "VAL_LOG=%BUILD%\validator.log"
"%VALIDATOR%" "%VST3%" >"%VAL_LOG%" 2>&1
if errorlevel 1 (
    powershell -NoProfile -Command "Get-Content -Tail 20 $env:VAL_LOG"
    set "REASON=Validator failed, see %VAL_LOG%"
    goto fail
)
powershell -NoProfile -Command "Get-Content -Tail 3 $env:VAL_LOG"
:validated

if not defined INSTALL goto built

set "SYS_DIR=%CommonProgramFiles%\VST3"
set "USR_DIR=%LOCALAPPDATA%\Programs\Common\VST3"
set "ELEVATED="
net session >nul 2>nul && set "ELEVATED=1"

if defined ELEVATED goto install_system

set "DST_DIR=%USR_DIR%"
set "DST=%DST_DIR%\%BUNDLE%"
set "STALE=%DST_DIR%\OxoDrumsVST3.vst3"
if not exist "%DST_DIR%" mkdir "%DST_DIR%"
if exist "%STALE%" call :rm_bundle "%STALE%"
powershell -NoProfile -Command "$i = Get-Item -LiteralPath $env:DST -Force -ErrorAction SilentlyContinue; if ($i -and $i.LinkType -and ($i.Target -contains $env:VST3)) { exit 0 } else { exit 1 }"
if not errorlevel 1 (
    echo [install] Already linked: %DST% -^> %VST3%
    goto install_user_warn
)
echo [install] Copying %BUNDLE% into %DST% ^(not elevated^)...
robocopy "%VST3%" "%DST%" /MIR /R:1 /W:1 /XF .DS_Store /NFL /NDL /NJH /NJS /NP >nul
if errorlevel 8 (set "REASON=Install copy failed - close any DAW using %BUNDLE% and retry" & goto fail)
:install_user_warn
if exist "%SYS_DIR%\%BUNDLE%" echo [warn] %SYS_DIR%\%BUNDLE% also exists - run as Administrator to update it and avoid duplicates.
goto built

:install_system
set "DST_DIR=%SYS_DIR%"
set "DST=%DST_DIR%\%BUNDLE%"
if not exist "%DST_DIR%" mkdir "%DST_DIR%"
if exist "%SYS_DIR%\OxoDrumsVST3.vst3" call :rm_bundle "%SYS_DIR%\OxoDrumsVST3.vst3"
if exist "%USR_DIR%\OxoDrumsVST3.vst3" call :rm_bundle "%USR_DIR%\OxoDrumsVST3.vst3"
if exist "%USR_DIR%\%BUNDLE%" (
    echo [install] Removing duplicate %USR_DIR%\%BUNDLE%...
    call :rm_bundle "%USR_DIR%\%BUNDLE%"
)
echo [install] Installing into %DST%...
robocopy "%VST3%" "%DST%" /MIR /R:1 /W:1 /XF .DS_Store /NFL /NDL /NJH /NJS /NP >nul
if errorlevel 8 (set "REASON=Install copy failed - close any DAW using %BUNDLE% and retry" & goto fail)

:built
echo.
if defined INSTALL (
    echo [PASS] Built and installed %DST%.
) else (
    echo [PASS] Built %VST3% ^(not installed^).
)
set "EXIT_CODE=0"
goto done

rem ===========================================================================
rem  helpers
rem ===========================================================================

rem Remove a bundle folder or symlink without following a symlink into its target.
:rm_bundle
set "RM_TARGET=%~1"
powershell -NoProfile -Command "$i = Get-Item -LiteralPath $env:RM_TARGET -Force -ErrorAction SilentlyContinue; if (-not $i) { exit 0 }; if ($i.LinkType) { [System.IO.Directory]::Delete($i.FullName) } else { Remove-Item -LiteralPath $i.FullName -Recurse -Force }"
exit /b 0

:find_vs
if defined VSPATH exit /b 0
if not defined VSINSTALLDIR goto find_vs_where
set "VSPATH=%VSINSTALLDIR%"
if "%VSPATH:~-1%"=="\" set "VSPATH=%VSPATH:~0,-1%"
exit /b 0
:find_vs_where
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" set "VSWHERE=%ProgramFiles%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" exit /b 0
for /f "usebackq tokens=*" %%I in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSPATH=%%I"
exit /b 0

:add_vs_tool
call :find_vs
if not defined VSPATH exit /b 0
set "VS_TOOL_DIR=%VSPATH%\Common7\IDE\CommonExtensions\Microsoft\%~1"
if exist "%VS_TOOL_DIR%" set "PATH=%VS_TOOL_DIR%;%PATH%"
exit /b 0

:usage
echo.
echo Usage: build_windows.bat [options]
echo.
echo   --skip-validator   do not build or run Steinberg's validator.exe
echo   --no-install       build only, do not copy into the VST3 folder
echo   --pause            wait for a keypress before exiting
echo   --help             this text
echo.
set "EXIT_CODE=2"
goto done

:fail_log
if exist "%LOG%" powershell -NoProfile -Command "Select-String -Path $env:LOG -Pattern ': (fatal )?error|CMake Error|FAILED:' | Select-Object -Last 15 | ForEach-Object { $_.Line.Trim() }"
:fail
echo.
echo [FAIL] %REASON%
if exist "%LOG%" echo        Details: %LOG%
:done
popd
if defined DO_PAUSE pause
exit /b %EXIT_CODE%
