@echo off
rem ===========================================================================
rem  Builds the Windows distribution: the VST3 plug-in bundle wrapped in one
rem  WiX MSI installer .msi, plus the .zip that actually gets hosted (that
rem  msi + README.pdf + the raw bundle). Run it from anywhere, on the Windows
rem  machine:
rem
rem    tools\prepare_win_installer.cmd [--skip-build] [--skip-validator]
rem                                    [--dynamic-crt] [--help]
rem
rem  VST3 ONLY. There is no Windows AU (that format is Apple's) and the iPad
rem  AUv3 is Apple's too, so this ships exactly one artifact.
rem
rem  What it does:
rem    1. makes sure MSVC x64 / cmake / ninja are on PATH (calls vcvars64 via
rem       vswhere if the shell is not a Native Tools prompt)
rem    2. fetches the gitignored deps if missing (vst3sdk, nlohmann/json)
rem    3. configures + builds Release x64 into OxoDrumsVST3\build-dist
rem    4. runs Steinberg's validator.exe against the bundle
rem    5. stages the .vst3 bundle and checks it is COMPLETE (dll + fonts +
rem       the theme files - a bundle missing those loads but has no wordmark
rem       font), and stages the FACTORY LIBRARY (Shared\Resources\Factory,
rem       NOT in the bundle: the installer puts it in %%PROGRAMDATA%%\Oxo
rem       Music\Oxo Drums\Factory; the FREE starter - the paid Oxo Factory
rem       is tools\prepare_win_factory_installer.cmd)
rem    6. runs wix build on tools\win_installer\oxo_drums.wxs
rem    7. zips the installer + tools\win_installer\README.pdf + the raw .vst3
rem       bundle next to it (dist\win keeps BOTH the msi and the zip - see
rem       step 8 for why, and for why the bundle ships loose too)
rem
rem  Needs the WiX .NET tool + its UI extension:
rem    dotnet tool install --global wix --version 7.0.1
rem    wix eula accept wix7
rem    wix extension add --global WixToolset.UI.wixext/7.0.1
rem  (or WiX 5: wix / WixToolset.UI.wixext 5.0.2, no EULA step).
rem
rem  SEPARATE BUILD DIR on purpose: this build is configured with a STATIC CRT
rem  (-DSMTG_USE_STATIC_CRT=ON) so the dll does not need the VC++ 2015-2022
rem  redistributable on the user's PC - a clean machine fails to load a /MD
rem  build with no useful message. Sharing OxoDrumsVST3\build with the dev
rem  loop would force a full rebuild every time you switch. Pass
rem  --dynamic-crt only to reproduce a dev-identical binary.
rem
rem  SIGNING is env-driven and OPTIONAL. Windows has NO notarization service
rem  (that is an Apple thing); the equivalent is an Authenticode signature.
rem  Unsigned, SmartScreen shows "Windows protected your PC" and the user must
rem  click More info > Run anyway - it installs fine, but it looks alarming.
rem  A signature from an OV certificate (hardware token / cloud HSM required by
rem  the CAs since 2023) removes the block once the file builds reputation. EV
rem  buys nothing extra here - Microsoft dropped EV's automatic SmartScreen
rem  reputation in 2024. Nothing here needs a cert:
rem
rem    set OXO_WIN_SIGN_SHA1=<cert thumbprint in the Windows cert store>
rem      ...or...
rem    set OXO_WIN_SIGN_PFX=C:\path\to\cert.pfx
rem    set OXO_WIN_SIGN_PFX_PASSWORD=<password>
rem    set OXO_WIN_SIGN_TIMESTAMP_URL=http://timestamp.digicert.com  (default)
rem
rem  Both the plug-in dll and the installer .msi get signed, dll first (it is
rem  packed into the msi).
rem
rem  NO USER FOLDERS ARE CREATED. %%APPDATA%%\Oxo Music\Oxo Drums is made on
rem  first use by OxoWinStorage; the installer runs elevated and anything it
rem  created there could end up unwritable by the plug-in.
rem
rem  Version comes from the Xcode project (MARKETING_VERSION /
rem  CURRENT_PROJECT_VERSION - the one version line for all platforms),
rem  override with OXO_VERSION / OXO_BUILD.
rem ===========================================================================
setlocal

set "SCRIPT_DIR=%~dp0"
for %%I in ("%SCRIPT_DIR%..") do set "REPO_DIR=%%~fI"
set "RES_DIR=%SCRIPT_DIR%win_installer"
set "SRC_DIR=%REPO_DIR%\OxoDrumsVST3"
set "BUILD_DIR=%SRC_DIR%\build-dist"
set "DIST_DIR=%REPO_DIR%\dist\win"
set "STAGE_DIR=%DIST_DIR%\stage"
set "BUNDLE=OxoDrums.vst3"

set "SKIP_BUILD=0"
set "SKIP_VALIDATOR=0"
set "STATIC_CRT=ON"

:parse_args
if "%~1"=="" goto args_done
if /i "%~1"=="--skip-build" (
    set "SKIP_BUILD=1"
) else if /i "%~1"=="--skip-validator" (
    set "SKIP_VALIDATOR=1"
) else if /i "%~1"=="--dynamic-crt" (
    set "STATIC_CRT=OFF"
) else if /i "%~1"=="--help" (
    goto usage
) else (
    echo ERROR: unknown option: %~1 1>&2
    goto usage
)
shift
goto parse_args
:args_done

rem ------------------------------------------------------------- 0. version
set "PBX=%REPO_DIR%\OxoDrums.xcodeproj\project.pbxproj"
set "VERSION=%OXO_VERSION%"
set "BUILD_NUM=%OXO_BUILD%"
if not exist "%PBX%" (
    echo ERROR: not a repo checkout - missing %PBX% 1>&2
    exit /b 1
)
rem The pbxproj lines are "<tabs>MARKETING_VERSION = 1.23;" - token 3 with the
rem default whitespace delimiters, minus the trailing semicolon.
if not defined VERSION for /f "tokens=3" %%A in ('findstr /c:"MARKETING_VERSION = " "%PBX%"') do if not defined VERSION set "VERSION=%%A"
if not defined BUILD_NUM for /f "tokens=3" %%A in ('findstr /c:"CURRENT_PROJECT_VERSION = " "%PBX%"') do if not defined BUILD_NUM set "BUILD_NUM=%%A"
set "VERSION=%VERSION:;=%"
set "BUILD_NUM=%BUILD_NUM:;=%"
if not defined VERSION goto no_version
if not defined BUILD_NUM goto no_version

rem Artifact name carries the build too (1.25-19): two exes of the same
rem marketing version are otherwise indistinguishable in a downloads folder.
set "OUT_NAME=OxoDrums-%VERSION%-%BUILD_NUM%-Windows-x64"
echo ==^> Oxo Drums %VERSION% (%BUILD_NUM%) Windows installer (VST3, x64)
if "%STATIC_CRT%"=="OFF" (
    echo     !!! --dynamic-crt: the user's PC will NEED the VC++ 2015-2022 x64 redist
) else (
    echo     static CRT: no VC++ redistributable needed on the user's PC
)

rem ---------------------------------------------------------- 1. toolchain
if "%SKIP_BUILD%"=="1" goto tools_done

rem VSCMD_ARG_TGT_ARCH is set by vcvars, and it is the only reliable tell: a
rem plain PowerShell/cmd may well find a cached cl.exe on PATH yet have no
rem MSVC include paths, which fails much later with "cstdint: No such file".
if /i "%VSCMD_ARG_TGT_ARCH%"=="x64" goto have_msvc
echo ==^> No x64 MSVC environment in this shell, locating one (vswhere)
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" set "VSWHERE=%ProgramFiles%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" goto no_msvc
for /f "usebackq tokens=*" %%I in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSPATH=%%I"
if not defined VSPATH goto no_msvc
if not exist "%VSPATH%\VC\Auxiliary\Build\vcvars64.bat" goto no_msvc
call "%VSPATH%\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 goto no_msvc
if /i not "%VSCMD_ARG_TGT_ARCH%"=="x64" goto no_msvc
echo     using %VSPATH%
:have_msvc

rem Visual Studio ships its own cmake + ninja; a Native Tools prompt does not
rem necessarily put them on PATH.
where cmake >nul 2>nul
if errorlevel 1 call :add_vs_tool "CMake\CMake\bin"
where ninja >nul 2>nul
if errorlevel 1 call :add_vs_tool "CMake\Ninja"
where cmake >nul 2>nul || (echo ERROR: cmake not found on PATH. 1>&2 & exit /b 1)
where ninja >nul 2>nul || (echo ERROR: ninja not found on PATH. Install it with 1>&2 & echo        "winget install Ninja-build.Ninja" or via the VS installer. 1>&2 & exit /b 1)
:tools_done

rem ------------------------------------------------------ 2. gitignored deps
if "%SKIP_BUILD%"=="1" goto deps_done
set "SDK_DIR=%REPO_DIR%\third_party\vst3sdk"
if not exist "%SDK_DIR%\CMakeLists.txt" (
    echo ==^> Cloning the VST3 SDK into third_party\vst3sdk
    git clone --depth 1 --branch v3.7.12_build_20 --recurse-submodules --shallow-submodules https://github.com/steinbergmedia/vst3sdk.git "%SDK_DIR%"
    if errorlevel 1 (echo ERROR: vst3sdk clone failed 1>&2 & exit /b 1)
)
set "JSON_HPP=%REPO_DIR%\third_party\nlohmann_json\include\nlohmann\json.hpp"
if not exist "%JSON_HPP%" (
    echo ==^> Fetching nlohmann/json v3.12.0 ^(header-only^)
    mkdir "%REPO_DIR%\third_party\nlohmann_json\include\nlohmann" 2>nul
    curl -fL https://github.com/nlohmann/json/releases/download/v3.12.0/json.hpp -o "%JSON_HPP%"
    if errorlevel 1 (echo ERROR: nlohmann/json download failed 1>&2 & exit /b 1)
)
:deps_done

rem ----------------------------------------------------------- 3. build
if "%SKIP_BUILD%"=="1" (
    echo ==^> Skipping build ^(--skip-build^)
    goto build_done
)
echo ==^> Configuring ^(Ninja, MSVC x64, Release, static CRT=%STATIC_CRT%^)
cmake -S "%SRC_DIR%" -B "%BUILD_DIR%" -G Ninja -DCMAKE_BUILD_TYPE=Release -DSMTG_USE_STATIC_CRT=%STATIC_CRT%
if errorlevel 1 (echo ERROR: cmake configure failed 1>&2 & exit /b 1)
echo ==^> Building ^(this is thousands of lines, be patient^)
cmake --build "%BUILD_DIR%" --config Release -j 4
if errorlevel 1 (echo ERROR: build failed 1>&2 & exit /b 1)
:build_done

rem ------------------------------------------------- 4. locate + validate
set "VST3_SRC=%BUILD_DIR%\VST3\Release\%BUNDLE%"
if not exist "%VST3_SRC%\Contents\x86_64-win\%BUNDLE%" (
    echo ERROR: missing build product: %VST3_SRC% 1>&2
    echo        ^(run without --skip-build, or check the build log^) 1>&2
    exit /b 1
)

if "%SKIP_VALIDATOR%"=="1" goto validated
set "VALIDATOR="
for /f "delims=" %%F in ('dir /b /s "%BUILD_DIR%\validator.exe" 2^>nul') do set "VALIDATOR=%%F"
if not defined VALIDATOR (
    echo ERROR: validator.exe not found under %BUILD_DIR% 1>&2
    echo        ^(pass --skip-validator to package anyway^) 1>&2
    exit /b 1
)
echo ==^> Steinberg validator
set "VALIDATOR_LOG=%BUILD_DIR%\validator.log"
"%VALIDATOR%" "%VST3_SRC%" >"%VALIDATOR_LOG%" 2>&1
if errorlevel 1 (
    echo ERROR: validator failed - full log: %VALIDATOR_LOG% 1>&2
    powershell -NoProfile -Command "Get-Content -Tail 20 $env:VALIDATOR_LOG" 1>&2
    exit /b 1
)
powershell -NoProfile -Command "Get-Content -Tail 3 $env:VALIDATOR_LOG"
:validated

rem ----------------------------------------------------------- 5. stage
echo ==^> Staging the bundle
set "STAGED=%STAGE_DIR%\%BUNDLE%"
if exist "%DIST_DIR%" rmdir /s /q "%DIST_DIR%"
mkdir "%STAGE_DIR%"
rem /MIR into a freshly made dir; .DS_Store rides along from the mac checkout.
robocopy "%VST3_SRC%" "%STAGED%" /MIR /XF .DS_Store /NFL /NDL /NJH /NJS /NP >nul
if errorlevel 8 (echo ERROR: staging copy failed 1>&2 & exit /b 1)

rem A bundle can be INCOMPLETE and still load - it just has no wordmark font,
rem which is exactly the kind of thing that ships unnoticed. Check every file
rem the CMake post-build copy is supposed to fill.
if not exist "%STAGED%\Contents\Resources\Fonts\Michroma-Regular.ttf" goto incomplete
if not exist "%STAGED%\Contents\Resources\Fonts\DSEG7Classic-Regular.ttf" goto incomplete
if not exist "%STAGED%\Contents\Resources\Fonts\DSEG7Classic-Bold.ttf" goto incomplete
if not exist "%STAGED%\Contents\Resources\init_slot.json" goto incomplete
dir /b "%STAGED%\Contents\Resources\*.json" >nul 2>nul || goto incomplete

rem The FACTORY LIBRARY, staged beside the bundle (oxo_drums.wxs installs it
rem in CommonAppDataFolder). /MIR keeps the empty section folders.
set "FACTORY_SRC=%REPO_DIR%\Shared\Resources\Factory"
robocopy "%FACTORY_SRC%" "%STAGE_DIR%\Factory" /MIR /XF .DS_Store .gitkeep /NFL /NDL /NJH /NJS /NP >nul
if errorlevel 8 (echo ERROR: factory staging copy failed 1>&2 & exit /b 1)
rem Demos / Presets are optional (the Browser lists them only when present).
for %%D in (Samples Tracks Kits Pads) do if not exist "%STAGE_DIR%\Factory\%%D\" goto factory_incomplete
rem ... and passes its check (tools\packs\convert_to_factory.py): one folder
rem per pack in every section, every sample reference present with its audio.
rem Needs the Python launcher (py, python.org installer); the "python" of a
rem bare Windows is the Store stub, never run it.
where py >nul 2>nul
if errorlevel 1 (
    echo !!! Python launcher ^(py^) not found: the factory library check is SKIPPED.
) else (
    set "NO_COLOR=1"
    set "PYTHONIOENCODING=utf-8"
    py -3 "%REPO_DIR%\tools\packs\convert_to_factory.py" --check --out "%STAGE_DIR%\Factory"
    if errorlevel 1 (echo ERROR: the factory library failed its check ^(above^) 1>&2 & exit /b 1)
)

rem ------------------------------------------------------------ 6. sign dll
call :sign "%STAGED%\Contents\x86_64-win\%BUNDLE%"
if errorlevel 1 exit /b 1

rem -------------------------------------------------------- 7. installer msi
rem Not %%WIX%%: WiX 3's installer sets that variable (GitHub's image has it).
set "WIX_EXE="
for /f "delims=" %%i in ('where wix 2^>nul') do if not defined WIX_EXE set "WIX_EXE=%%i"
if not defined WIX_EXE if exist "%USERPROFILE%\.dotnet\tools\wix.exe" set "WIX_EXE=%USERPROFILE%\.dotnet\tools\wix.exe"
if not defined WIX_EXE (
    echo ERROR: WiX not found. Install it with: 1>&2
    echo        dotnet tool install --global wix --version 7.0.1 1>&2
    echo        wix eula accept wix7 1>&2
    echo        wix extension add --global WixToolset.UI.wixext/7.0.1 1>&2
    exit /b 1
)
rem MSI compares only the first 3 version fields: MARKETING_VERSION padded
rem to 3 (1.0 -> 1.0.0) + the build number as the 4th.
set "MV1=" & set "MV2=" & set "MV3="
for /f "tokens=1-3 delims=." %%a in ("%VERSION%") do (set "MV1=%%a" & set "MV2=%%b" & set "MV3=%%c")
if not defined MV2 set "MV2=0"
if not defined MV3 set "MV3=0"
set "MSI_VERSION=%MV1%.%MV2%.%MV3%.%BUILD_NUM%"
set "INSTALLER=%DIST_DIR%\%OUT_NAME%.msi"
echo ==^> Building the installer ^(WiX, version %MSI_VERSION%^)
"%WIX_EXE%" build -arch x64 -culture en-US -ext WixToolset.UI.wixext -loc "%RES_DIR%\oxo_drums.wxl" -d "OxoMsiVersion=%MSI_VERSION%" -d "OxoStageDir=%STAGE_DIR%" -o "%INSTALLER%" "%RES_DIR%\oxo_drums.wxs"
if errorlevel 1 (echo ERROR: wix build failed 1>&2 & exit /b 1)
if exist "%DIST_DIR%\%OUT_NAME%.wixpdb" del /q "%DIST_DIR%\%OUT_NAME%.wixpdb"

