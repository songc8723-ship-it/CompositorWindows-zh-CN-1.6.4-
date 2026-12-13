$ErrorActionPreference = 'Stop'

function U([string]$Escaped) {
    return [regex]::Unescape($Escaped)
}

$repoRoot  = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$l10nDir   = Join-Path $repoRoot 'l10n'
$appDir    = Join-Path $repoRoot 'CompositorWindows-1.6.4\CompositorWindows'
$buildPs1  = Join-Path $l10nDir 'build.ps1'
$deployPs1 = Join-Path $l10nDir 'deploy.ps1'
$uninstSrc = Join-Path $l10nDir 'assets\uninstall_zh_CN.bat'
$compExe   = Join-Path $appDir 'Compositor.exe'

# Ensure real Windows desktop rendering so grabbed screenshots capture genuine UI
Remove-Item Env:QT_QPA_PLATFORM -ErrorAction SilentlyContinue

function Assert-ValidPng {
    param([Parameter(Mandatory = $true)][string]$Path)
    if (-not (Test-Path -LiteralPath $Path)) {
        throw "FAIL: Expected PNG screenshot missing: $Path"
    }
    $bytes = [System.IO.File]::ReadAllBytes($Path)
    if ($bytes.Length -lt 1024) {
        throw "FAIL: PNG screenshot suspiciously small ($($bytes.Length) bytes): $Path"
    }
    $pngSig = @(0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A)
    for ($i = 0; $i -lt 8; $i++) {
        if ($bytes[$i] -ne $pngSig[$i]) {
            throw "FAIL: Invalid PNG header in $Path"
        }
    }
}

function Assert-Eq {
    param(
        [AllowNull()][string]$Actual,
        [AllowNull()][string]$Expected,
        [Parameter(Mandatory = $true)][string]$Label
    )
    if ($Actual -cne $Expected) {
        throw "FAIL ($Label): expected '$Expected', got '$Actual'"
    }
}

function Invoke-Compositor {
    param(
        [Parameter(Mandatory = $true)][string[]]$Arguments,
        [int]$TimeoutMs = 45000
    )
    $proc = Start-Process -FilePath $compExe -ArgumentList $Arguments -WorkingDirectory $appDir -PassThru
    if (-not $proc.WaitForExit($TimeoutMs)) {
        try { $proc.Kill() } catch {}
        throw "FAIL: Compositor.exe timed out after ${TimeoutMs}ms with args: $($Arguments -join ' ')"
    }
    $proc.WaitForExit()
    return $proc.ExitCode
}

function Get-UiTestMilestones {
    param([Parameter(Mandatory = $true)][string]$Dir)
    $finalJson = Join-Path $Dir 'native-ui.json'
    if (Test-Path -LiteralPath $finalJson) {
        $doc = ([System.IO.File]::ReadAllText($finalJson, [System.Text.Encoding]::UTF8)) | ConvertFrom-Json
        return @($doc.checks)
    }
    $progJson = Join-Path $Dir 'native-ui-progress.json'
    if (Test-Path -LiteralPath $progJson) {
        $doc = ([System.IO.File]::ReadAllText($progJson, [System.Text.Encoding]::UTF8)) | ConvertFrom-Json
        return @($doc.completed_checks)
    }
    return @()
}

