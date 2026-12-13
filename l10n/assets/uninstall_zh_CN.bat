@echo off
setlocal
cd /d "%~dp0"

if not exist "Qt6Test_orig.dll" (
    if exist "zh_CN.settings.json" del /F /Q "zh_CN.settings.json"
    if defined APPDATA if exist "%APPDATA%\Compositor Windows\zh_CN.settings.json" del /F /Q "%APPDATA%\Compositor Windows\zh_CN.settings.json"
    echo [Compositor L10N] Qt6Test_orig.dll not found. Stock English may already be active.
    exit /b 0
)

copy /Y "Qt6Test_orig.dll" "Qt6Test.dll" >nul
if errorlevel 1 (
    echo [Compositor L10N] Failed to restore Qt6Test.dll. Close Compositor.exe first and try again.
    exit /b 1
)

if exist "zh_CN.settings.json" del /F /Q "zh_CN.settings.json"
if defined APPDATA if exist "%APPDATA%\Compositor Windows\zh_CN.settings.json" del /F /Q "%APPDATA%\Compositor Windows\zh_CN.settings.json"

echo [Compositor L10N] Restored stock English Qt6Test.dll successfully.
exit /b 0
