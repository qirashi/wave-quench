@echo off
rem Builds Wave Quench with Visual Studio 2026 (x64).
rem
rem   build.cmd                 Choose a build (Enter selects local Release)
rem   build.cmd release [cli]   Local Release with the system MSVC runtime
rem   build.cmd debug [cli]     Local Debug with the system MSVC runtime
rem   build.cmd portable [cli]  Release package with app-local MSVC DLLs
rem   build.cmd cli             Local Release of the CLI only, no Qt needed
rem   build.cmd linux [release | debug] [cli | gui | tests]   Linux build through WSL
setlocal EnableExtensions
cd /d "%~dp0"
set "WQ_LINUX_MODE="
set "WQ_LINUX_TARGET="
if /i "%~1"=="linux" (
    if not "%~4"=="" goto :usage
    set "WQ_LINUX_MODE=%~2"
    set "WQ_LINUX_TARGET=%~3"
    goto :linux
)

set "CONFIG="
set "GUI=ON"
set "PORTABLE=OFF"
for %%a in (%*) do (
    if /i "%%~a"=="release" (
        if defined CONFIG goto :usage
        set "CONFIG=release"
    ) else if /i "%%~a"=="debug" (
        if defined CONFIG goto :usage
        set "CONFIG=debug"
    ) else if /i "%%~a"=="cli" (
        set "GUI=OFF"
    ) else if /i "%%~a"=="portable" (
        set "PORTABLE=ON"
    ) else (
        echo [ERROR] Unknown argument: %%~a
        goto :usage
    )
)

if "%~1"=="" call :choose_build || exit /b 1
if defined WQ_LINUX_MODE goto :linux
if not defined CONFIG set "CONFIG=release"
if "%CONFIG%-%PORTABLE%"=="debug-ON" goto :usage

rem Do not update the Windows binaries while they are running.
powershell.exe -NoProfile -Command "$ErrorActionPreference = 'Stop'; $running = @(Get-Process -Name 'wave-quench', 'wave-quench-player', 'wave-quench-cli' -ErrorAction SilentlyContinue); if ($running.Count) { foreach ($p in $running) { Write-Host ('[ERROR] Running: {0}.exe (PID {1}) {2}' -f $p.ProcessName, $p.Id, $p.Path) }; Write-Host '[ERROR] Close Wave Quench before continuing.'; exit 1 }; exit 0"
if errorlevel 1 exit /b 1

set "WQ_PACKAGE_NAME=WaveQuench-Windows-Release"
if "%CONFIG%"=="debug" set "WQ_PACKAGE_NAME=WaveQuench-Windows-Debug"
if "%PORTABLE%"=="ON" set "WQ_PACKAGE_NAME=%WQ_PACKAGE_NAME%-Portable"
if "%GUI%"=="OFF" set "WQ_PACKAGE_NAME=%WQ_PACKAGE_NAME%-CLI"
set "WQ_PACKAGE_OUTPUT=%~dp0%WQ_PACKAGE_NAME%"

if "%GUI%"=="ON" if not defined QT6_HOME_64 (
    echo [ERROR] QT6_HOME_64 is not set. Point it to the MSVC x64 Qt kit,
    echo         or build the command line tool alone: build.cmd cli
    exit /b 1
)

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" (
    echo [ERROR] vswhere.exe not found; is Visual Studio installed?
    exit /b 1
)
set "VSDIR="
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -version [18.0^,19.0^) -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
if not defined VSDIR (
    echo [ERROR] Visual Studio 2026 with the C++ workload was not found.
    exit /b 1
)

echo === Visual Studio: %VSDIR%
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1

rem Keep CMake's /showIncludes detection and Ninja's build in UTF-8.
for /f "tokens=2 delims=:" %%C in ('chcp') do set "WQ_ORIGINAL_CODE_PAGE=%%C"
if not defined WQ_ORIGINAL_CODE_PAGE goto :failed
chcp 65001 >nul || goto :failed
call :build_and_deploy
set "WQ_BUILD_EXIT=%errorlevel%"
chcp %WQ_ORIGINAL_CODE_PAGE% >nul
exit /b %WQ_BUILD_EXIT%

:linux
if defined QT6_HOME_LINUX set "WSLENV=QT6_HOME_LINUX/u:%WSLENV%"
wsl.exe --cd "%CD%" -- bash ./build-linux.sh "%WQ_LINUX_MODE%" "%WQ_LINUX_TARGET%"
exit /b %errorlevel%

