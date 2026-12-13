$ErrorActionPreference = 'Stop'

Add-Type -AssemblyName System.IO.Compression.FileSystem

$repoRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$zipPath  = Join-Path $repoRoot 'CompositorWindows-1.6.4\CompositorWindows\sources\CompositorWindows-source.zip'
$buildDir = Join-Path $repoRoot 'l10n\build'
$outJson  = Join-Path $buildDir 'extracted_ui_strings.json'

if (-not (Test-Path -LiteralPath $zipPath)) {
    throw "Source archive not found at $zipPath"
}
if (-not (Test-Path -LiteralPath $buildDir)) {
    New-Item -ItemType Directory -Path $buildDir -Force | Out-Null
}

function ConvertFrom-CppStringLiteral([string]$RawToken) {
    $s = $RawToken
    if ($s.StartsWith('u8"')) { $s = $s.Substring(2) }
    elseif ($s.StartsWith('L"')) { $s = $s.Substring(1) }
    elseif ($s.StartsWith('u"')) { $s = $s.Substring(1) }
    if ($s.Length -lt 2 -or -not $s.StartsWith('"') -or -not $s.EndsWith('"')) {
        return $null
    }
    $body = $s.Substring(1, $s.Length - 2)
    $sb = New-Object System.Text.StringBuilder
    $i = 0
    while ($i -lt $body.Length) {
        $ch = $body[$i]
        if ($ch -ne '\') {
            [void]$sb.Append($ch)
            $i++
            continue
        }
        if ($i + 1 -ge $body.Length) { break }
        $esc = $body[$i + 1]
        $i += 2
        switch -Exact ($esc) {
            '"'  { [void]$sb.Append('"') }
            '\'  { [void]$sb.Append('\') }
            '/'  { [void]$sb.Append('/') }
            'n'  { [void]$sb.Append("`n") }
            'r'  { [void]$sb.Append("`r") }
            't'  { [void]$sb.Append("`t") }
            '0'  { [void]$sb.Append([char]0) }
            'u'  {
                if ($i + 4 -le $body.Length) {
                    $hex = $body.Substring($i, 4)
                    [void]$sb.Append([char][Convert]::ToInt32($hex, 16))
                    $i += 4
                }
            }
            'x'  {
                # Consume 2 hex digits (potentially multi-byte UTF-8 sequence)
                $bytes = New-Object System.Collections.Generic.List[byte]
                if ($i + 2 -le $body.Length -and $body.Substring($i, 2) -match '^[0-9A-Fa-f]{2}$') {
                    $bytes.Add([Convert]::ToByte($body.Substring($i, 2), 16))
                    $i += 2
                    while ($i + 4 -le $body.Length -and $body.Substring($i, 2) -eq '\x' -and $body.Substring($i + 2, 2) -match '^[0-9A-Fa-f]{2}$') {
                        $bytes.Add([Convert]::ToByte($body.Substring($i + 2, 2), 16))
                        $i += 4
                    }
                    [void]$sb.Append([System.Text.Encoding]::UTF8.GetString($bytes.ToArray()))
                }
            }
            default { [void]$sb.Append($esc) }
        }
    }
    return $sb.ToString()
}

function Get-NormalizedBaseKey([string]$RawText) {
    if ([string]::IsNullOrEmpty($RawText)) { return '' }
    $tabIdx = $RawText.IndexOf("`t")
    $body = if ($tabIdx -ge 0) { $RawText.Substring(0, $tabIdx) } else { $RawText }
    $ellipsis = [regex]::Unescape('\u2026')
    if ($body.EndsWith($ellipsis)) {
        $body = $body.Substring(0, $body.Length - $ellipsis.Length)
    } elseif ($body.EndsWith('...')) {
        $body = $body.Substring(0, $body.Length - 3)
    } elseif ($body.EndsWith(': ')) {
        $body = $body.Substring(0, $body.Length - 2)
    } elseif ($body.EndsWith(':')) {
        $body = $body.Substring(0, $body.Length - 1)
    }
    $sb = New-Object System.Text.StringBuilder
    $k = 0
    while ($k -lt $body.Length) {
        if ($body[$k] -eq '&' -and ($k + 1) -lt $body.Length -and $body[$k + 1] -eq '&') {
            [void]$sb.Append('&')
            $k += 2
        } elseif ($body[$k] -eq '&' -and ($k + 1) -lt $body.Length -and $body[$k + 1] -match '[A-Za-z0-9]') {
            [void]$sb.Append($body[$k + 1])
            $k += 2
        } else {
            [void]$sb.Append($body[$k])
            $k++
        }
    }
    return $sb.ToString()
}