if not exist "%INSTALLER%" (echo ERROR: installer not produced: %INSTALLER% 1>&2 & exit /b 1)
call :sign "%INSTALLER%"
if errorlevel 1 exit /b 1

rem ------------------------------------------------------------- 8. zip
rem BOTH artifacts ship: the msi is what the user runs, the zip is the actual
rem download - it wraps the msi for the places that refuse a bare installer
rem AND carries the two extras a bare msi cannot: README.pdf (walks the user
rem through the SmartScreen screen an unsigned msi shows) and the raw .vst3
rem bundle for a manual install. The bundle is a legitimate second path, not a
rem curiosity: copying a folder never triggers SmartScreen at all, and it needs
rem no admin rights if dropped in a per-user VST3 folder. Safe to hand-copy
rem precisely because of the static CRT above - a /MD build would need the
rem redist the installer does not ship either.
rem The zip changes NOTHING about SmartScreen for the msi itself - the
rem extracted copy is the same unsigned/signed file and Explorer puts the
rem mark-of-the-web on it. Zipped AFTER signing, so the copy inside carries
rem the signature.
if not exist "%RES_DIR%\README.pdf" (
    echo ERROR: missing %RES_DIR%\README.pdf ^(it ships inside the zip^) 1>&2
    exit /b 1
)
set "ZIP=%DIST_DIR%\%OUT_NAME%.zip"
set "PAYLOAD=%DIST_DIR%\%OUT_NAME%"
echo ==^> Zipping installer + README + %BUNDLE%
mkdir "%PAYLOAD%" || (echo ERROR: cannot create %PAYLOAD% 1>&2 & exit /b 1)
copy /y "%INSTALLER%" "%PAYLOAD%\" >nul || (echo ERROR: zip payload copy failed ^(msi^) 1>&2 & exit /b 1)
copy /y "%RES_DIR%\README.pdf" "%PAYLOAD%\" >nul || (echo ERROR: zip payload copy failed ^(pdf^) 1>&2 & exit /b 1)
rem From the STAGED bundle, not the build dir: staging is what the validator
rem passed, what the installer packs and what carries the signed dll.
robocopy "%STAGED%" "%PAYLOAD%\%BUNDLE%" /MIR /XF .DS_Store /NFL /NDL /NJH /NJS /NP >nul
if errorlevel 8 (echo ERROR: zip payload copy failed ^(bundle^) 1>&2 & exit /b 1)
rem CreateFromDirectory, not Compress-Archive: its includeBaseDirectory flag
rem GUARANTEES the files sit under one %OUT_NAME%\ folder in the zip, so an
rem extract cannot spray three items into the user's Downloads folder. It also
rem THROWS on an existing destination instead of overwriting (step 5 wipes
rem dist\win, so this only bites a hand-made zip left in place).
if exist "%ZIP%" del /q "%ZIP%"
powershell -NoProfile -Command "Add-Type -AssemblyName System.IO.Compression.FileSystem; [System.IO.Compression.ZipFile]::CreateFromDirectory($env:PAYLOAD, $env:ZIP, [System.IO.Compression.CompressionLevel]::Optimal, $true)"
if errorlevel 1 (echo ERROR: zip failed 1>&2 & exit /b 1)
if not exist "%ZIP%" (echo ERROR: zip not produced: %ZIP% 1>&2 & exit /b 1)
rem The payload dir is scaffolding; dist\win keeps msi + zip only (and the
rem stage dir, which step 5 wipes on the next run).
rmdir /s /q "%PAYLOAD%"

