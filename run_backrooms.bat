@echo off
cd /d "%~dp0"
if not exist "build\Backrooms.exe" (
    echo Backrooms.exe was not found. Run bash build_ucrt64.sh in MSYS2 UCRT64 first.
    pause
    exit /b 1
)
echo WASD: move    Mouse: look    F9: screenshot    Esc: quit
echo F9 screenshots are saved under screenshots\opengl.
"build\Backrooms.exe" %*
set "result=%errorlevel%"
if not "%result%"=="0" pause
exit /b %result%
