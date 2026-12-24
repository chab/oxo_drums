@echo off
rem ===========================================================================
rem  Builds the Windows distribution of the OXO FACTORY - the PAID factory
rem  content, sold apart from the free plug-in: one WiX MSI .msi + a .zip
rem  wrapping it (msi + README.pdf + LICENSE.txt). Run it from anywhere, on the Windows
rem  machine:
rem
rem    tools\prepare_win_factory_installer.cmd
rem
rem  Installs ONLY %%PROGRAMDATA%%\Oxo Music\Oxo Drums\Oxo Factory, beside the
rem  free `Factory` that tools\prepare_win_installer.cmd (the plug-in) ships.
rem  The plug-in shows ONE of them (the Oxo Factory when installed): the Oxo
rem  Factory must hold every free file at the same path with the same bytes
rem  (checked below when the Python launcher is there).
rem
rem  Source: Shared\Resources\Oxo Factory (git-ignored: copy it onto this
rem  machine), or OXO_FACTORY_SRC. Version: tools\oxo_factory_version.txt,
rem  override with OXO_FACTORY_VERSION. Signing: the same OXO_WIN_SIGN_* env
rem  as tools\prepare_win_installer.cmd (optional).
rem ===========================================================================
setlocal

set "SCRIPT_DIR=%~dp0"
for %%I in ("%SCRIPT_DIR%..") do set "REPO_DIR=%%~fI"
set "RES_DIR=%SCRIPT_DIR%win_installer"
set "LICENSE_SRC=%SCRIPT_DIR%oxo_factory_LICENSE.txt"
set "DIST_DIR=%REPO_DIR%\dist\win_oxo_factory"
set "STAGE_DIR=%DIST_DIR%\stage"
set "FACTORY_SRC=%OXO_FACTORY_SRC%"
if not defined FACTORY_SRC set "FACTORY_SRC=%REPO_DIR%\Shared\Resources\Oxo Factory"
set "FREE_SRC=%REPO_DIR%\Shared\Resources\Factory"

set "VERSION=%OXO_FACTORY_VERSION%"
if not defined VERSION for /f "usebackq delims=" %%V in ("%SCRIPT_DIR%oxo_factory_version.txt") do if not defined VERSION set "VERSION=%%V"
if not defined VERSION (echo ERROR: no version in tools\oxo_factory_version.txt 1>&2 & exit /b 1)
set "OUT_NAME=OxoFactory-%VERSION%-Windows"
echo ==^> Oxo Factory %VERSION% Windows installer ^(%FACTORY_SRC%^)

rem ------------------------------------------------------------ 1. stage
if exist "%DIST_DIR%" rmdir /s /q "%DIST_DIR%"
mkdir "%STAGE_DIR%"
if not exist "%LICENSE_SRC%" (
    echo ERROR: missing %LICENSE_SRC% 1>&2
    exit /b 1
)
robocopy "%FACTORY_SRC%" "%STAGE_DIR%\Oxo Factory" /MIR /XF .DS_Store .gitkeep /NFL /NDL /NJH /NJS /NP >nul
if errorlevel 8 (echo ERROR: staging copy failed 1>&2 & exit /b 1)
copy /y "%LICENSE_SRC%" "%STAGE_DIR%\Oxo Factory\LICENSE.txt" >nul || (echo ERROR: staging copy failed ^(LICENSE.txt^) 1>&2 & exit /b 1)
for %%D in (Samples Tracks Kits Pads) do if not exist "%STAGE_DIR%\Oxo Factory\%%D\" goto incomplete

rem ------------------------------------------------------------ 2. check
where py >nul 2>nul
if errorlevel 1 (
    echo !!! Python launcher ^(py^) not found: the Oxo Factory check is SKIPPED.
) else (
    set "NO_COLOR=1"
    set "PYTHONIOENCODING=utf-8"
    py -3 "%REPO_DIR%\tools\packs\convert_to_factory.py" --check --out "%STAGE_DIR%\Oxo Factory" --free "%FREE_SRC%"
    if errorlevel 1 (echo ERROR: the Oxo Factory failed its check ^(above^) 1>&2 & exit /b 1)
)