:build_and_deploy
echo === Configure (%CONFIG%)
rem Refresh caches created before the code page was fixed. CMake
rem redetects the localized prefix and rebuilds the affected objects once.
set "WQ_CONFIGURE_FRESH="
if exist "build\%CONFIG%\CMakeCache.txt" if not exist "build\%CONFIG%\CMakeFiles\wavequench-ninja-utf8" set "WQ_CONFIGURE_FRESH=--fresh"
rem Resolve the Qt kit again when configuring so cached paths cannot override QT6_HOME_64.
cmake --preset %CONFIG% %WQ_CONFIGURE_FRESH% -U "Qt6*_DIR" -DWAVEQUENCH_BUILD_GUI=%GUI% -DWAVEQUENCH_BUILD_TESTS=OFF -DWAVEQUENCH_PACKAGE_MSVC_RUNTIME=%PORTABLE% || goto :failed
if defined WQ_CONFIGURE_FRESH (
    echo === Refresh build outputs once
    cmake --build --preset %CONFIG% --target clean || goto :failed
)
if not exist "build\%CONFIG%\CMakeFiles\wavequench-ninja-utf8" type nul > "build\%CONFIG%\CMakeFiles\wavequench-ninja-utf8" || goto :failed

echo === Build
cmake --build --preset %CONFIG% || goto :failed

echo === Deploy to "%WQ_PACKAGE_OUTPUT%"
if "%PORTABLE%"=="ON" if exist "%WQ_PACKAGE_OUTPUT%" (
    powershell.exe -NoProfile -Command "$ErrorActionPreference = 'Stop'; $item = Get-Item -LiteralPath $env:WQ_PACKAGE_OUTPUT -Force; if ($item.FullName -ne $env:WQ_PACKAGE_OUTPUT -or !$item.PSIsContainer -or ($item.Attributes -band [IO.FileAttributes]::ReparsePoint)) { throw 'Unexpected release directory' }; Remove-Item -LiteralPath $item.FullName -Recurse -Force" || goto :failed
)
cmake --install build\%CONFIG% --prefix "%WQ_PACKAGE_OUTPUT%" || goto :failed
if "%PORTABLE%"=="ON" (
    cmake --install build\%CONFIG% --prefix "%WQ_PACKAGE_OUTPUT%" --component MSVCRuntime || goto :failed
)
echo === Done: "%WQ_PACKAGE_OUTPUT%"
exit /b 0

:choose_build
powershell.exe -NoLogo -NoProfile -Command ^
    "$r = [Console]::IsInputRedirected;" ^
    "Write-Host '[0/Enter] - [Windows GUI Release]';" ^
    "Write-Host;" ^
    "Write-Host 'Windows GUI: [0] Release  [1] Debug  [2] Release Portable';" ^
    "Write-Host 'Windows CLI: [3] Release  [4] Debug  [5] Release Portable';" ^
    "Write-Host;" ^
    "Write-Host 'Linux GUI:   [6] Release  [7] Debug';" ^
    "Write-Host 'Linux CLI:   [8] Release  [9] Debug';" ^
    "Write-Host;" ^
    "Write-Host '> ' -NoNewline;" ^
    "if ($r) { $key = ([string][Console]::ReadLine()).Trim() } else { $key = [Console]::ReadKey($true).KeyChar };" ^
    "if ([string]::IsNullOrEmpty($key) -or $key -eq [char]13) { if (-not $r) { Write-Host '0' }; exit 0 };" ^
    "if ([string]$key -match '^[0-9]$') { if (-not $r) { Write-Host $key }; exit ([int][string]$key) };" ^
    "if (-not $r) { Write-Host }; exit 10"
set "WQ_CHOICE=%errorlevel%"
if "%WQ_CHOICE%"=="0" exit /b 0
if "%WQ_CHOICE%"=="1" (
    set "CONFIG=debug"
    exit /b 0
)
if "%WQ_CHOICE%"=="2" (
    set "PORTABLE=ON"
    exit /b 0
)
if "%WQ_CHOICE%"=="3" (
    set "GUI=OFF"
    exit /b 0
)
if "%WQ_CHOICE%"=="4" (
    set "CONFIG=debug"
    set "GUI=OFF"
    exit /b 0
)
if "%WQ_CHOICE%"=="5" (
    set "PORTABLE=ON"
    set "GUI=OFF"
    exit /b 0
)
if "%WQ_CHOICE%"=="6" (
    set "WQ_LINUX_MODE=release"
    set "WQ_LINUX_TARGET=gui"
    exit /b 0
)
if "%WQ_CHOICE%"=="7" (
    set "WQ_LINUX_MODE=debug"
    set "WQ_LINUX_TARGET=gui"
    exit /b 0
)
if "%WQ_CHOICE%"=="8" (
    set "WQ_LINUX_MODE=release"
    set "WQ_LINUX_TARGET=cli"
    exit /b 0
)
if "%WQ_CHOICE%"=="9" (
    set "WQ_LINUX_MODE=debug"
    set "WQ_LINUX_TARGET=cli"
    exit /b 0
)
echo [ERROR] Choose a number from 0 to 9.
exit /b 1

:usage
echo Usage: build.cmd [release ^| debug ^| portable] [cli]
echo        build.cmd linux [release ^| debug] [cli ^| gui ^| tests]
exit /b 1

:failed
echo.
echo [ERROR] Build failed.
exit /b 1
