$ErrorActionPreference = 'Stop'

$l10nDir  = $PSScriptRoot
$zigExe   = Join-Path $l10nDir ".toolchain\zig\zig.exe"
$setupPs1 = Join-Path $l10nDir "tools\setup_zig.ps1"

if (-not (Test-Path $zigExe)) {
    & powershell -ExecutionPolicy Bypass -File $setupPs1
    if ($LASTEXITCODE -ne 0) {
        throw "setup_zig.ps1 failed with exit code $LASTEXITCODE"
    }
}

$buildDir = Join-Path $l10nDir "build"
if (-not (Test-Path $buildDir)) {
    New-Item -ItemType Directory -Path $buildDir -Force | Out-Null
}

$env:ZIG_GLOBAL_CACHE_DIR = Join-Path $buildDir ".zig-cache-global"
$env:ZIG_LOCAL_CACHE_DIR  = Join-Path $buildDir ".zig-cache-local"

$srcDir    = Join-Path $l10nDir "src"
$proxyMain = Join-Path $srcDir "proxy_main.c"
$iatHook   = Join-Path $srcDir "iat_hook.c"
$dictSrc   = Join-Path $srcDir "dict.c"
$qtBridge  = Join-Path $srcDir "qt_bridge.c"
$defFile   = Join-Path $srcDir "Qt6Test.def"
$outDll    = Join-Path $buildDir "Qt6Test.dll"

Write-Output "Building $outDll with portable Zig ..."
$zigArgs = @(
    "cc",
    "-target", "x86_64-windows-gnu",
    "-shared",
    "-O2",
    "-Wall",
    "-Wextra",
    "-Werror",
    "-s",
    $proxyMain,
    $iatHook,
    $dictSrc,
    $qtBridge,
    $defFile,
    "-luser32",
    "-o", $outDll
)
& $zigExe @zigArgs

if ($LASTEXITCODE -ne 0) {
    throw "zig cc build failed with exit code $LASTEXITCODE"
}

if (-not (Test-Path $outDll)) {
    throw "Expected output DLL not found at $outDll"
}

Write-Output "Built $outDll ($((Get-Item $outDll).Length) bytes)"
