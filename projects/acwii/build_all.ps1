# CrossingWASM: Animal Crossing: Let's Go to the City (RUUP01) for the web. The whole Windows build,
# from the user's own disc to the site in build\acwii\dist. Only WebCompiled's pinned portable toolchain in
# tools\ is used (installed on the first run). Every step is the one
# projects\acwii\README.md documents; each script fails loudly on a mismatch.
#
# Usage: powershell -ExecutionPolicy Bypass -File projects\acwii\build_all.ps1 [-Disc <image or folder>]
#   -Disc defaults to the one disc image (.wbfs .iso .rvz .wia .ciso .gcz) or extracted folder
#   (with sys\main.dol, directly or in DATA\) in web\game.
# -Symbols: a folder with symbols.txt and rels\ (exact function starts); defaults to the bundled
#   projects\acwii\symbols\RUUP01 from the City Folk PC port. Pass -Symbols none to build the
#   function map heuristically instead (make_function_map.py; less exact).
param([string]$Disc = '', [string]$Symbols = '')
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
Set-Location $root
$tools = Join-Path $root 'tools'
$b = Join-Path $root 'build\acwii'
if (-not $Symbols) { $Symbols = Join-Path $PSScriptRoot 'symbols\RUUP01' }
if ($Symbols -eq 'none') { $Symbols = '' }
New-Item -ItemType Directory -Force -Path $b | Out-Null

function Step($n, $text) { Write-Host ''; Write-Host "[$n] $text" -ForegroundColor Green }
function Run($exe) {
    & $exe @args
    if ($LASTEXITCODE -ne 0) { throw "$exe exited with $LASTEXITCODE" }
}

# 1. Disc: an image is extracted once with nodtool; an extracted folder is used as is.
if (-not $Disc) {
    $game = Join-Path $root 'web\game'
    $found = @(Get-ChildItem -LiteralPath $game -File -ErrorAction SilentlyContinue |
        Where-Object { $_.Extension -match '^\.(wbfs|iso|rvz|wia|ciso|gcz)$' }) +
        @(@(Get-Item -LiteralPath $game) + @(Get-ChildItem -LiteralPath $game -Directory -ErrorAction SilentlyContinue) |
        ForEach-Object { $_.FullName, (Join-Path $_.FullName 'DATA') } |
        Where-Object { Test-Path -LiteralPath (Join-Path $_ 'sys\main.dol') } | ForEach-Object { Get-Item -LiteralPath $_ })
    if ($found.Count -ne 1) { throw "Put exactly one RUUP01 disc image or extracted folder in web\game, or pass -Disc." }
    $Disc = $found[0].FullName
}

# 2. Toolchain (first run downloads it; later runs only check it).
Step 1 'toolchain'
foreach ($leak in 'MSYSTEM', 'NoDefaultCurrentDirectoryInExePath') { [Environment]::SetEnvironmentVariable($leak, $null, 'Process') }
Run "$env:SystemRoot\System32\WindowsPowerShell\v1.0\powershell.exe" -NoProfile -ExecutionPolicy Bypass `
    -File (Join-Path $root 'web\windows\build-windows.ps1') --tools-only --no-open-folder
$py = Join-Path $tools 'python\python.exe'
$dotnet = Join-Path $tools 'dotnet\dotnet.exe'

Step 2 'disc'
if (Test-Path -LiteralPath (Join-Path $Disc 'sys\main.dol')) {
    $discRoot = $Disc
} else {
    $discRoot = Join-Path $b 'disc'
    if (-not (Test-Path -LiteralPath (Join-Path $discRoot 'sys\main.dol'))) {
        Run (Join-Path $tools 'nodtool\nodtool.exe') extract $Disc $discRoot -q
    }
}
Write-Host "    disc: $discRoot"

Step 3 'link the 187 RELs, build the function map, retarget the runtime'
Run $py -I projects\acwii\link_rels.py $discRoot $b
if ($Symbols) {
    Run $py -I projects\acwii\symbols_map.py $Symbols $discRoot "$b\rel_layout.json" "$b\MAP.txt"
} else {
    Run $py -I projects\acwii\make_function_map.py "$b\main_rels.dol" "$b\MAP.txt" "$b\rel_layout.json"
}
Run $py -I projects\acwii\retarget_runtime.py runtime\src "$b\runtime-src" --rel-layout "$b\rel_layout.inc" --report "$b\retarget_report.txt"
Run $py -I projects\acwii\test_retarget_runtime.py
Run $py -I projects\acwii\test_os_link.py $discRoot $b

Step 4 'translate PowerPC to C++ (WebCompiled translator)'
$translator = Join-Path $root 'translator\src\Translator.Cli\bin\Release\net8.0\Translator.Cli.dll'
if (-not (Test-Path -LiteralPath $translator)) {
    Run $dotnet build translator\src\Translator.Cli\Translator.Cli.csproj -c Release -nologo -v q
}
$g = Join-Path $b 'generated'
Run $dotnet $translator translate-recursive 0x8000403C --project projects\acwii\recomp.yml --outdir "$g\functions" `
    --output-metadata "$g\base_translation_metadata.json" --production-source-bundle "$g\base_translation_sources.bin" `
    --no-function-files --prune-stale
Run $dotnet $translator generate-data-init --project projects\acwii\recomp.yml
Run $py -I projects\acwii\make_workspace.py  # the shards name the workspace's runtime sources
Run $dotnet $translator emit-build-shards --project projects\acwii\recomp.yml --base-metadata "$g\base_translation_metadata.json" `
    --base-functions-dir "$g\functions" --native-source-dir "$b\ws\runtime\src" --out "$g\build_shards"

Step 5 'compile to WebAssembly (the long step)'
$prebuilt = Join-Path $b 'web-prebuilt'
if (-not (Test-Path -LiteralPath (Join-Path $prebuilt 'web_prebuilt.cmake'))) {
    $archive = Join-Path $root 'web\prebuilt\web-prebuilt.tar.xz'
    $want = ((Get-Content -LiteralPath "$archive.sha256") -split '\s+')[0]
    if ((Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash.ToLower() -ne $want) { throw 'web-prebuilt.tar.xz does not match its .sha256' }
    Run tar -xJf $archive -C $b
}
Run "$env:SystemRoot\System32\WindowsPowerShell\v1.0\powershell.exe" -NoProfile -ExecutionPolicy Bypass `
    -File projects\acwii\build_wasm.ps1 -Build

Step 6 'assemble the site'
Run $py -I projects\acwii\make_dist.py $discRoot
Write-Host ''
Write-Host 'Done. Double-click play-crossingwasm.bat to play.' -ForegroundColor Green
