@echo off
setlocal EnableExtensions
cd /d "%~dp0"

rem Do not build or test while a Wave Quench executable is running.
powershell.exe -NoProfile -Command "$ErrorActionPreference = 'Stop'; $running = @(Get-Process | Where-Object { $_.ProcessName -in @('WaveQuench', 'WaveQuenchCLI') }); if ($running.Count) { foreach ($p in $running) { Write-Host ('[ERROR] Running: {0}.exe (PID {1}) {2}' -f $p.ProcessName, $p.Id, $p.Path) }; Write-Host '[ERROR] Close Wave Quench before continuing.'; exit 1 }; exit 0"
if errorlevel 1 exit /b 1

set "CONFIG=Release"
if /i "%~1"=="debug" set "CONFIG=Debug"
if not "%~1"=="" if /i not "%~1"=="debug" if /i not "%~1"=="release" goto :usage
if not "%~4"=="" goto :usage
set "TEST_GUI=OFF"
set "GUI_TEST_TARGET="
if /i "%~2"=="gui" (
    if not "%~3"=="" goto :usage
    set "TEST_GUI=ON"
) else (
    if not "%~2"=="" set "WQ_TESTDATA=%~f2"
    if /i "%~3"=="gui" (
        set "TEST_GUI=ON"
    ) else if not "%~3"=="" goto :usage
)
if "%TEST_GUI%"=="ON" (
    if not defined QT6_HOME_64 (
        echo [ERROR] Set QT6_HOME_64 to the MSVC x64 Qt kit for GUI tests.
        exit /b 1
    )
    set "GUI_TEST_TARGET=wavequench_gui_tests"
)
if not defined WQ_TESTDATA set "WQ_TESTDATA=%~dp0tests\fixtures\wwise2019"
if not exist "%WQ_TESTDATA%\" (
    echo [WARNING] No testdata directory; bank fixture tests will be skipped.
)
echo === Test data: "%WQ_TESTDATA%"
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VSDIR="
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -version [18.0^,19.0^) -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
if not defined VSDIR (
    echo [ERROR] Visual Studio 2026 C++ workload not found.
    exit /b 1
)
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
for /f "tokens=2 delims=:" %%C in ('chcp') do set "OLD_CP=%%C"
chcp 65001 >nul || exit /b 1
call :run
set "RESULT=%errorlevel%"
chcp %OLD_CP% >nul
exit /b %RESULT%

:run
set "PRESET=release"
if /i "%CONFIG%"=="Debug" set "PRESET=debug"
set "DIR=build\%PRESET%"
set "WQ_CONFIGURE_FRESH="
if exist "%DIR%\CMakeCache.txt" if not exist "%DIR%\CMakeFiles\wavequench-ninja-utf8" set "WQ_CONFIGURE_FRESH=--fresh"
cmake --preset %PRESET% %WQ_CONFIGURE_FRESH% -U "Qt6*_DIR" -DWAVEQUENCH_BUILD_GUI=%TEST_GUI% -DWAVEQUENCH_BUILD_TESTS=ON -DWAVEQUENCH_PACKAGE_MSVC_RUNTIME=OFF "-DWWISER_TESTDATA_DIR=%WQ_TESTDATA%" || exit /b 1
if defined WQ_CONFIGURE_FRESH cmake --build --preset %PRESET% --target clean || exit /b 1
if not exist "%DIR%\CMakeFiles\wavequench-ninja-utf8" type nul > "%DIR%\CMakeFiles\wavequench-ninja-utf8" || exit /b 1
cmake --build --preset %PRESET% --target wavequench_cli wavequench_audio_tests wavequench_event_tests wavequench_action_tests wavequench_workspace_tests wavequench_project_tests wavequench_utility_tests wwiser_tests %GUI_TEST_TARGET% || exit /b 1
ctest --test-dir "%DIR%" --output-on-failure --no-tests=error
exit /b %errorlevel%

:usage
echo Usage: test.cmd [release ^| debug] [testdata-folder] [gui]
exit /b 1