rem -------------------------------------------------------- 3. installer
rem Not %%WIX%%: WiX 3's installer sets that variable.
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
set "MV1=" & set "MV2=" & set "MV3=" & set "MV4="
for /f "tokens=1-4 delims=." %%a in ("%VERSION%") do (set "MV1=%%a" & set "MV2=%%b" & set "MV3=%%c" & set "MV4=%%d")
if not defined MV2 set "MV2=0"
if not defined MV3 set "MV3=0"
if not defined MV4 set "MV4=0"
set "MSI_VERSION=%MV1%.%MV2%.%MV3%.%MV4%"
set "INSTALLER=%DIST_DIR%\%OUT_NAME%.msi"
echo ==^> Building the installer ^(WiX, version %MSI_VERSION%^)
"%WIX_EXE%" build -arch x64 -culture en-US -ext WixToolset.UI.wixext -loc "%RES_DIR%\oxo_factory.wxl" -d "OxoMsiVersion=%MSI_VERSION%" -d "OxoStageDir=%STAGE_DIR%" -o "%INSTALLER%" "%RES_DIR%\oxo_factory.wxs"
if errorlevel 1 (echo ERROR: wix build failed 1>&2 & exit /b 1)
if exist "%DIST_DIR%\%OUT_NAME%.wixpdb" del /q "%DIST_DIR%\%OUT_NAME%.wixpdb"
if not exist "%INSTALLER%" (echo ERROR: installer not produced: %INSTALLER% 1>&2 & exit /b 1)
call :sign "%INSTALLER%"
if errorlevel 1 exit /b 1

rem -------------------------------------------------------------- 4. zip
rem The zip is the download (mail gateways / browsers treat a bare installer
rem harder) and carries README.pdf (walks the user through the SmartScreen
rem screen an unsigned msi shows), one %OUT_NAME%\ folder inside.
if not exist "%RES_DIR%\README.pdf" (
    echo ERROR: missing %RES_DIR%\README.pdf ^(it ships inside the zip^) 1>&2
    exit /b 1
)
set "ZIP=%DIST_DIR%\%OUT_NAME%.zip"
set "PAYLOAD=%DIST_DIR%\%OUT_NAME%"
echo ==^> Zipping installer + README + LICENSE
mkdir "%PAYLOAD%" || (echo ERROR: cannot create %PAYLOAD% 1>&2 & exit /b 1)
copy /y "%INSTALLER%" "%PAYLOAD%\" >nul || (echo ERROR: zip payload copy failed ^(msi^) 1>&2 & exit /b 1)
copy /y "%RES_DIR%\README.pdf" "%PAYLOAD%\" >nul || (echo ERROR: zip payload copy failed ^(pdf^) 1>&2 & exit /b 1)
copy /y "%LICENSE_SRC%" "%PAYLOAD%\LICENSE.txt" >nul || (echo ERROR: zip payload copy failed ^(LICENSE.txt^) 1>&2 & exit /b 1)
powershell -NoProfile -Command "Add-Type -AssemblyName System.IO.Compression.FileSystem; [System.IO.Compression.ZipFile]::CreateFromDirectory($env:PAYLOAD, $env:ZIP, [System.IO.Compression.CompressionLevel]::Optimal, $true)"
if errorlevel 1 (echo ERROR: zip failed 1>&2 & exit /b 1)
rmdir /s /q "%PAYLOAD%"

echo ==^> Done
echo installer: %INSTALLER%
echo zip:       %ZIP%  ^(%OUT_NAME%\ : msi + README.pdf + LICENSE.txt^)
exit /b 0

rem ===========================================================================
rem  helpers (tools\prepare_win_installer.cmd's)
rem ===========================================================================

:sign
if not defined OXO_WIN_SIGN_SHA1 if not defined OXO_WIN_SIGN_PFX exit /b 0
if not defined SIGNTOOL call :find_signtool
if not defined SIGNTOOL (echo ERROR: signtool.exe not found ^(install the Windows SDK^) 1>&2 & exit /b 1)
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
for /f "delims=" %%F in ('dir /b /s "%ProgramFiles(x86)%\Windows Kits\10\bin\signtool.exe" 2^>nul ^| findstr /i "\\x64\\"') do set "SIGNTOOL=%%F"
exit /b 0

:incomplete
echo ERROR: the staged Oxo Factory is incomplete - it must hold Samples, 1>&2
echo        Tracks, Kits and Pads. 1>&2
exit /b 1