echo ==^> Done
echo installer: %INSTALLER%
echo zip:       %ZIP%  ^(%OUT_NAME%\ : msi + README.pdf + %BUNDLE%^)
if not defined OXO_WIN_SIGN_SHA1 if not defined OXO_WIN_SIGN_PFX (
    echo.
    echo !!! UNSIGNED. SmartScreen will warn on another PC ^("Windows protected
    echo !!! your PC" -^> More info -^> Run anyway^). Fine for testing; set
    echo !!! OXO_WIN_SIGN_SHA1 or OXO_WIN_SIGN_PFX for a release build.
)
exit /b 0

rem ===========================================================================
rem  helpers
rem ===========================================================================

rem Prepend a tool directory shipped inside Visual Studio to PATH.
:add_vs_tool
if not defined VSPATH exit /b 0
set "VS_TOOL_DIR=%VSPATH%\Common7\IDE\CommonExtensions\Microsoft\%~1"
if exist "%VS_TOOL_DIR%" set "PATH=%VS_TOOL_DIR%;%PATH%"
exit /b 0

rem Authenticode-sign one file, or do nothing when no certificate is
rem configured. Always timestamped: without a countersignature the signature
rem dies with the certificate.
:sign
if not defined OXO_WIN_SIGN_SHA1 if not defined OXO_WIN_SIGN_PFX exit /b 0
if not defined SIGNTOOL call :find_signtool
if not defined SIGNTOOL (
    echo ERROR: signtool.exe not found ^(install the Windows SDK^) 1>&2
    exit /b 1
)
set "TS_URL=%OXO_WIN_SIGN_TIMESTAMP_URL%"
if not defined TS_URL set "TS_URL=http://timestamp.digicert.com"
echo ==^> Signing %~nx1
if defined OXO_WIN_SIGN_PFX (
    "%SIGNTOOL%" sign /fd SHA256 /tr "%TS_URL%" /td SHA256 /f "%OXO_WIN_SIGN_PFX%" /p "%OXO_WIN_SIGN_PFX_PASSWORD%" "%~1"
) else (
    "%SIGNTOOL%" sign /fd SHA256 /tr "%TS_URL%" /td SHA256 /sha1 "%OXO_WIN_SIGN_SHA1%" "%~1"
)
if errorlevel 1 (echo ERROR: signing failed for %~nx1 1>&2 & exit /b 1)
exit /b 0

:find_signtool
where signtool >nul 2>nul
if not errorlevel 1 (
    set "SIGNTOOL=signtool"
    exit /b 0
)
rem The SDK installs one per version under bin\<ver>\{x86,x64,arm64} - keep the
rem x64 ones and take the last (highest version) match.
for /f "delims=" %%F in ('dir /b /s "%ProgramFiles(x86)%\Windows Kits\10\bin\signtool.exe" 2^>nul ^| findstr /i "\\x64\\"') do set "SIGNTOOL=%%F"
exit /b 0

:incomplete
echo ERROR: the staged bundle is incomplete - fonts, init_slot.json or the 1>&2
echo        theme files are missing. That build would load with no wordmark 1>&2
echo        font. Check the Windows resource steps in OxoDrumsVST3\CMakeLists.txt. 1>&2
exit /b 1

:factory_incomplete
echo ERROR: the staged factory library is incomplete - Shared\Resources\Factory 1>&2
echo        must hold Samples, Tracks, Kits and Pads. 1>&2
exit /b 1

:no_version
echo ERROR: could not read MARKETING_VERSION / CURRENT_PROJECT_VERSION from 1>&2
echo        %PBX% ^(override with OXO_VERSION / OXO_BUILD^) 1>&2
exit /b 1

:no_msvc
echo ERROR: no x64 MSVC toolchain. Open the "x64 Native Tools Command Prompt 1>&2
echo        for VS" and run this script from there ^(plain cmd/PowerShell finds 1>&2
echo        a cached cl.exe but none of the MSVC headers^). 1>&2
exit /b 1

:usage
echo.
echo Usage: tools\prepare_win_installer.cmd [options]
echo.
echo   --skip-build       package whatever is already in OxoDrumsVST3\build-dist
echo   --skip-validator   do not run Steinberg's validator.exe
echo   --dynamic-crt      build against the shared MSVC runtime ^(the user's PC
echo                      then NEEDS the VC++ 2015-2022 x64 redistributable^)
echo   --help             this text
echo.
echo Requires: x64 Native Tools Command Prompt for VS, cmake, ninja, git, curl
echo           and WiX 7 ^(.NET tool + WixToolset.UI.wixext^).
echo.
exit /b 2
