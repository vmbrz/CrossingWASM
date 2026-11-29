@echo off
rem CrossingWASM: build Animal Crossing: Let's Go to the City (European disc, RUUP01) for the web.
rem Put your disc image (.wbfs .iso .rvz .wia .ciso .gcz) or extracted disc folder in web\game,
rem or drag it onto this file, then run it. The first run downloads the toolchain into tools\.
setlocal
cd /d "%~dp0"
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0projects\acwii\build_all.ps1" %*
if errorlevel 1 (echo. & echo Build failed; see the messages above.) else (echo. & echo Build finished. Run play-crossingwasm.bat to play.)
pause
