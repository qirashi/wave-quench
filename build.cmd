@echo off
rem Builds Wave Quench with Visual Studio 2026 (x64) and puts a portable
rem folder into "WaveQuench-Release": WaveQuench.exe, WaveQuenchCLI.exe, the Qt runtime and
rem the codec DLLs of vgmstream (Vorbis, FFmpeg).
rem
rem   build.cmd            Release build into .\WaveQuench-Release
rem   build.cmd debug      Debug build into .\WaveQuench-Debug
rem   build.cmd cli        The command line tool only, no Qt needed
rem
rem Qt is taken from QT6_HOME_64 (e.g. C:\Qt\6.10.0\msvc2022_64).

setlocal EnableExtensions
cd /d "%~dp0"

set "CONFIG=release"
set "OUTPUT=%~dp0WaveQuench-Release"
set "GUI=ON"
for %%a in (%*) do (
    if /i "%%~a"=="debug" (
        set "CONFIG=debug"
        set "OUTPUT=%~dp0WaveQuench-Debug"
    ) else if /i "%%~a"=="cli" (
        set "GUI=OFF"
    ) else (
        echo [ERROR] Unknown argument: %%~a
        echo         Usage: build.cmd [debug] [cli]
        exit /b 1
    )
)

if "%GUI%"=="ON" if not defined QT6_HOME_64 (
    echo [ERROR] QT6_HOME_64 is not set. Point it to the Qt kit, e.g.:
    echo         set QT6_HOME_64=C:\Qt\6.10.0\msvc2022_64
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

echo === Configure (%CONFIG%)
cmake --preset %CONFIG% -DWAVEQUENCH_BUILD_GUI=%GUI% || goto :failed

echo === Build
cmake --build --preset %CONFIG% || goto :failed

echo === Deploy to %OUTPUT%
if exist "%OUTPUT%" rmdir /s /q "%OUTPUT%" 2>nul
rem The folder itself may stay when it is open in Explorer or a terminal; only
rem files left in it mean the program is still running.
if exist "%OUTPUT%" dir /b /a "%OUTPUT%" | findstr "^" >nul && (
    echo [ERROR] Cannot clean "%OUTPUT%". Close WaveQuench and try again.
    exit /b 1
)
cmake --install build\%CONFIG% --prefix "%OUTPUT%" || goto :failed

echo.
echo === Done: %OUTPUT%
exit /b 0

:failed
echo.
echo [ERROR] Build failed.
exit /b 1