function Test-IsNonUiJunk([string]$Val) {
    if ([string]::IsNullOrWhiteSpace($Val)) { return $true }
    if ($Val.IndexOf([char]0) -ge 0) { return $true }
    $t = $Val.Trim()
    if ($t.Length -eq 0) { return $true }
    # Pure punctuation / unit / symbol / single lower-case char / numbers
    if ($t -match '^[0-9\.\-\+:\s/%°×·•—,\(\)\|<>#▲▼\+]+$') { return $true }
    if ($t -in @('px', 'in', 'cm', 'mm', 'ms', 'DPI', 'EV', 'K', 'Mb', 'Aa')) { return $true }
    # CSS / QSS stylesheets
    if ($t -match 'Q(Widget|ToolButton|PushButton|Label|Slider|ComboBox|LineEdit|Menu|TreeView|ListWidget|DockWidget|ScrollArea|TextEdit|TipLabel)\b' -or
        $t -match '(background|border-radius|font-family|font-size|min-height|padding-left|qlineargradient|qradialgradient)\s*:' -or
        $t -match '^stop:\s*0\b' -or $t -match '^#[0-9A-Fa-f]{6,8}\b') {
        return $true
    }
    # URLs, resource paths, file paths, extensions, MIME types, CLI flags, HTML tags
    if ($t -match '^(https?://|:/|\./|\.\.|/[A-Za-z]|\\\\|--[a-z])') { return $true }
    if ($t -match '^\.[a-z0-9]{2,5}$' -or $t -match '\.(onnx|hlsl|icm|icc|ttf|svg|json|txt|md|lib|dll|exe|swift)(:[0-9]+)?$') { return $true }
    if ($t -match '^(application|image|text)/[a-z0-9\-\+\.;="]+$') { return $true }
    if ($t -match '^<[a-z]+[\s>]') { return $true }
    # Dotted command IDs or slash settings keys
    if ($t -match '^[a-z_]+(\.[a-z0-9_%]+)+$') { return $true }
    if ($t -match '^[a-zA-Z]+/[a-zA-Z0-9_]+$') { return $true }
    # camelCase internal objectName / JSON property keys (starts lowercase, has uppercase, no spaces)
    if ($t -cmatch '^[a-z][a-z0-9]*[A-Z][A-Za-z0-9_%]*$') { return $true }
    # Keyboard shortcuts
    if ($t -match '^(Ctrl|Shift|Alt)\+[A-Za-z0-9\+\[\];,]+$' -or $t -match '^F[0-9]{1,2}$') { return $true }
    # Provenance notes in CommandRegistry
    if ($t -match '^Compositor/' -or $t -match '\(issue #[0-9]+\)$') { return $true }
    return $false
}

$records   = New-Object 'System.Collections.Generic.Dictionary[string,object]' ([System.StringComparer]::Ordinal)
$templates = New-Object 'System.Collections.Generic.Dictionary[string,object]' ([System.StringComparer]::Ordinal)

function Add-ExtractedString([string]$Text, [string]$Category, [string]$FileName, [string]$CallSite) {
    if ($null -eq $Text) { return }
    # Skip multi-line blocks or strings with trailing/leading glue fragments unless intentional
    $trimmed = $Text.Trim()
    if (Test-IsNonUiJunk $trimmed) { return }
    # Skip glue fragments that begin or end with space-padded connectors (" is assigned to ", " could not ", ": ", "Update ", " · ", ", ...", "@handle")
    if ($Text -match '^(\s+[a-z,\.;:\)\]]|,\s+|@[A-Za-z0-9_]+$)' -or $Text -match '\s+$' -or $Text -match '(\s+(and|to|in|of|from|by|for|before|is|are|was|has)|[–·]\s*)$') {
        if (-not $Text.EndsWith(':') -and -not $Text.EndsWith(( [regex]::Unescape('\u2026') )) -and -not $Text.EndsWith('...')) {
            return
        }
    }
    if ($Text.Contains("`n") -or $Text.Contains("`r")) {
        $targetTable = $templates
    } elseif ($Text -match '%[1-9s]') {
        $targetTable = $templates
    } else {
        $targetTable = $records
    }

    if (-not $targetTable.ContainsKey($Text)) {
        $targetTable[$Text] = [ordered]@{
            text          = $Text
            normalizedKey = (Get-NormalizedBaseKey $Text)
            categories    = (New-Object System.Collections.Generic.HashSet[string])
            files         = (New-Object System.Collections.Generic.HashSet[string])
            callSites     = (New-Object System.Collections.Generic.List[string])
        }
    }
    $rec = $targetTable[$Text]
    [void]$rec.categories.Add($Category)
    [void]$rec.files.Add($FileName)
    $siteDesc = "${FileName}:${CallSite}"
    if ($rec.callSites.Count -lt 6 -and -not $rec.callSites.Contains($siteDesc)) {
        $rec.callSites.Add($siteDesc)
    }
}

$zip = [System.IO.Compression.ZipFile]::OpenRead($zipPath)

$uiEntries = @($zip.Entries | Where-Object { $_.FullName -like 'src/ui/*' -and $_.Name -ne '' } | Sort-Object FullName)
$companionPaths = @(
    'src/imaging/SubjectDialog.cpp',
    'src/imaging/SubjectDialog.h',
    'src/core/Document.h',
    'src/effects/Adjustments.cpp',
    'src/filters/CameraRaw.h',
    'src/filters/CameraRaw.cpp',
    'src/editing/Shapes.cpp',
    'src/layers/LayerOperations.cpp'
)
$companionEntries = @($zip.Entries | Where-Object { $companionPaths -contains $_.FullName } | Sort-Object FullName)
$allScanEntries = $uiEntries + $companionEntries

$rxTokens = [regex]'(?s)//[^\r\n]*|/\*.*?\*/|R"([A-Za-z0-9_]*)\(.*?\)\1"|''(?:\\.|[^''\\])*''|((?:u8|L|u)?"(?:\\.|[^"\\])*")'
$rxStrArg = [regex]'(?:u8|L|u)?"(?:\\.|[^"\\])*"'