# 1. Verify uninstall_zh_CN.bat absent-backup branch cleans both local & %APPDATA% settings without false "Restored" message
$tempBatDir = Join-Path $l10nDir 'build\temp_uninst_check'
$tempFakeAppData = Join-Path $tempBatDir 'fake_appdata'
$tempFakeFallbackDir = Join-Path $tempFakeAppData 'Compositor Windows'
if (Test-Path -LiteralPath $tempBatDir) {
    Remove-Item -LiteralPath $tempBatDir -Recurse -Force
}
New-Item -ItemType Directory -Path $tempBatDir, $tempFakeFallbackDir -Force | Out-Null
Copy-Item -LiteralPath $uninstSrc -Destination (Join-Path $tempBatDir 'uninstall_zh_CN.bat') -Force
[System.IO.File]::WriteAllText((Join-Path $tempBatDir 'zh_CN.settings.json'), '{"mode":"zh_only"}')
[System.IO.File]::WriteAllText((Join-Path $tempFakeFallbackDir 'zh_CN.settings.json'), '{"mode":"en_only"}')
$savedAppData = $env:APPDATA
try {
    $env:APPDATA = $tempFakeAppData
    $noOrigOut = (& cmd.exe /c (Join-Path $tempBatDir 'uninstall_zh_CN.bat') 2>&1) -join "`n"
    if ($LASTEXITCODE -ne 0) {
        throw "FAIL: uninstall_zh_CN.bat exited non-zero when Qt6Test_orig.dll absent ($LASTEXITCODE)"
    }
} finally {
    $env:APPDATA = $savedAppData
}
if ($noOrigOut -notmatch 'Qt6Test_orig\.dll not found' -or $noOrigOut -match 'Restored stock English') {
    throw "FAIL: uninstall_zh_CN.bat printed misleading message when Qt6Test_orig.dll absent: $noOrigOut"
}
if (Test-Path -LiteralPath (Join-Path $tempBatDir 'zh_CN.settings.json')) {
    throw "FAIL: uninstall_zh_CN.bat did not clean up local zh_CN.settings.json when Qt6Test_orig.dll absent"
}
if (Test-Path -LiteralPath (Join-Path $tempFakeFallbackDir 'zh_CN.settings.json')) {
    throw "FAIL: uninstall_zh_CN.bat did not clean up %APPDATA%\Compositor Windows\zh_CN.settings.json when Qt6Test_orig.dll absent"
}
Remove-Item -LiteralPath $tempBatDir -Recurse -Force

# 2. Build and deploy
& powershell -ExecutionPolicy Bypass -File $buildPs1
if ($LASTEXITCODE -ne 0) {
    throw "FAIL: build.ps1 failed with exit code $LASTEXITCODE"
}

if (-not (Test-Path -LiteralPath $deployPs1)) {
    throw "FAIL: deploy.ps1 not found at $deployPs1"
}
if (-not (Test-Path -LiteralPath $uninstSrc)) {
    throw "FAIL: uninstall_zh_CN.bat not found at $uninstSrc"
}

& powershell -ExecutionPolicy Bypass -File $deployPs1
if ($LASTEXITCODE -ne 0) {
    throw "FAIL: deploy.ps1 failed with exit code $LASTEXITCODE"
}

foreach ($requiredFile in @('Qt6Test.dll', 'Qt6Test_orig.dll', 'zh_CN.json', 'uninstall_zh_CN.bat')) {
    $full = Join-Path $appDir $requiredFile
    if (-not (Test-Path -LiteralPath $full)) {
        throw "FAIL: Deployed file missing in app directory: $full"
    }
}

$evidenceRoot    = Join-Path $l10nDir 'build\evidence'
$mainEvidDir     = Join-Path $evidenceRoot 'main'
$zhStartEvidDir  = Join-Path $evidenceRoot 'startup_zh'
$enStartEvidDir  = Join-Path $evidenceRoot 'startup_en'
$fbSaveEvidDir   = Join-Path $evidenceRoot 'fallback_save'
$fbLoadEvidDir   = Join-Path $evidenceRoot 'fallback_load'
$stockPanelsDir  = Join-Path $evidenceRoot 'stock_panels'
$panelsEvidDir   = Join-Path $evidenceRoot 'panels'
$fallbackDir     = Join-Path $evidenceRoot 'fallback'

if (Test-Path -LiteralPath $evidenceRoot) {
    Remove-Item -LiteralPath $evidenceRoot -Recurse -Force
}
New-Item -ItemType Directory -Path $mainEvidDir, $zhStartEvidDir, $enStartEvidDir, $fbSaveEvidDir, $fbLoadEvidDir, $stockPanelsDir, $panelsEvidDir, $fallbackDir -Force | Out-Null

$settingsPath         = Join-Path $appDir 'zh_CN.settings.json'
$fallbackSettingsDir  = Join-Path $env:APPDATA 'Compositor Windows'
$fallbackSettingsPath = Join-Path $fallbackSettingsDir 'zh_CN.settings.json'
$fallbackDirExisted   = Test-Path -LiteralPath $fallbackSettingsDir
$utf8NoBom            = New-Object System.Text.UTF8Encoding($false)

