@echo off
rem Builds Wave Quench with Visual Studio 2026 (x64).
rem
rem   build.cmd            Choose a release package
rem   build.cmd portable   Release with app-local MSVC DLLs
rem   build.cmd system     Release requiring the installed VC++ Redistributable
rem   build.cmd both       Build once and install both release packages
rem   build.cmd debug      Debug build into .\WaveQuench-Debug
rem   build.cmd cli        The command line tool only, no Qt needed
setlocal EnableExtensions
cd /d "%~dp0"

set "CONFIG=release"
set "GUI=ON"
set "PACKAGE="
for %%a in (%*) do (
    if /i "%%~a"=="debug" (
        set "CONFIG=debug"
    ) else if /i "%%~a"=="cli" (
        set "GUI=OFF"
    ) else if /i "%%~a"=="portable" (
        set "PACKAGE=portable"
    ) else if /i "%%~a"=="system" (
        set "PACKAGE=system"
    ) else if /i "%%~a"=="both" (
        set "PACKAGE=both"
    ) else (
        echo [ERROR] Unknown argument: %%~a
        goto :usage
    )
)

if defined PACKAGE if "%CONFIG%"=="debug" goto :usage
if defined PACKAGE if "%GUI%"=="OFF" goto :usage
if "%~1"=="" (
    choice /c 123 /n /m "[1] With MSVC DLLs  [2] Without MSVC DLLs  [3] Both: "
    if errorlevel 4 exit /b 1
    if errorlevel 3 (
        set "PACKAGE=both"
    ) else if errorlevel 2 (
        set "PACKAGE=system"
    ) else if errorlevel 1 (
        set "PACKAGE=portable"
    ) else (
        exit /b 1
    )
)

if "%GUI%"=="ON" if not defined QT6_HOME_64 (
    echo [ERROR] QT6_HOME_64 is not set. Point it to the Qt kit, e.g.:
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

set "PACKAGE_RUNTIME=OFF"
if "%PACKAGE%"=="portable" set "PACKAGE_RUNTIME=ON"
if "%PACKAGE%"=="both" set "PACKAGE_RUNTIME=ON"
if "%CONFIG%"=="release" if "%GUI%"=="OFF" set "PACKAGE_RUNTIME=ON"

echo === Configure (%CONFIG%)
cmake --preset %CONFIG% -DWAVEQUENCH_BUILD_GUI=%GUI% -DWAVEQUENCH_PACKAGE_MSVC_RUNTIME=%PACKAGE_RUNTIME% || goto :failed

echo === Build
cmake --build --preset %CONFIG% || goto :failed

if "%PACKAGE%"=="portable" call :deploy WaveQuench-Release msvc || goto :failed
if "%PACKAGE%"=="system" call :deploy WaveQuench-Release-NoMSVC || goto :failed
if "%PACKAGE%"=="both" (
    call :deploy WaveQuench-Release msvc || goto :failed
    call :deploy WaveQuench-Release-NoMSVC || goto :failed
)
if "%CONFIG%-%GUI%"=="release-OFF" call :deploy WaveQuench-CLI msvc || goto :failed
if "%CONFIG%-%GUI%"=="debug-OFF" call :deploy WaveQuench-Debug-CLI || goto :failed
if "%CONFIG%-%GUI%"=="debug-ON" call :deploy WaveQuench-Debug || goto :failed
exit /b 0

:deploy
set "WQ_PACKAGE_OUTPUT=%~dp0%~1"
echo === Deploy to "%WQ_PACKAGE_OUTPUT%"
if exist "%WQ_PACKAGE_OUTPUT%" (
    powershell.exe -NoProfile -Command "$ErrorActionPreference = 'Stop'; $item = Get-Item -LiteralPath $env:WQ_PACKAGE_OUTPUT -Force; if ($item.FullName -ne $env:WQ_PACKAGE_OUTPUT -or ($item.Attributes -band [IO.FileAttributes]::ReparsePoint)) { throw 'Unexpected release directory' }; Remove-Item -LiteralPath $item.FullName -Recurse -Force" || exit /b 1
)
cmake --install build\%CONFIG% --prefix "%WQ_PACKAGE_OUTPUT%" || exit /b 1
if "%~2"=="msvc" cmake --install build\%CONFIG% --prefix "%WQ_PACKAGE_OUTPUT%" --component MSVCRuntime || exit /b 1
echo === Done: "%WQ_PACKAGE_OUTPUT%"
exit /b 0

:usage
echo Usage: build.cmd [portable ^| system ^| both ^| debug [cli] ^| cli]
exit /b 1

:failed
echo.
echo [ERROR] Build failed.
exit /b 1