foreach ($entry in $allScanEntries) {
    $file = $entry.FullName
    # NativeChecks.cpp is the internal --ui-test diagnostic runner, not user-facing UI definitions
    if ($file -eq 'src/ui/NativeChecks.cpp') { continue }

    $sr = New-Object System.IO.StreamReader($entry.Open(), [System.Text.Encoding]::UTF8)
    $rawCode = $sr.ReadToEnd()
    $sr.Close()

    # Blank out comments and raw string stylesheets preserving character offsets
    $cleanChars = $rawCode.ToCharArray()
    foreach ($m in $rxTokens.Matches($rawCode)) {
        if (-not $m.Groups[2].Success -and -not $m.Value.StartsWith("'")) {
            for ($p = $m.Index; $p -lt ($m.Index + $m.Length); $p++) {
                if ($cleanChars[$p] -ne "`n" -and $cleanChars[$p] -ne "`r") {
                    $cleanChars[$p] = ' '
                }
            }
        }
    }
    $code = New-Object string(,$cleanChars)

    # 1. CommandRegistry add("id", "Section", "Title", "Shortcut", ...)
    if ($file -eq 'src/ui/CommandRegistry.cpp') {
        $rxCmd = [regex]'add\(\s*("(?:\\.|[^"\\])*")\s*,\s*("(?:\\.|[^"\\])*")\s*,\s*("(?:\\.|[^"\\])*")'
        foreach ($cm in $rxCmd.Matches($code)) {
            Add-ExtractedString (ConvertFrom-CppStringLiteral $cm.Groups[2].Value) 'menu' $file 'CommandRegistry::add[section]'
            Add-ExtractedString (ConvertFrom-CppStringLiteral $cm.Groups[3].Value) 'command' $file 'CommandRegistry::add[title]'
        }
    }

    # 2. Direct single-string UI calls: fn("Text" ...)
    $rxDirect1 = [regex]'\b(addMenu|addSection|addAction|setWindowTitle|setToolTip|setPlaceholderText|setLabelText|setInformativeText|setText|setStatus|setDetail|showResult|showFocusStackError|showMessage|addToolBar|QPushButton|QCheckBox|QLabel|QDockWidget|tr|makeOptionCheck|makeTitle|makeCaption|flag|toolButton|maskAction|edit|begin|SetTitle|SetOkButtonLabel|SetFileNameLabel)\s*\(\s*((?:u8|L|u)?"(?:\\.|[^"\\])*")'
    foreach ($dm in $rxDirect1.Matches($code)) {
        $fn = $dm.Groups[1].Value
        # Skip 5-arg icon addMenu("icon-symbol", "objName", ...) in LayerPanelAssembly.cpp
        if ($file -eq 'src/ui/LayerPanelAssembly.cpp' -and $fn -eq 'addMenu') { continue }
        $val = ConvertFrom-CppStringLiteral $dm.Groups[2].Value
        $cat = switch -Regex ($fn) {
            '^(addMenu|addSection)$' { 'menu'; break }
            '^(addAction|maskAction)$' { 'action'; break }
            '^(QPushButton|toolButton|SetOkButtonLabel)$' { 'button'; break }
            '^(QCheckBox|makeOptionCheck|flag)$' { 'checkbox'; break }
            '^(QLabel|makeTitle|makeCaption|setLabelText|SetFileNameLabel|setDetail)$' { 'label'; break }
            '^(setWindowTitle|SetTitle|addToolBar|QDockWidget)$' { 'window_title'; break }
            '^setToolTip$' { 'tooltip'; break }
            '^setPlaceholderText$' { 'placeholder'; break }
            '^(showMessage|showResult)$' { 'status_bar'; break }
            '^(edit|begin)$' { 'history_action'; break }
            default { 'widget_text' }
        }
        Add-ExtractedString $val $cat $file $fn
    }

    # Stack-allocated / member-initialized Qt widgets: QLabel foo("..."), QCheckBox a("..."), b("..."), QCheckBox preview_{"..."}
    $rxStackWidgets = [regex]'\b(QLabel|QCheckBox|QPushButton)\s+[A-Za-z_][A-Za-z0-9_]*\s*[\(\{]\s*("(?:\\.|[^"\\])*")'
    foreach ($swm in $rxStackWidgets.Matches($code)) {
        Add-ExtractedString (ConvertFrom-CppStringLiteral $swm.Groups[2].Value) 'widget_ctor' $file "$($swm.Groups[1].Value)[stack]"
    }
    $rxStackCommaCheck = [regex]'\bQCheckBox\s+[A-Za-z_][A-Za-z0-9_]*\s*\(\s*"(?:\\.|[^"\\])*"\s*\)\s*,\s*[A-Za-z_][A-Za-z0-9_]*\s*\(\s*("(?:\\.|[^"\\])*")\s*\)'
    foreach ($sccm in $rxStackCommaCheck.Matches($code)) {
        Add-ExtractedString (ConvertFrom-CppStringLiteral $sccm.Groups[1].Value) 'checkbox' $file 'QCheckBox[stack2]'
    }

    # 3. Ternary inside UI calls: fn(cond ? "A" : "B") or fn(c1 ? "A" : c2 ? "B" : "C")
    $rxTernaryCall = [regex]'\b(setWindowTitle|setToolTip|setText|setStatus|setDetail|showMessage|addAction|QLabel|QPushButton|QCheckBox|edit|begin|maskAction|progress)\s*\(([^;]{3,260}?)\)'
    foreach ($tm in $rxTernaryCall.Matches($code)) {
        $fn = $tm.Groups[1].Value
        $argExpr = $tm.Groups[2].Value
        if ($argExpr.Contains('?')) {
            foreach ($sm in $rxStrArg.Matches($argExpr)) {
                # Skip contains("ONNX Runtime") condition literals before '?'
                $beforeLit = $argExpr.Substring(0, $sm.Index)
                if ($beforeLit -match '(contains|objectName|property|==|!=)\s*\(?\s*$') { continue }
                Add-ExtractedString (ConvertFrom-CppStringLiteral $sm.Value) 'widget_text' $file "${fn}[ternary]"
            }
        }
    }

    # 4. Positional multi-arg UI helpers:
    # action(menu, "Title", ...), addToolbarTitle(bar, "Title", "obj"), addToolbarCaption(bar, "Cap", "obj"),
    # addOptionCheck(bar, "Label", "obj"), addCommandPill(bar, "Label", "obj", ...), addSlider(layout, "Label", ...),
    # addSection(sections, "Title", "id", ...), target("id", "Label", ...), row("id", "Label", ...)
    $rxArg2 = [regex]'\b(action|addToolbarTitle|addToolbarCaption|addOptionCheck|addCommandPill|addSlider|addSection|target)\s*\([^,\(\)]+,\s*((?:u8|L|u)?"(?:\\.|[^"\\])*")'
    foreach ($am in $rxArg2.Matches($code)) {
        $fn = $am.Groups[1].Value
        Add-ExtractedString (ConvertFrom-CppStringLiteral $am.Groups[2].Value) 'toolbar_or_panel' $file "${fn}[arg2]"
    }

    # bindCommand(action, "Section", "Title", ...)
    $rxBind = [regex]'\bbindCommand\s*\([^,]+,\s*("(?:\\.|[^"\\])*")\s*,\s*("(?:\\.|[^"\\])*")'
    foreach ($bm in $rxBind.Matches($code)) {
        Add-ExtractedString (ConvertFrom-CppStringLiteral $bm.Groups[1].Value) 'menu' $file 'bindCommand[section]'
        Add-ExtractedString (ConvertFrom-CppStringLiteral $bm.Groups[2].Value) 'command' $file 'bindCommand[title]'
    }

    # addRow("Label", ...) or row("Label", &widget) or fields_.addRow("Label", ...)
    $rxAddRow = [regex]'\b(addRow|row)\s*\(\s*("(?:\\.|[^"\\])*")\s*,'
    foreach ($rm in $rxAddRow.Matches($code)) {
        $fn = $rm.Groups[1].Value
        $lit = ConvertFrom-CppStringLiteral $rm.Groups[2].Value
        Add-ExtractedString $lit 'form_label' $file $fn
    }
    # RawImportDialog row("sliderObj", "Label", ...)
    $rxRawRow = [regex]'\brow\s*\(\s*"[a-z][A-Za-z0-9_]*"\s*,\s*("(?:\\.|[^"\\])*")'
    foreach ($rrm in $rxRawRow.Matches($code)) {
        Add-ExtractedString (ConvertFrom-CppStringLiteral $rrm.Groups[1].Value) 'form_label' $file 'row[arg2]'
    }

    # AdjustmentDialog property("group", "key", "Label", ...) and add(groupIdx, "key", "Label", ...)
    $rxAdjProp = [regex]'\bproperty\s*\(\s*"[A-Za-z0-9_]+"\s*,\s*"[A-Za-z0-9_]+"\s*,\s*("(?:\\.|[^"\\])*")'
    foreach ($pm in $rxAdjProp.Matches($code)) {
        Add-ExtractedString (ConvertFrom-CppStringLiteral $pm.Groups[1].Value) 'slider_label' $file 'AdjustmentDialog::property'
    }
    $rxAdjAdd = [regex]'\badd\s*\(\s*[0-9]+\s*,\s*"[A-Za-z0-9_]+"\s*,\s*("(?:\\.|[^"\\])*")'
    foreach ($aam in $rxAdjAdd.Matches($code)) {
        Add-ExtractedString (ConvertFrom-CppStringLiteral $aam.Groups[1].Value) 'slider_label' $file 'AdjustmentDialog::add'
    }

    # FilterActions / DrawingActions / SubjectDialog number(...) / control(...) / shapeSliderField(...)
    $rxNum1 = [regex]'\b(number|shapeSliderField|addTool)\s*\(\s*("(?:\\.|[^"\\])*")\s*,'
    foreach ($nm in $rxNum1.Matches($code)) {
        Add-ExtractedString (ConvertFrom-CppStringLiteral $nm.Groups[2].Value) 'slider_label' $file $nm.Groups[1].Value
    }
    $rxNum2 = [regex]'\bnumber\s*\(\s*[A-Za-z_][A-Za-z0-9_]*\s*,\s*("(?:\\.|[^"\\])*")\s*,\s*"[a-z][A-Za-z0-9_]*"'
    foreach ($nm2 in $rxNum2.Matches($code)) {
        Add-ExtractedString (ConvertFrom-CppStringLiteral $nm2.Groups[1].Value) 'form_label' $file 'DrawingActions::number'
    }
    $rxSubjCtrl = [regex]'\bcontrol\s*\([^,]+,[^,]+,\s*tr\(\s*("(?:\\.|[^"\\])*")\s*\)'
    foreach ($scm in $rxSubjCtrl.Matches($code)) {
        Add-ExtractedString (ConvertFrom-CppStringLiteral $scm.Groups[1].Value) 'slider_label' $file 'SubjectDialog::control'
    }

    # LayerPanel context menu add("Label", intCmd...) and LayerPanelAssembly footer addButton/addMenu
    if ($file -eq 'src/ui/LayerPanel.cpp') {
        $rxCtxAdd = [regex]'\badd\s*\(\s*("(?:\\.|[^"\\])*")\s*,\s*[0-9]+'
        foreach ($cam in $rxCtxAdd.Matches($code)) {
            Add-ExtractedString (ConvertFrom-CppStringLiteral $cam.Groups[1].Value) 'context_menu' $file 'LayerPanel::add'
        }
        $rxItemTip = [regex]'setToolTip\s*\(\s*[0-9]+\s*,\s*([^;]+?)\)'
        foreach ($itm in $rxItemTip.Matches($code)) {
            foreach ($sm in $rxStrArg.Matches($itm.Groups[1].Value)) {
                Add-ExtractedString (ConvertFrom-CppStringLiteral $sm.Value) 'tooltip' $file 'QTreeWidgetItem::setToolTip'
            }
        }
    }
    if ($file -eq 'src/ui/LayerPanelAssembly.cpp') {
        $rxFooterBtn = [regex]'\b(addButton|addMenu)\s*\(\s*"[a-z\-]+"\s*,\s*"[A-Za-z0-9_]+"\s*,\s*("(?:\\.|[^"\\])*")\s*,\s*("(?:\\.|[^"\\])*")'
        foreach ($fbm in $rxFooterBtn.Matches($code)) {
            Add-ExtractedString (ConvertFrom-CppStringLiteral $fbm.Groups[2].Value) 'tooltip' $file 'LayerPanelAssembly::footer[name]'
            Add-ExtractedString (ConvertFrom-CppStringLiteral $fbm.Groups[3].Value) 'tooltip' $file 'LayerPanelAssembly::footer[tip]'
        }
    }

    # UpdatePanel / GifTimeline button(...) helpers and QMessageBox/QDialogButtonBox addButton("Label", Role)
    $rxMsgAddBtn = [regex]'\baddButton\s*\(\s*("(?:\\.|[^"\\])*")\s*,\s*Q(MessageBox|DialogButtonBox)::'
    foreach ($mbm in $rxMsgAddBtn.Matches($code)) {
        Add-ExtractedString (ConvertFrom-CppStringLiteral $mbm.Groups[1].Value) 'button' $file 'addButton'
    }
    $rxHelperBtn1 = [regex]'\bbutton\s*\(\s*row\s*,\s*("(?:\\.|[^"\\])*")\s*,'
    foreach ($hb1 in $rxHelperBtn1.Matches($code)) {
        Add-ExtractedString (ConvertFrom-CppStringLiteral $hb1.Groups[1].Value) 'button' $file 'UpdatePanel::button'
    }
    $rxHelperBtn2 = [regex]'\bbutton\s*\(\s*("(?:\\.|[^"\\])*")\s*,\s*"[a-z][A-Za-z0-9_]*"\s*,\s*("(?:\\.|[^"\\])*")\s*\)'
    foreach ($hb2 in $rxHelperBtn2.Matches($code)) {
        Add-ExtractedString (ConvertFrom-CppStringLiteral $hb2.Groups[1].Value) 'button' $file 'GifTimeline::button'
        Add-ExtractedString (ConvertFrom-CppStringLiteral $hb2.Groups[2].Value) 'tooltip' $file 'GifTimeline::button[tip]'
    }

    # 5. Brace-enclosed UI item lists: addItems({...}), SegmentedControl({...}), setHeaderLabels({...}), dropdown("id", {...}), addDropdown(bar, "id", "acc", {...}), choice(box, "id", "Label", {...})
    $rxBraceLists = [regex]'\b(addItems|SegmentedControl|setHeaderLabels)\s*\(\s*\{([^\}]*)\}'
    foreach ($blm in $rxBraceLists.Matches($code)) {
        $fn = $blm.Groups[1].Value
        $cat = if ($fn -eq 'SegmentedControl') { 'segmented_control' } elseif ($fn -eq 'setHeaderLabels') { 'header_label' } else { 'combo_item' }
        foreach ($sm in $rxStrArg.Matches($blm.Groups[2].Value)) {
            Add-ExtractedString (ConvertFrom-CppStringLiteral $sm.Value) $cat $file $fn
        }
    }
    $rxDropdownList = [regex]'\b(dropdown|addDropdown)\s*\([^\{\};]*?\{([^\}]*)\}'
    foreach ($dlm in $rxDropdownList.Matches($code)) {
        foreach ($sm in $rxStrArg.Matches($dlm.Groups[2].Value)) {
            Add-ExtractedString (ConvertFrom-CppStringLiteral $sm.Value) 'combo_item' $file $dlm.Groups[1].Value
        }
    }
    $rxChoiceList = [regex]'\bchoice\s*\([^,]+,\s*"[A-Za-z0-9_]+"\s*,\s*("(?:\\.|[^"\\])*")\s*,\s*\{([^\}]*)\}'
    foreach ($clm in $rxChoiceList.Matches($code)) {
        Add-ExtractedString (ConvertFrom-CppStringLiteral $clm.Groups[1].Value) 'form_label' $file 'choice[label]'
        foreach ($sm in $rxStrArg.Matches($clm.Groups[2].Value)) {
            Add-ExtractedString (ConvertFrom-CppStringLiteral $sm.Value) 'combo_item' $file 'choice[item]'
        }
    }
    $rxAddItem = [regex]'\baddItem\s*\(\s*("(?:\\.|[^"\\])*")'
    foreach ($aim in $rxAddItem.Matches($code)) {
        Add-ExtractedString (ConvertFrom-CppStringLiteral $aim.Groups[1].Value) 'combo_item' $file 'addItem'
    }

    # 6. Dialogs: QMessageBox, QColorDialog::getColor, chooseColor, QInputDialog, askAmount, QProgressDialog, ExportProgressDialog, drawText, lpstrTitle, MessageBoxW
    $rxMsgBoxStatic = [regex]'QMessageBox::(critical|warning|information|question)\s*\([^,]+,\s*("(?:\\.|[^"\\])*")\s*(?:,\s*("(?:\\.|[^"\\])*"))?'
    foreach ($mbs in $rxMsgBoxStatic.Matches($code)) {
        Add-ExtractedString (ConvertFrom-CppStringLiteral $mbs.Groups[2].Value) 'dialog_title' $file "QMessageBox::$($mbs.Groups[1].Value)"
        if ($mbs.Groups[3].Success) {
            Add-ExtractedString (ConvertFrom-CppStringLiteral $mbs.Groups[3].Value) 'dialog_text' $file "QMessageBox::$($mbs.Groups[1].Value)"
        }
    }
    $rxMsgBoxCtor = [regex]'QMessageBox(?:\s+[A-Za-z_][A-Za-z0-9_]*)?\s*\(\s*QMessageBox::[A-Za-z]+\s*,\s*("(?:\\.|[^"\\])*")\s*(?:,\s*("(?:\\.|[^"\\])*"))?'
    foreach ($mbc in $rxMsgBoxCtor.Matches($code)) {
        Add-ExtractedString (ConvertFrom-CppStringLiteral $mbc.Groups[1].Value) 'dialog_title' $file 'QMessageBox::QMessageBox'
        if ($mbc.Groups[2].Success) {
            Add-ExtractedString (ConvertFrom-CppStringLiteral $mbc.Groups[2].Value) 'dialog_text' $file 'QMessageBox::QMessageBox'
        }
    }
    $rxColorDlg = [regex]'QColorDialog::getColor\s*\([^,]+,[^,]+,\s*("(?:\\.|[^"\\])*")'
    foreach ($cdm in $rxColorDlg.Matches($code)) {
        Add-ExtractedString (ConvertFrom-CppStringLiteral $cdm.Groups[1].Value) 'dialog_title' $file 'QColorDialog::getColor'
    }
    $rxChooseColor = [regex]'\bchooseColor\s*\([^;]+?,\s*("(?:\\.|[^"\\])*")'
    foreach ($ccm in $rxChooseColor.Matches($code)) {
        Add-ExtractedString (ConvertFrom-CppStringLiteral $ccm.Groups[1].Value) 'dialog_title' $file 'chooseColor'
    }
    $rxInputDlg = [regex]'QInputDialog::(getText|getDouble|getInt)\s*\([^,]+,\s*("(?:\\.|[^"\\])*")\s*,\s*("(?:\\.|[^"\\])*")'
    foreach ($idm in $rxInputDlg.Matches($code)) {
        Add-ExtractedString (ConvertFrom-CppStringLiteral $idm.Groups[2].Value) 'dialog_title' $file "QInputDialog::$($idm.Groups[1].Value)"
        Add-ExtractedString (ConvertFrom-CppStringLiteral $idm.Groups[3].Value) 'form_label' $file "QInputDialog::$($idm.Groups[1].Value)"
    }
    $rxAskAmt = [regex]'\baskAmount\s*\([^,]+,[^,]+,\s*([^,]+),\s*("(?:\\.|[^"\\])*")'
    foreach ($aam2 in $rxAskAmt.Matches($code)) {
        foreach ($sm in $rxStrArg.Matches($aam2.Groups[1].Value)) {
            Add-ExtractedString (ConvertFrom-CppStringLiteral $sm.Value) 'dialog_title' $file 'askAmount[title]'
        }
        Add-ExtractedString (ConvertFrom-CppStringLiteral $aam2.Groups[2].Value) 'form_label' $file 'askAmount[label]'
    }
    $rxProgDlg = [regex]'\b(QProgressDialog|progress)\s*(?:[A-Za-z_][A-Za-z0-9_]*\s*)?\(\s*("(?:\\.|[^"\\])*")\s*,\s*("(?:\\.|[^"\\])*")'
    foreach ($pdm in $rxProgDlg.Matches($code)) {
        Add-ExtractedString (ConvertFrom-CppStringLiteral $pdm.Groups[2].Value) 'progress_text' $file 'QProgressDialog'
        Add-ExtractedString (ConvertFrom-CppStringLiteral $pdm.Groups[3].Value) 'button' $file 'QProgressDialog[cancel]'
    }
    $rxExpProg = [regex]'ExportProgressDialog\s+[A-Za-z_][A-Za-z0-9_]*\s*\([^,]+,\s*("(?:\\.|[^"\\])*")\s*,\s*("(?:\\.|[^"\\])*")'
    foreach ($epm in $rxExpProg.Matches($code)) {
        Add-ExtractedString (ConvertFrom-CppStringLiteral $epm.Groups[1].Value) 'window_title' $file 'ExportProgressDialog[title]'
        Add-ExtractedString (ConvertFrom-CppStringLiteral $epm.Groups[2].Value) 'progress_text' $file 'ExportProgressDialog[heading]'
    }
    $rxDrawText = [regex]'\bdrawText\s*\([^;]+?,\s*("(?:\\.|[^"\\])*")\s*\)'
    foreach ($dtm in $rxDrawText.Matches($code)) {
        Add-ExtractedString (ConvertFrom-CppStringLiteral $dtm.Groups[1].Value) 'draw_text' $file 'QPainter::drawText'
    }
    $rxLpTitle = [regex]'lpstrTitle\s*=\s*(L"(?:\\.|[^"\\])*")'
    foreach ($lpm in $rxLpTitle.Matches($code)) {
        Add-ExtractedString (ConvertFrom-CppStringLiteral $lpm.Groups[1].Value) 'dialog_title' $file 'OPENFILENAMEW::lpstrTitle'
    }
    $rxWinMsgBox = [regex]'MessageBoxW\s*\([^,]+,\s*(L"(?:\\.|[^"\\])*")\s*,\s*(L"(?:\\.|[^"\\])*")'
    foreach ($wmm in $rxWinMsgBox.Matches($code)) {
        Add-ExtractedString (ConvertFrom-CppStringLiteral $wmm.Groups[1].Value) 'dialog_text' $file 'MessageBoxW'
        Add-ExtractedString (ConvertFrom-CppStringLiteral $wmm.Groups[2].Value) 'dialog_title' $file 'MessageBoxW'
    }

    # 7. Data tables, arrays, and switch-returned UI labels in specific files
    $rxNamedArrays = [regex]'\b(blendNames|kinds|ranges|channels|names|lineStyles|lineCaps|leftLabels|rightLabels|labels|titles|effectLabels|maskLabels|adjustments|filters|presets|wheelNames|geometryCaptions|geometryNames)\s*(?:\[\s*\])?\s*\{([^\};]+)\}'
    foreach ($nam in $rxNamedArrays.Matches($code)) {
        $arrName = $nam.Groups[1].Value
        # Skip channel match table names{QStringList{"r","red"}...} in FileActions.cpp
        if ($file -eq 'src/ui/FileActions.cpp' -and $arrName -eq 'names') { continue }
        # Skip accessibility-only names[]{"Retouch diameter"...} in RetouchActions.cpp
        if ($file -eq 'src/ui/RetouchActions.cpp' -and $arrName -eq 'names') { continue }
        foreach ($sm in $rxStrArg.Matches($nam.Groups[2].Value)) {
            Add-ExtractedString (ConvertFrom-CppStringLiteral $sm.Value) "table:${arrName}" $file $arrName
        }
    }

    # Pair tables in AdjustmentDialog / MainWindow / AdjustmentActions / ProjectActions / LayerActions / LayerPanelAssembly
    if ($file -eq 'src/ui/AdjustmentDialog.cpp') {
        $rxPairs = [regex]'\{\s*"[a-z][A-Za-z0-9_]*"\s*,\s*("[A-Z](?:\\.|[^"\\])*")\s*\}'
        foreach ($prm in $rxPairs.Matches($code)) {
            Add-ExtractedString (ConvertFrom-CppStringLiteral $prm.Groups[1].Value) 'slider_label' $file 'AdjustmentDialog::pair'
        }
    }
    if ($file -eq 'src/ui/MainWindow.cpp') {
        $rxTools = [regex]'\{\s*("(?:\\.|[^"\\])*")\s*,\s*Tool::'
        foreach ($tlm in $rxTools.Matches($code)) {
            Add-ExtractedString (ConvertFrom-CppStringLiteral $tlm.Groups[1].Value) 'tool' $file 'ToolEntry'
        }
        $rxFlyout = [regex]'ToolFlyoutButton::Entry\s*\{[^\}]+?\}'
        foreach ($flm in $rxFlyout.Matches($code)) {
            foreach ($sm in $rxStrArg.Matches($flm.Value)) {
                Add-ExtractedString (ConvertFrom-CppStringLiteral $sm.Value) 'tool_flyout' $file 'ToolFlyoutButton'
            }
        }
    }
    if ($file -eq 'src/ui/AdjustmentActions.cpp' -or $file -eq 'src/ui/FilterActions.cpp') {
        $rxFilterArr = [regex]'filterItems\[\s*\]\s*\{([^\};]+)\}'
        foreach ($fam in $rxFilterArr.Matches($code)) {
            $rxFilterPair = [regex]'\{\s*("(?:\\.|[^"\\])*")\s*,\s*[0-9]+\s*\}'
            foreach ($fim in $rxFilterPair.Matches($fam.Groups[1].Value)) {
                Add-ExtractedString (ConvertFrom-CppStringLiteral $fim.Groups[1].Value) 'filter' $file 'filterItems'
            }
        }
        $rxFnList = [regex]'filterKindNames\(\)\s*\{\s*return\s*\{([^\}]+)\}'
        foreach ($fnm in $rxFnList.Matches($code)) {
            foreach ($sm in $rxStrArg.Matches($fnm.Groups[1].Value)) {
                Add-ExtractedString (ConvertFrom-CppStringLiteral $sm.Value) 'filter' $file 'filterKindNames'
            }
        }
    }
    if ($file -eq 'src/ui/AboutDialog.cpp') {
        $rxAboutPara = [regex]'paragraphs\s*\{([^\}]+)\}'
        foreach ($apm in $rxAboutPara.Matches($code)) {
            foreach ($sm in $rxStrArg.Matches($apm.Groups[1].Value)) {
                Add-ExtractedString (ConvertFrom-CppStringLiteral $sm.Value) 'about_text' $file 'AboutDialog::paragraphs'
            }
        }
    }
    if ($file -eq 'src/ui/ProjectActions.cpp') {
        $rxPresets = [regex]'\{\s*("(?:\\.|[^"\\])*")\s*,\s*("(?:\\.|[^"\\])*")\s*,\s*editing::PrintUnit::'
        foreach ($psm in $rxPresets.Matches($code)) {
            Add-ExtractedString (ConvertFrom-CppStringLiteral $psm.Groups[1].Value) 'preset_category' $file 'NewCanvasPreset'
            Add-ExtractedString (ConvertFrom-CppStringLiteral $psm.Groups[2].Value) 'preset_item' $file 'NewCanvasPreset'
        }
    }
    if ($file -eq 'src/ui/LayerActions.cpp') {
        $rxMaskEntries = [regex]'\{\s*("(?:\\.|[^"\\])*")\s*,\s*"mask[A-Za-z]+"\s*,\s*ui::MaskCommand::'
        foreach ($mem in $rxMaskEntries.Matches($code)) {
            Add-ExtractedString (ConvertFrom-CppStringLiteral $mem.Groups[1].Value) 'menu_action' $file 'LayerActions::MaskEntry'
        }
    }
    if ($file -eq 'src/ui/PaletteSwatches.cpp') {
        $rxTips = [regex]'\btips\s*\{([^\}]+)\}'
        foreach ($tpm in $rxTips.Matches($code)) {
            foreach ($sm in $rxStrArg.Matches($tpm.Groups[1].Value)) {
                Add-ExtractedString (ConvertFrom-CppStringLiteral $sm.Value) 'tooltip' $file 'PaletteSwatches::tips'
            }
        }
    }
    if ($file -eq 'src/ui/PaletteActions.cpp') {
        # Status bar tool hints and color picker titles
        $rxFromUtf8 = [regex]'QString::fromUtf8\s*\(\s*([^;\)]+?)\s*\)'
        foreach ($fum in $rxFromUtf8.Matches($code)) {
            foreach ($sm in $rxStrArg.Matches($fum.Groups[1].Value)) {
                Add-ExtractedString (ConvertFrom-CppStringLiteral $sm.Value) 'status_bar_hint' $file 'PaletteActions::statusHint'
            }
        }
        $rxPickerTitle = [regex]'"Color Picker \([^\)]+\)"'
        foreach ($ptm in $rxPickerTitle.Matches($code)) {
            Add-ExtractedString (ConvertFrom-CppStringLiteral $ptm.Value) 'window_title' $file 'PaletteDialog[title]'
        }
    }
    if ($file -eq 'src/ui/VisualStyle.cpp') {
        $rxMenuNames = [regex]'(?:std::pair|title:)\s*\{([^\}]+)\}'
        foreach ($mnm in $rxMenuNames.Matches($code)) {
            foreach ($sm in $rxStrArg.Matches($mnm.Groups[1].Value)) {
                Add-ExtractedString (ConvertFrom-CppStringLiteral $sm.Value) 'menu' $file 'VisualStyle::menus'
            }
        }
        $rxWinCtrl = [regex]'"(Close window|Minimize window|Maximize or restore window)"'
        foreach ($wcm in $rxWinCtrl.Matches($code)) {
            Add-ExtractedString (ConvertFrom-CppStringLiteral $wcm.Value) 'tooltip' $file 'WindowDot'
        }
    }
    if ($file -eq 'src/ui/UpdatePanel.cpp' -or $file -eq 'src/ui/RawImportDialog.cpp') {
        $rxInfoAssign = [regex]'(?:result\.information\s*=|reasons\s*<<|notice\s*=\s*new\s*QLabel\()\s*("(?:\\.|[^"\\])*")'
        foreach ($iam in $rxInfoAssign.Matches($code)) {
            Add-ExtractedString (ConvertFrom-CppStringLiteral $iam.Groups[1].Value) 'info_text' $file 'status_or_info'
        }
    }
    if ($file -eq 'src/ui/WhatsNew.cpp') {
        $rxAppendSec = [regex]'\bappend\s*\(\s*("(?:\\.|[^"\\])*")\s*,\s*notes\.'
        foreach ($asm in $rxAppendSec.Matches($code)) {
            Add-ExtractedString (ConvertFrom-CppStringLiteral $asm.Groups[1].Value) 'section_title' $file 'WhatsNew::append'
        }
    }
    if ($file -eq 'src/filters/CameraRaw.cpp') {
        $rxRetSummary = [regex]'case\s+CameraRawProcess::Version[1-6]\s*:\s*return\s+("(?:\\.|[^"\\])*")'
        foreach ($rsm in $rxRetSummary.Matches($code)) {
            Add-ExtractedString (ConvertFrom-CppStringLiteral $rsm.Groups[1].Value) 'info_text' $file 'CameraRawCalibrationSettings::summary'
        }
    }
    if ($file -eq 'src/ui/RetouchActions.cpp') {
        $rxRetMode = [regex]'case\s+retouch::Mode::[A-Za-z]+\s*:\s*return\s+("(?:\\.|[^"\\])*")|default\s*:\s*return\s+("(?:\\.|[^"\\])*")'
        foreach ($rmm in $rxRetMode.Matches($code)) {
            $tok = if ($rmm.Groups[1].Success) { $rmm.Groups[1].Value } else { $rmm.Groups[2].Value }
            Add-ExtractedString (ConvertFrom-CppStringLiteral $tok) 'history_action' $file 'RetouchActions::modeName'
        }
    }
}

