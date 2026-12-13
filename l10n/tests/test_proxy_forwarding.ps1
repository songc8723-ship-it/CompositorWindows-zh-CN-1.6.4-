$ErrorActionPreference = 'Stop'

$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..\..")).Path
$appDir   = Join-Path $repoRoot "CompositorWindows-1.6.4\CompositorWindows"
$builtDll = Join-Path $repoRoot "l10n\build\Qt6Test.dll"

if (-not (Test-Path $builtDll)) {
    throw "Built Qt6Test.dll missing"
}

function Get-PeExports {
    param([Parameter(Mandatory = $true)][string]$PePath)

    $bytes = [System.IO.File]::ReadAllBytes($PePath)
    $peOffset = [BitConverter]::ToInt32($bytes, 0x3C)
    $peSig = [BitConverter]::ToUInt32($bytes, $peOffset)
    if ($peSig -ne 0x00004550) {
        throw "Invalid PE signature in $PePath"
    }

    $coffOffset = $peOffset + 4
    $machine = [BitConverter]::ToUInt16($bytes, $coffOffset)
    if ($machine -ne 0x8664) {
        throw ("Expected x64 PE (0x8664), got 0x{0:X4}" -f $machine)
    }
    $numSections = [BitConverter]::ToUInt16($bytes, $coffOffset + 2)
    $sizeOfOptHeader = [BitConverter]::ToUInt16($bytes, $coffOffset + 16)

    $optOffset = $coffOffset + 20
    $magic = [BitConverter]::ToUInt16($bytes, $optOffset)
    if ($magic -ne 0x20B) {
        throw ("Expected PE32+ magic (0x20B), got 0x{0:X4}" -f $magic)
    }

    # Export Data Directory in PE32+ is at OptionalHeader + 112
    $exportDirRva  = [BitConverter]::ToUInt32($bytes, $optOffset + 112)
    $exportDirSize = [BitConverter]::ToUInt32($bytes, $optOffset + 116)
    if ($exportDirRva -eq 0 -or $exportDirSize -eq 0) {
        throw "PE has no Export Directory"
    }

    $secTableOffset = $optOffset + $sizeOfOptHeader
    $sections = @()
    for ($i = 0; $i -lt $numSections; $i++) {
        $sOff = $secTableOffset + ($i * 40)
        $nameBytes = $bytes[$sOff..($sOff + 7)]
        $zeroIdx = [Array]::IndexOf($nameBytes, [byte]0)
        if ($zeroIdx -ge 0) {
            if ($zeroIdx -eq 0) { $secName = "" }
            else { $secName = [System.Text.Encoding]::ASCII.GetString($nameBytes, 0, $zeroIdx) }
        } else {
            $secName = [System.Text.Encoding]::ASCII.GetString($nameBytes)
        }
        $vSize = [BitConverter]::ToUInt32($bytes, $sOff + 8)
        $vAddr = [BitConverter]::ToUInt32($bytes, $sOff + 12)
        $rSize = [BitConverter]::ToUInt32($bytes, $sOff + 16)
        $rPtr  = [BitConverter]::ToUInt32($bytes, $sOff + 20)
        $sections += [PSCustomObject]@{
            Name = $secName
            VirtualSize = $vSize
            VirtualAddress = $vAddr
            RawSize = $rSize
            RawPointer = $rPtr
        }
    }

    function Convert-RvaToOffset([uint32]$Rva) {
        foreach ($sec in $sections) {
            $span = [Math]::Max($sec.VirtualSize, $sec.RawSize)
            if ($Rva -ge $sec.VirtualAddress -and $Rva -lt ($sec.VirtualAddress + $span)) {
                return [int]($sec.RawPointer + ($Rva - $sec.VirtualAddress))
            }
        }
        throw ("Cannot map RVA 0x{0:X8} to file offset" -f $Rva)
    }

    function Read-AsciiZ([int]$Offset) {
        $end = $Offset
        while ($end -lt $bytes.Length -and $bytes[$end] -ne 0) {
            $end++
        }
        return [System.Text.Encoding]::ASCII.GetString($bytes, $Offset, $end - $Offset)
    }

    $expOff = Convert-RvaToOffset $exportDirRva
    $numFuncs = [BitConverter]::ToUInt32($bytes, $expOff + 20)
    $numNames = [BitConverter]::ToUInt32($bytes, $expOff + 24)
    $addrFuncsRva = [BitConverter]::ToUInt32($bytes, $expOff + 28)
    $addrNamesRva = [BitConverter]::ToUInt32($bytes, $expOff + 32)
    $addrOrdsRva  = [BitConverter]::ToUInt32($bytes, $expOff + 36)

    $addrFuncsOff = Convert-RvaToOffset $addrFuncsRva
    $addrNamesOff = Convert-RvaToOffset $addrNamesRva
    $addrOrdsOff  = Convert-RvaToOffset $addrOrdsRva

    $exports = @{}
    for ($i = 0; $i -lt $numNames; $i++) {
        $nameRva = [BitConverter]::ToUInt32($bytes, $addrNamesOff + ($i * 4))
        $nameStr = Read-AsciiZ (Convert-RvaToOffset $nameRva)
        $ordIdx  = [BitConverter]::ToUInt16($bytes, $addrOrdsOff + ($i * 2))
        if ($ordIdx -ge $numFuncs) {
            throw "Ordinal index $ordIdx out of bounds ($numFuncs) for $nameStr"
        }
        $funcRva = [BitConverter]::ToUInt32($bytes, $addrFuncsOff + ($ordIdx * 4))
        $isForwarder = ($funcRva -ge $exportDirRva) -and ($funcRva -lt ($exportDirRva + $exportDirSize))
        $forwarderTarget = $null
        if ($isForwarder) {
            $forwarderTarget = Read-AsciiZ (Convert-RvaToOffset $funcRva)
        }
        $exports[$nameStr] = [PSCustomObject]@{
            Name            = $nameStr
            Rva             = ("0x{0:X8}" -f $funcRva)
            ExportDirBounds = ("0x{0:X8}..0x{1:X8}" -f $exportDirRva, ($exportDirRva + $exportDirSize))
            IsForwarder     = $isForwarder
            ForwarderTarget = $forwarderTarget
        }
    }
    return $exports
}

