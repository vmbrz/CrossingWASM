@echo off
rem CrossingWASM: host the build on this PC and open it in the browser.
rem Add --lan to let other devices on your network connect (uses a self-signed HTTPS certificate).
setlocal
cd /d "%~dp0"
if not exist "build\acwii\dist\products.json" (echo Nothing to host yet: run build-crossingwasm.bat first. & pause & exit /b 1)
set "PORT=3000"
start "" "http://localhost:%PORT%/"
"%~dp0tools\python\python.exe" -I "%~dp0web\serve.py" --dir "%~dp0build\acwii\dist" --port %PORT% %*
pause