$zip.Dispose()

$sortedStrings = New-Object System.Collections.Generic.List[object]
foreach ($k in ($records.Keys | Sort-Object -CaseSensitive)) {
    $r = $records[$k]
    $sortedStrings.Add([ordered]@{
        text          = $r.text
        normalizedKey = $r.normalizedKey
        categories    = @($r.categories | Sort-Object)
        files         = @($r.files | Sort-Object)
        callSites     = @($r.callSites)
    })
}

$sortedTemplates = New-Object System.Collections.Generic.List[object]
foreach ($k in ($templates.Keys | Sort-Object -CaseSensitive)) {
    $r = $templates[$k]
    $sortedTemplates.Add([ordered]@{
        text          = $r.text
        normalizedKey = $r.normalizedKey
        categories    = @($r.categories | Sort-Object)
        files         = @($r.files | Sort-Object)
        callSites     = @($r.callSites)
    })
}

$uniqueNormalizedKeys = @($sortedStrings | ForEach-Object { $_.normalizedKey } | Where-Object { $_ -ne '' } | Sort-Object -CaseSensitive -Unique)

$payload = [ordered]@{
    summary = [ordered]@{
        sourceArchive          = 'CompositorWindows-1.6.4/CompositorWindows/sources/CompositorWindows-source.zip'
        uiFilesScanned         = $uiEntries.Count
        companionFilesScanned  = $companionEntries.Count
        totalFilesScanned      = $allScanEntries.Count
        uniqueUiStrings        = $sortedStrings.Count
        uniqueNormalizedKeys   = $uniqueNormalizedKeys.Count
        uniqueFormatTemplates  = $sortedTemplates.Count
    }
    strings         = $sortedStrings
    formatTemplates = $sortedTemplates
}

$jsonOut = $payload | ConvertTo-Json -Depth 6
$utf8NoBom = New-Object System.Text.UTF8Encoding($false)
[System.IO.File]::WriteAllText($outJson, $jsonOut, $utf8NoBom)

Write-Output ("Extracted {0} unique UI strings ({1} unique normalized base keys, {2} format templates) across {3} src/ui/* files (+ {4} companion files) -> {5}" -f `
    $sortedStrings.Count, $uniqueNormalizedKeys.Count, $sortedTemplates.Count, $uiEntries.Count, $companionEntries.Count, $outJson)
