@echo off
setlocal EnableExtensions
cd /d "%~dp0"
set "CONFIG=Release"
if /i "%~1"=="debug" set "CONFIG=Debug"
if not "%~1"=="" if /i not "%~1"=="debug" if /i not "%~1"=="release" goto :usage
if not "%~3"=="" goto :usage
if not "%~2"=="" set "WQ_TESTDATA=%~f2"
if not defined WQ_TESTDATA set "WQ_TESTDATA=%~dp0external\wwiserlib\testdata"
if not exist "%WQ_TESTDATA%\" (
    echo [WARNING] No testdata directory; real-bank tests will be skipped.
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
set "DIR=build\tests-%CONFIG%"
cmake -S . -B "%DIR%" -G Ninja -DCMAKE_BUILD_TYPE=%CONFIG% -DWAVEQUENCH_BUILD_GUI=OFF -DWAVEQUENCH_BUILD_TESTS=ON "-DWWISER_TESTDATA_DIR=%WQ_TESTDATA%" || exit /b 1
cmake --build "%DIR%" || exit /b 1
ctest --test-dir "%DIR%" --output-on-failure --no-tests=error
exit /b %errorlevel%

:usage
echo Usage: test.cmd [release ^| debug] [testdata-folder]
exit /b 1
