@echo off
setlocal EnableExtensions
pushd "%~dp0" || exit /b 1

set "WQ_FORMAT_MODE=--diff"
if /i "%~1"=="--apply" set "WQ_FORMAT_MODE=--force"
if not "%~2"=="" goto :usage
if not "%~1"=="" if /i not "%~1"=="--apply" goto :usage

where clang-format.exe >nul 2>&1 && where git-clang-format.bat >nul 2>&1
if errorlevel 1 (
    echo [ERROR] clang-format.exe and git-clang-format.bat must be in PATH.
    popd
    exit /b 1
)

rem The preview hashes files into temporary Git trees without changing their line endings.
if "%WQ_FORMAT_MODE%"=="--diff" call :quiet_preview
call git-clang-format.bat %WQ_FORMAT_MODE% HEAD -- apps src
set "WQ_FORMAT_RESULT=%ERRORLEVEL%"
popd
exit /b %WQ_FORMAT_RESULT%

:quiet_preview
if not defined GIT_CONFIG_COUNT set "GIT_CONFIG_COUNT=0"
set "GIT_CONFIG_KEY_%GIT_CONFIG_COUNT%=core.safecrlf"
set "GIT_CONFIG_VALUE_%GIT_CONFIG_COUNT%=false"
set /a GIT_CONFIG_COUNT+=1
exit /b 0

:usage
echo Usage: .clang-format.bat [--apply]
popd
exit /b 1