$expectedSymbols = @(
    '?defaultMouseDelay@QTest@@YAHXZ',
    '?qWait@QTest@@YAXH@Z',
    '?qtestMouseButtons@QTestPrivate@@3V?$QFlags@W4MouseButton@Qt@@@@A',
    '?lastMouseTimestamp@QTest@@3HA'
)

$peExports = Get-PeExports -PePath $builtDll
Write-Output ("Inspecting PE Export Directory of {0} ({1} named exports):" -f $builtDll, $peExports.Count)
foreach ($sym in $expectedSymbols) {
    if (-not $peExports.ContainsKey($sym)) {
        throw "Missing required export in built Qt6Test.dll: $sym"
    }
    $entry = $peExports[$sym]
    $expectedTarget = "Qt6Test_orig.$sym"
    Write-Output ("  {0} -> RVA={1} Bounds={2} IsForwarder={3} Target='{4}'" -f $entry.Name, $entry.Rva, $entry.ExportDirBounds, $entry.IsForwarder, $entry.ForwarderTarget)
    if (-not $entry.IsForwarder) {
        throw "Export '$sym' is NOT a genuine PE export forwarder (RVA $($entry.Rva) outside $($entry.ExportDirBounds)); DATA exports will break with code thunks!"
    }
    if ($entry.ForwarderTarget -cne $expectedTarget) {
        throw "Export '$sym' forwarder mismatch: expected '$expectedTarget', got '$($entry.ForwarderTarget)'"
    }
}

$origBackup = Join-Path $appDir "Qt6Test_orig.dll"
$targetDll  = Join-Path $appDir "Qt6Test.dll"
if (-not (Test-Path $origBackup)) {
    $origInfo = Get-Item $targetDll
    if ($origInfo.Length -lt 200000) {
        throw "Refusing to back up suspiciously small Qt6Test.dll ($($origInfo.Length) bytes) as Qt6Test_orig.dll"
    }
    Copy-Item $targetDll $origBackup
}

Copy-Item $builtDll $targetDll -Force

# Run unit test for iat_patch_module
$zigExe = Join-Path $repoRoot "l10n\.toolchain\zig\zig.exe"
$buildDir = Join-Path $repoRoot "l10n\build"
$env:ZIG_GLOBAL_CACHE_DIR = Join-Path $buildDir ".zig-cache-global"
$env:ZIG_LOCAL_CACHE_DIR  = Join-Path $buildDir ".zig-cache-local"
$iatTestExe = Join-Path $buildDir "test_iat_hook.exe"
& $zigExe cc -target x86_64-windows-gnu -O2 -Wall -Wextra -Werror `
    (Join-Path $repoRoot "l10n\tests\test_iat_hook.c") `
    (Join-Path $repoRoot "l10n\src\iat_hook.c") `
    -o $iatTestExe
if ($LASTEXITCODE -ne 0) { throw "test_iat_hook compilation failed: $LASTEXITCODE" }
& $iatTestExe
if ($LASTEXITCODE -ne 0) { throw "test_iat_hook failed: $LASTEXITCODE" }

# Note: Compositor.exe is a WINDOWS_GUI subsystem binary; Start-Process -Wait -PassThru ensures synchronous wait and genuine Win32 ExitCode capture
$pNotes = Start-Process -FilePath "$appDir\Compositor.exe" -ArgumentList @("--check-release-notes") -WorkingDirectory $appDir -Wait -PassThru -NoNewWindow
if ($pNotes.ExitCode -ne 0) { throw "check-release-notes failed: $($pNotes.ExitCode)" }

$pHealth = Start-Process -FilePath "$appDir\Compositor.exe" -ArgumentList @("--update-health-check") -WorkingDirectory $appDir -Wait -PassThru -NoNewWindow
if ($pHealth.ExitCode -ne 0) { throw "update-health-check failed: $($pHealth.ExitCode)" }

Write-Output "PASS: Proxy forwarding and health checks succeeded"
