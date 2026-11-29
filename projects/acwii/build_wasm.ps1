# Configure and compile the City Folk WebAssembly target in build\acwii\ws, using only
# WebCompiled's pinned portable toolchain in tools\ (install it with: build.bat --tools-only).
# Usage: powershell -ExecutionPolicy Bypass -File projects\acwii\build_wasm.ps1 [-Configure] [-Build]
param([switch]$Configure, [switch]$Build)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$b = Join-Path $root 'build\acwii'
$tools = Join-Path $root 'tools'

# Git Bash/MSYS leaks these into cmd; with them emsdk writes a POSIX PATH and cmd cannot find emcc.
foreach ($leak in 'MSYSTEM', 'NoDefaultCurrentDirectoryInExePath') {
    [Environment]::SetEnvironmentVariable($leak, $null, 'Process')
}
$env:PATH = "$tools\cmake\bin;$tools\ninja;$tools\python;$env:PATH"

# Emscripten environment for this process only, the way web\windows\build-windows.ps1 sets it.
$emsdk = Join-Path $tools 'emsdk'
$envFile = Join-Path $emsdk 'emsdk_set_env.ps1'
Remove-Item -LiteralPath $envFile -Force -ErrorAction SilentlyContinue
$env:EMSDK_POWERSHELL = '1'
& "$tools\python\python.exe" (Join-Path $emsdk 'emsdk.py') construct_env | Out-Null
Remove-Item Env:EMSDK_POWERSHELL -ErrorAction SilentlyContinue
if (-not (Test-Path -LiteralPath $envFile)) { throw 'emsdk construct_env wrote no environment file' }
foreach ($line in Get-Content -LiteralPath $envFile) {
    $m = [regex]::Match($line, '^\$env:([A-Za-z_][A-Za-z0-9_]*)="(.*)"\s*$')
    if ($m.Success) { [Environment]::SetEnvironmentVariable($m.Groups[1].Value, $m.Groups[2].Value, 'Process') }
}
Remove-Item -LiteralPath $envFile -Force -ErrorAction SilentlyContinue
$env:EMSDK_QUIET = '1'

$jobs = [Environment]::ProcessorCount
if ($Configure -or -not (Test-Path (Join-Path $b 'wasm\CMakeCache.txt'))) {
    & cmd.exe /d /c emcmake cmake -S "$b\ws\runtime" -B "$b\wasm" -G Ninja -DCMAKE_BUILD_TYPE=Release `
        "-DMKW_PLATFORM_WEB_DIST=$b\dist" "-DMKW_TRANSLATED_COMPILE_JOBS=$jobs" `
        "-DMKW_WEB_PREBUILT_DIR=$b\web-prebuilt" "-DMKW_GENERATED_ROOT=$b" `
        "-DMKW_TRANSLATED_SHARD_MANIFEST=$b\generated\build_shards\shards.cmake"
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}
if ($Build) {
    # -k 0: keep going past errors so one run lists every failing file.
    & cmd.exe /d /c cmake --build "$b\wasm" --target WiiCompiled --parallel $jobs -- -k 0
    exit $LASTEXITCODE
}
