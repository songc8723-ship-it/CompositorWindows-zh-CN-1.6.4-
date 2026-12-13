param(
    [string]$TargetAppDir = ""
)

$ErrorActionPreference = 'Stop'

$l10nDir  = $PSScriptRoot
$repoRoot = Split-Path -Parent $l10nDir

if ([string]::IsNullOrWhiteSpace($TargetAppDir)) {
    $TargetAppDir = Join-Path $repoRoot "CompositorWindows-1.6.4\CompositorWindows"
}

if (-not (Test-Path -LiteralPath (Join-Path $TargetAppDir "Compositor.exe"))) {
    throw "Compositor.exe not found in target directory: $TargetAppDir"
}

$builtDll  = Join-Path $l10nDir "build\Qt6Test.dll"
$buildPs1  = Join-Path $l10nDir "build.ps1"
$dictJson  = Join-Path $l10nDir "assets\zh_CN.json"
$uninstBat = Join-Path $l10nDir "assets\uninstall_zh_CN.bat"

if (-not (Test-Path -LiteralPath $builtDll)) {
    & powershell -ExecutionPolicy Bypass -File $buildPs1
    if ($LASTEXITCODE -ne 0) {
        throw "build.ps1 failed with exit code $LASTEXITCODE"
    }
}

if (-not (Test-Path -LiteralPath $dictJson)) {
    throw "Missing localization dictionary: $dictJson"
}
if (-not (Test-Path -LiteralPath $uninstBat)) {
    throw "Missing uninstall script: $uninstBat"
}

$targetDll  = Join-Path $TargetAppDir "Qt6Test.dll"
$origBackup = Join-Path $TargetAppDir "Qt6Test_orig.dll"

if (-not (Test-Path -LiteralPath $origBackup)) {
    if (-not (Test-Path -LiteralPath $targetDll)) {
        throw "Neither Qt6Test_orig.dll nor stock Qt6Test.dll found in $TargetAppDir"
    }
    $stockInfo = Get-Item -LiteralPath $targetDll
    if ($stockInfo.Length -lt 200000) {
        throw "Refusing to back up small Qt6Test.dll ($($stockInfo.Length) bytes) as Qt6Test_orig.dll"
    }
    Copy-Item -LiteralPath $targetDll -Destination $origBackup -Force
    Write-Output "Backed up stock Qt6Test.dll -> Qt6Test_orig.dll ($($stockInfo.Length) bytes)"
}

Copy-Item -LiteralPath $builtDll  -Destination $targetDll -Force
Copy-Item -LiteralPath $dictJson  -Destination (Join-Path $TargetAppDir "zh_CN.json") -Force
Copy-Item -LiteralPath $uninstBat -Destination (Join-Path $TargetAppDir "uninstall_zh_CN.bat") -Force

Write-Output "Deployed Simplified Chinese localization plugin to $TargetAppDir"