try {
    # 3. Default bilingual startup + live 3-mode verification + compact tooltip probes + menu screenshots
    Remove-Item -LiteralPath $settingsPath -Force -Recurse -ErrorAction SilentlyContinue
    Remove-Item -LiteralPath $fallbackSettingsPath -Force -ErrorAction SilentlyContinue
    Remove-Item Env:COMP_L10N_TEST_PERSIST_MODE -ErrorAction SilentlyContinue

    Write-Output "Running live UI evidence capture (--feasibility --l10n-evidence $mainEvidDir) ..."
    $exitMain = Invoke-Compositor -Arguments @('--feasibility', '--l10n-evidence', $mainEvidDir) -TimeoutMs 30000
    if ($exitMain -ne 0) {
        throw "FAIL: Compositor.exe --feasibility --l10n-evidence exited with code $exitMain"
    }

    $statusPath = Join-Path $mainEvidDir 'l10n-status.json'
    if (-not (Test-Path -LiteralPath $statusPath)) {
        throw "FAIL: l10n-status.json was not written at $statusPath"
    }
    $status = ([System.IO.File]::ReadAllText($statusPath, [System.Text.Encoding]::UTF8)) | ConvertFrom-Json
    Write-Output ("Status trace: dict_loaded={0}, initial_mode={1}, lang_menu={2}, layer_actions={3}, help_actions={4}, translated_count={5}" -f `
        $status.dict_loaded, $status.initial_mode, $status.language_menu_injected, $status.layer_menu_action_count, $status.help_menu_action_count, $status.translated_count)

    if (-not $status.dict_loaded) { throw "FAIL: dict_loaded is false" }
    if ($status.initial_mode -cne 'bilingual') { throw "FAIL: expected initial_mode 'bilingual', got '$($status.initial_mode)'" }
    if (-not $status.language_menu_injected) { throw "FAIL: language_menu_injected is false" }
    if ([int]$status.layer_menu_action_count -lt 10) { throw "FAIL: expected Layer menu action count >= 10, got $($status.layer_menu_action_count)" }
    if ([int]$status.help_menu_action_count -lt 6) { throw "FAIL: expected Help menu action count >= 6, got $($status.help_menu_action_count)" }
    if ([int]$status.translated_count -le 50) { throw "FAIL: expected translated_count > 50, got $($status.translated_count)" }
    if (-not $status.bilingual_ok -or -not $status.zh_only_ok -or -not $status.en_only_ok) {
        throw "FAIL: 3-mode verification flags incomplete in l10n-status.json"
    }

    # Verify compact tooltips ("中文 — English" in bilingual, cleared/restored in zh_only & en_only) and nested submenu full style
    Assert-Eq -Actual $status.flip_h_tip_bilingual      -Expected (U '\u6C34\u5E73\u7FFB\u8F6C \u2014 Flip H')      -Label 'Flip H bilingual compact tooltip'
    Assert-Eq -Actual $status.flip_h_tip_zh_only        -Expected (U '\u6C34\u5E73\u7FFB\u8F6C')                    -Label 'Flip H zh_only auto tooltip'
    Assert-Eq -Actual $status.flip_h_tip_en_only        -Expected 'Flip H'                                          -Label 'Flip H en_only stock tooltip'
    Assert-Eq -Actual $status.auto_select_tip_bilingual -Expected (U '\u81EA\u52A8\u9009\u62E9 \u2014 Auto Select') -Label 'Auto Select bilingual compact tooltip'
    Assert-Eq -Actual $status.auto_select_tip_zh_only   -Expected ''                                                -Label 'Auto Select zh_only cleared tooltip'
    Assert-Eq -Actual $status.auto_select_tip_en_only   -Expected ''                                                -Label 'Auto Select en_only cleared tooltip'
    Assert-Eq -Actual $status.sampling_tip_bilingual    -Expected (U '\u91C7\u6837 \u2014 Sampling')                -Label 'Sampling label bilingual compact tooltip'
    Assert-Eq -Actual $status.sampling_tip_zh_only      -Expected ''                                                -Label 'Sampling label zh_only cleared tooltip'
    Assert-Eq -Actual $status.sampling_tip_en_only      -Expected ''                                                -Label 'Sampling label en_only cleared tooltip'
    Assert-Eq -Actual $status.mask_submenu_bilingual    -Expected (U '\u8499\u7248 (Mask)')                         -Label 'Nested Mask submenu full bilingual title'
    Assert-Eq -Actual $status.snap_text_bilingual       -Expected (U '\u5438\u9644')                                -Label 'Snap checkbox distinct Chinese label'

    # Verify "Black & White" and "Undo Black & White" action tooltips across bilingual -> zh_only -> en_only (after >= 2 scan passes + recycled pointer reset)
    Assert-Eq -Actual $status.bw_tip_bilingual          -Expected (U '\u9ED1\u767D (Black & White)')                -Label 'Black & White bilingual auto tooltip after >=2 scan passes'
    Assert-Eq -Actual $status.bw_tip_zh_only            -Expected (U '\u9ED1\u767D')                                -Label 'Black & White zh_only auto tooltip'
    Assert-Eq -Actual $status.bw_tip_en_only            -Expected 'Black & White'                                   -Label 'Black & White en_only stock tooltip'
    Assert-Eq -Actual $status.undo_bw_tip_bilingual     -Expected (U '\u8FD8\u539F \u9ED1\u767D (Undo Black & White)') -Label 'Undo Black & White bilingual auto tooltip'
    Assert-Eq -Actual $status.undo_bw_tip_zh_only       -Expected (U '\u8FD8\u539F \u9ED1\u767D')                   -Label 'Undo Black & White zh_only auto tooltip'
    Assert-Eq -Actual $status.undo_bw_tip_en_only       -Expected 'Undo Black  White'                               -Label 'Undo Black & White en_only stock single-& tooltip'

    # Verify QPainter::drawText Command Palette compact labels + "✓ " prefix + centered empty-state full bilingual header
    Assert-Eq -Actual $status.cmd_new_layer_bilingual   -Expected (U '\u65B0\u5EFA\u56FE\u5C42')                    -Label 'Command Palette row label compact Chinese (no menu overlap)'
    Assert-Eq -Actual $status.cmd_checked_grid_bilingual -Expected (U '\u2713 \u50CF\u7D20\u7F51\u683C')            -Label 'Command Palette checked prefix + compact Chinese'
    Assert-Eq -Actual $status.empty_header_bilingual    -Expected (U '\u5C1A\u65E0\u56FE\u5C42 (No layers yet)')    -Label 'EmptyState centered header full bilingual'

    Write-Output ("Verified compact tooltips & submenus: FlipH='{0}', AutoSelect='{1}', Sampling='{2}', BW='{3}'->'{4}'->'{5}', CmdGrid='{6}'" -f `
        $status.flip_h_tip_bilingual, $status.auto_select_tip_bilingual, $status.sampling_tip_bilingual, `
        $status.bw_tip_bilingual, $status.bw_tip_zh_only, $status.bw_tip_en_only, $status.cmd_checked_grid_bilingual)

    $mainShots = @(
        'main-bilingual.png',
        'main-zh_only.png',
        'main-en_only.png',
        'menu-layer-bilingual.png',
        'menu-filters-bilingual.png',
        'menu-help-language.png',
        'command-palette-bilingual.png',
        'command-palette-checked-bilingual.png'
    )
    foreach ($shot in $mainShots) {
        Assert-ValidPng -Path (Join-Path $mainEvidDir $shot)
    }

    $hashBi = (Get-FileHash -LiteralPath (Join-Path $mainEvidDir 'main-bilingual.png') -Algorithm SHA256).Hash
    $hashZh = (Get-FileHash -LiteralPath (Join-Path $mainEvidDir 'main-zh_only.png')   -Algorithm SHA256).Hash
    $hashEn = (Get-FileHash -LiteralPath (Join-Path $mainEvidDir 'main-en_only.png')   -Algorithm SHA256).Hash
    if ($hashBi -eq $hashEn -or $hashZh -eq $hashEn) {
        throw "FAIL: Localized MainWindow screenshots match English screenshot byte-for-byte (UI did not visually change!)"
    }

    # 4. Settings persistence check (zh_only and en_only startup)
    [System.IO.File]::WriteAllText($settingsPath, '{"mode":"zh_only"}', $utf8NoBom)
    $exitZh = Invoke-Compositor -Arguments @('--feasibility', '--l10n-evidence', $zhStartEvidDir) -TimeoutMs 30000
    if ($exitZh -ne 0) { throw "FAIL: zh_only startup run exited with $exitZh" }
    $statusZh = ([System.IO.File]::ReadAllText((Join-Path $zhStartEvidDir 'l10n-status.json'), [System.Text.Encoding]::UTF8)) | ConvertFrom-Json
    if ($statusZh.initial_mode -cne 'zh_only') {
        throw "FAIL: expected persisted initial_mode 'zh_only', got '$($statusZh.initial_mode)'"
    }

    [System.IO.File]::WriteAllText($settingsPath, '{"mode":"en_only"}', $utf8NoBom)
    $exitEn = Invoke-Compositor -Arguments @('--feasibility', '--l10n-evidence', $enStartEvidDir) -TimeoutMs 30000
    if ($exitEn -ne 0) { throw "FAIL: en_only startup run exited with $exitEn" }
    $statusEn = ([System.IO.File]::ReadAllText((Join-Path $enStartEvidDir 'l10n-status.json'), [System.Text.Encoding]::UTF8)) | ConvertFrom-Json
    if ($statusEn.initial_mode -cne 'en_only') {
        throw "FAIL: expected persisted initial_mode 'en_only', got '$($statusEn.initial_mode)'"
    }

    # 4b. Verify %APPDATA%\Compositor Windows\zh_CN.settings.json save & load fallback (Spec §5.3)
    Remove-Item -LiteralPath $settingsPath -Force -ErrorAction SilentlyContinue
    Remove-Item -LiteralPath $fallbackSettingsPath -Force -ErrorAction SilentlyContinue
    # Place a temporary directory at <exeDir>\zh_CN.settings.json so CreateFileW fails with ERROR_ACCESS_DENIED
    New-Item -ItemType Directory -Path $settingsPath -Force | Out-Null
    try {
        $env:COMP_L10N_TEST_PERSIST_MODE = 'zh_only'
        $exitFbSave = Invoke-Compositor -Arguments @('--feasibility', '--l10n-evidence', $fbSaveEvidDir) -TimeoutMs 30000
        if ($exitFbSave -ne 0) {
            throw "FAIL: %APPDATA% fallback save run exited with $exitFbSave"
        }
    } finally {
        Remove-Item Env:COMP_L10N_TEST_PERSIST_MODE -ErrorAction SilentlyContinue
        Remove-Item -LiteralPath $settingsPath -Recurse -Force -ErrorAction SilentlyContinue
    }
    if (-not (Test-Path -LiteralPath $fallbackSettingsPath)) {
        throw "FAIL: save_persisted_mode did not fall back to $fallbackSettingsPath when <exeDir> settings write failed"
    }
    $fbSavedJson = [System.IO.File]::ReadAllText($fallbackSettingsPath, [System.Text.Encoding]::UTF8)
    if ($fbSavedJson -notmatch '"zh_only"') {
        throw "FAIL: %APPDATA% fallback settings did not contain zh_only: $fbSavedJson"
    }
    $exitFbLoad = Invoke-Compositor -Arguments @('--feasibility', '--l10n-evidence', $fbLoadEvidDir) -TimeoutMs 30000
    if ($exitFbLoad -ne 0) {
        throw "FAIL: %APPDATA% fallback load run exited with $exitFbLoad"
    }
    $statusFbLoad = ([System.IO.File]::ReadAllText((Join-Path $fbLoadEvidDir 'l10n-status.json'), [System.Text.Encoding]::UTF8)) | ConvertFrom-Json
    if ($statusFbLoad.initial_mode -cne 'zh_only') {
        throw "FAIL: load_persisted_mode did not load 'zh_only' from %APPDATA% fallback, got '$($statusFbLoad.initial_mode)'"
    }
    Write-Output "Verified %APPDATA%\Compositor Windows\zh_CN.settings.json save & load fallback!"

    # Restore local settings file as well so step 5 verifies uninstall_zh_CN.bat cleans BOTH locations
    [System.IO.File]::WriteAllText($settingsPath, '{"mode":"en_only"}', $utf8NoBom)

    # 5. Verify uninstall_zh_CN.bat restores stock Qt6Test_orig.dll and cleans BOTH settings locations
    Write-Output "Exercising uninstall_zh_CN.bat and capturing stock --ui-test baseline ..."
    $uninstOut = (& cmd.exe /c (Join-Path $appDir 'uninstall_zh_CN.bat') 2>&1) -join "`n"
    if ($LASTEXITCODE -ne 0) {
        throw "FAIL: uninstall_zh_CN.bat failed with exit code $LASTEXITCODE"
    }
    if ($uninstOut -notmatch 'Restored stock English Qt6Test\.dll successfully') {
        throw "FAIL: uninstall_zh_CN.bat missing restoration confirmation: $uninstOut"
    }
    if (Test-Path -LiteralPath $settingsPath) {
        throw "FAIL: uninstall_zh_CN.bat did not remove local zh_CN.settings.json"
    }
    if (Test-Path -LiteralPath $fallbackSettingsPath) {
        throw "FAIL: uninstall_zh_CN.bat did not remove %APPDATA%\Compositor Windows\zh_CN.settings.json"
    }
    $hashRestored = (Get-FileHash -LiteralPath (Join-Path $appDir 'Qt6Test.dll')      -Algorithm SHA256).Hash
    $hashOrig     = (Get-FileHash -LiteralPath (Join-Path $appDir 'Qt6Test_orig.dll') -Algorithm SHA256).Hash
    if ($hashRestored -ne $hashOrig) {
        throw "FAIL: uninstall_zh_CN.bat did not restore byte-identical stock Qt6Test_orig.dll"
    }

    $exitStockUi = Invoke-Compositor -Arguments @('--ui-test', '--evidence', $stockPanelsDir) -TimeoutMs 60000
    $stockChecks = Get-UiTestMilestones -Dir $stockPanelsDir
    $stockFailPath = Join-Path $stockPanelsDir 'failure.txt'
    $stockFailReason = if (Test-Path -LiteralPath $stockFailPath) {
        ([System.IO.File]::ReadAllText($stockFailPath, [System.Text.Encoding]::UTF8)).Trim()
    } else {
        "none"
    }
    Write-Output ("Stock --ui-test baseline: exit={0}, milestones={1}, failure='{2}'" -f $exitStockUi, $stockChecks.Count, $stockFailReason)

    # 6. Re-deploy plugin and run localized --ui-test in bilingual mode, asserting parity with stock baseline
    & powershell -ExecutionPolicy Bypass -File $deployPs1
    if ($LASTEXITCODE -ne 0) {
        throw "FAIL: deploy.ps1 re-deploy failed ($LASTEXITCODE)"
    }
    Remove-Item -LiteralPath $settingsPath -Force -ErrorAction SilentlyContinue

    Write-Output "Running localized native dialog & UI exercise (--ui-test --evidence $panelsEvidDir) ..."
    $exitUiTest = Invoke-Compositor -Arguments @('--ui-test', '--evidence', $panelsEvidDir) -TimeoutMs 60000
    $locChecks = Get-UiTestMilestones -Dir $panelsEvidDir

    $expectedPanels = @(
        'panel-Exposure.png',
        'panel-Hue-Saturation.png',
        'panel-Levels.png',
        'panel-Curves.png',
        'panel-Gradient Map.png',
        'panel-Grain.png',
        'panel-Palette.png'
    )
    foreach ($panelShot in $expectedPanels) {
        Assert-ValidPng -Path (Join-Path $panelsEvidDir $panelShot)
    }

    $requiredUiChecks = @(
        'Exposure dialog Apply / undo',
        'six adjustment dialogs Cancel preserve document',
        'floating palette original-composite sampling / Cancel / Apply'
    )
    foreach ($reqCheck in $requiredUiChecks) {
        if ($locChecks -notcontains $reqCheck) {
            throw "FAIL: localized --ui-test did not complete '$reqCheck' (completed: $($locChecks.Count))"
        }
    }

    $failureTxtPath = Join-Path $panelsEvidDir 'failure.txt'
    if ($exitStockUi -eq 0 -and ($exitUiTest -ne 0 -or (Test-Path -LiteralPath $failureTxtPath))) {
        $failReason = if (Test-Path -LiteralPath $failureTxtPath) {
            ([System.IO.File]::ReadAllText($failureTxtPath, [System.Text.Encoding]::UTF8)).Trim()
        } else {
            "ExitCode=$exitUiTest without failure.txt"
        }
        throw "FAIL: stock --ui-test exited 0, but localized --ui-test failed (exit=$exitUiTest, failure='$failReason')"
    }
    if ($exitUiTest -ne 0 -or (Test-Path -LiteralPath $failureTxtPath)) {
        $failReason = if (Test-Path -LiteralPath $failureTxtPath) {
            ([System.IO.File]::ReadAllText($failureTxtPath, [System.Text.Encoding]::UTF8)).Trim()
        } else {
            "ExitCode=$exitUiTest without failure.txt"
        }
        if ($failReason -notmatch 'Large blank canvas|Native Clone undo retained exterior preview pixels|GPU background pixels differ|Monitor profile changed|Device recreation failed|GPU capture failed') {
            throw "FAIL: localized --ui-test hit unexpected error: $failReason"
        }
        # Allow +/- 1 milestone variance between the two upstream GPU race sites (line 98 vs line 129, checks 13-14)
        if (($locChecks.Count + 1) -lt $stockChecks.Count) {
            throw "FAIL: localized --ui-test completed fewer milestones ($($locChecks.Count)) than stock baseline ($($stockChecks.Count)): $failReason"
        }
        Write-Output ("Localized --ui-test parity verified: exit={0}, milestones={1} (stock exit={2}, milestones={3}), all 7 localized panel-*.png verified (upstream GPU check: {4})" -f `
            $exitUiTest, $locChecks.Count, $exitStockUi, $stockChecks.Count, $failReason)
    } else {
        Write-Output ("Localized --ui-test completed with exit=0, milestones={0}, zero failure.txt!" -f $locChecks.Count)
    }

    # 7. Graceful malformed JSON fallback check (stock English safety)
    $deployedJson = Join-Path $appDir 'zh_CN.json'
    [System.IO.File]::WriteAllText($deployedJson, '{ malformed json', $utf8NoBom)
    $exitFallback = Invoke-Compositor -Arguments @('--feasibility', '--l10n-evidence', $fallbackDir) -TimeoutMs 30000
    if ($exitFallback -ne 0) {
        throw "FAIL: Malformed zh_CN.json caused non-zero exit ($exitFallback) instead of graceful English fallback"
    }
    $statusFb = ([System.IO.File]::ReadAllText((Join-Path $fallbackDir 'l10n-status.json'), [System.Text.Encoding]::UTF8)) | ConvertFrom-Json
    if ($statusFb.dict_loaded -or [int]$statusFb.translated_count -ne 0) {
        throw "FAIL: Expected dict_loaded=false and translated_count=0 on malformed JSON, got dict_loaded=$($statusFb.dict_loaded) translated_count=$($statusFb.translated_count)"
    }
} finally {
    # Always leave app directory and %APPDATA% cleanly deployed in default bilingual mode
    Remove-Item Env:COMP_L10N_TEST_PERSIST_MODE -ErrorAction SilentlyContinue
    if (Test-Path -LiteralPath $deployPs1) {
        & powershell -ExecutionPolicy Bypass -File $deployPs1 | Out-Null
    }
    Remove-Item -LiteralPath $settingsPath -Recurse -Force -ErrorAction SilentlyContinue
    Remove-Item -LiteralPath $fallbackSettingsPath -Force -ErrorAction SilentlyContinue
    if (-not $fallbackDirExisted -and (Test-Path -LiteralPath $fallbackSettingsDir)) {
        $remaining = @(Get-ChildItem -LiteralPath $fallbackSettingsDir -Force -ErrorAction SilentlyContinue)
        if ($remaining.Count -eq 0) {
            Remove-Item -LiteralPath $fallbackSettingsDir -Force -ErrorAction SilentlyContinue
        }
    }
}

Write-Output "PASS: Live Qt6 UI localization, compact tooltips, 3-mode switching, stock baseline parity, and graceful fallback verified!"
