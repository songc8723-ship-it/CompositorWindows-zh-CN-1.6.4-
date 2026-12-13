$ErrorActionPreference = 'Stop'

function U([string]$Escaped) {
    return [regex]::Unescape($Escaped)
}

$repoRoot    = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$jsonPath    = Join-Path $repoRoot 'l10n\assets\zh_CN.json'
$extractPs1  = Join-Path $repoRoot 'l10n\tools\extract_ui_strings.ps1'
$extractJson = Join-Path $repoRoot 'l10n\build\extracted_ui_strings.json'
$buildDir    = Join-Path $repoRoot 'l10n\build'
$zigExe      = Join-Path $repoRoot 'l10n\.toolchain\zig\zig.exe'
$testDictExe = Join-Path $buildDir 'test_dict.exe'

if (-not (Test-Path -LiteralPath $jsonPath)) {
    throw "FAIL: zh_CN.json missing at $jsonPath"
}

# 1. Strict UTF-8 (no BOM) check
$rawBytes = [System.IO.File]::ReadAllBytes($jsonPath)
if ($rawBytes.Length -eq 0) {
    throw "FAIL: zh_CN.json is empty"
}
if ($rawBytes.Length -ge 3 -and $rawBytes[0] -eq 0xEF -and $rawBytes[1] -eq 0xBB -and $rawBytes[2] -eq 0xBF) {
    throw "FAIL: zh_CN.json must be UTF-8 without BOM, but UTF-8 BOM (EF BB BF) was found"
}
$strictUtf8 = New-Object System.Text.UTF8Encoding($false, $true)
try {
    $jsonText = $strictUtf8.GetString($rawBytes)
} catch {
    throw "FAIL: zh_CN.json contains invalid UTF-8 byte sequence: $($_.Exception.Message)"
}

# 2. JSON parse & schema validation (use JavaScriptSerializer so case-distinct keys like "Magic Wand" vs "Magic wand" are preserved)
Add-Type -AssemblyName System.Web.Extensions
$jss = New-Object System.Web.Script.Serialization.JavaScriptSerializer
$jss.MaxJsonLength = 67108864
$doc = $jss.DeserializeObject($jsonText)
if ($null -eq $doc -or -not $doc.ContainsKey('meta') -or $null -eq $doc['meta']) {
    throw "FAIL: zh_CN.json missing top-level 'meta' object"
}
if (-not $doc.ContainsKey('entries') -or $null -eq $doc['entries']) {
    throw "FAIL: zh_CN.json missing top-level 'entries' object"
}

$entriesMap = New-Object 'System.Collections.Generic.Dictionary[string,object]' ([System.StringComparer]::Ordinal)
foreach ($kv in $doc['entries'].GetEnumerator()) {
    $key = [string]$kv.Key
    $val = $kv.Value
    if ([string]::IsNullOrEmpty($key)) {
        throw "FAIL: empty key in entries"
    }
    if ($null -eq $val -or -not $val.ContainsKey('zh') -or [string]::IsNullOrWhiteSpace([string]$val['zh'])) {
        throw "FAIL: entry '$key' missing non-empty 'zh' string"
    }
    $mode = [string]$val['mode']
    if ($mode -cne 'full' -and $mode -cne 'compact') {
        throw "FAIL: entry '$key' has invalid mode '$mode' (expected 'full' or 'compact')"
    }
    if ($key.EndsWith((U '\u2026')) -or $key.EndsWith('...') -or $key.EndsWith(':') -or $key.EndsWith(': ')) {
        throw "FAIL: entry '$key' retains trailing ellipsis or colon; store normalized base key instead"
    }
    if ($key -match '(?<!&)&[A-Za-z0-9]') {
        throw "FAIL: entry '$key' retains '&' mnemonic; store normalized base key instead"
    }
    $zhStr = [string]$val['zh']
    if ($zhStr.EndsWith((U '\u2026')) -or $zhStr.EndsWith('...')) {
        throw "FAIL: entry '$key' zh value '$zhStr' ends with ellipsis, which causes double ellipsis on 'Key...' menu items"
    }
    $entriesMap[$key] = [PSCustomObject]@{
        zh   = $zhStr
        mode = $mode
    }
}

$entryCount = $entriesMap.Count
if ($entryCount -lt 500) {
    throw "FAIL: expected >= 500 entries in zh_CN.json, got $entryCount"
}

# 3. Verify with C loader (test_dict.exe --verify-json)
if (-not (Test-Path -LiteralPath $buildDir)) {
    New-Item -ItemType Directory -Path $buildDir -Force | Out-Null
}
if (-not (Test-Path -LiteralPath $testDictExe)) {
    $env:ZIG_GLOBAL_CACHE_DIR = Join-Path $buildDir '.zig-cache-global'
    $env:ZIG_LOCAL_CACHE_DIR  = Join-Path $buildDir '.zig-cache-local'
    & $zigExe cc -target x86_64-windows-gnu -O2 -Wall -Wextra -Werror `
        (Join-Path $repoRoot 'l10n\tests\test_dict.c') `
        (Join-Path $repoRoot 'l10n\src\dict.c') `
        -o $testDictExe
    if ($LASTEXITCODE -ne 0) {
        throw "FAIL: could not compile test_dict.exe (exit $LASTEXITCODE)"
    }
}

$verifyOut = & $testDictExe --verify-json $jsonPath 2>&1
if ($LASTEXITCODE -ne 0) {
    throw "FAIL: test_dict.exe --verify-json rejected zh_CN.json: $verifyOut"
}

# 4. Required Adobe Photoshop Simplified Chinese anchor terms
$menuAnchors = [ordered]@{
    'File'        = (U '\u6587\u4EF6')
    'Edit'        = (U '\u7F16\u8F91')
    'Image'       = (U '\u56FE\u50CF')
    'Layer'       = (U '\u56FE\u5C42')
    'Select'      = (U '\u9009\u62E9')
    'Adjustments' = (U '\u8C03\u6574')
    'Filters'     = (U '\u6EE4\u955C')
    'View'        = (U '\u89C6\u56FE')
    'Help'        = (U '\u5E2E\u52A9')
}

foreach ($k in $menuAnchors.Keys) {
    if (-not $entriesMap.ContainsKey($k)) {
        throw "FAIL: missing top-level menu anchor '$k'"
    }
    if ([string]$entriesMap[$k].zh -cne $menuAnchors[$k]) {
        throw "FAIL: menu anchor '$k' expected '$($menuAnchors[$k])', got '$($entriesMap[$k].zh)'"
    }
    if ([string]$entriesMap[$k].mode -cne 'compact') {
        throw "FAIL: top-level menu '$k' should have mode 'compact', got '$($entriesMap[$k].mode)'"
    }
}

$blendAnchors = [ordered]@{
    'Normal'             = (U '\u6B63\u5E38')
    'Dissolve'           = (U '\u6EB6\u89E3')
    'Darken'             = (U '\u53D8\u6697')
    'Multiply'           = (U '\u6B63\u7247\u53E0\u5E95')
    'Color Burn'         = (U '\u989C\u8272\u52A0\u6DF1')
    'Linear Burn'        = (U '\u7EBF\u6027\u52A0\u6DF1')
    'Darker Color'       = (U '\u6DF1\u8272')
    'Lighten'            = (U '\u53D8\u4EAE')
    'Screen'             = (U '\u6EE4\u8272')
    'Color Dodge'        = (U '\u989C\u8272\u51CF\u6DE1')
    'Linear Dodge (Add)' = (U '\u7EBF\u6027\u51CF\u6DE1 (\u6DFB\u52A0)')
    'Linear Dodge'       = (U '\u7EBF\u6027\u51CF\u6DE1 (\u6DFB\u52A0)')
    'Lighter Color'      = (U '\u6D45\u8272')
    'Overlay'            = (U '\u53E0\u52A0')
    'Soft Light'         = (U '\u67D4\u5149')
    'Hard Light'         = (U '\u5F3A\u5149')
    'Vivid Light'        = (U '\u4EAE\u5149')
    'Linear Light'       = (U '\u7EBF\u6027\u5149')
    'Pin Light'          = (U '\u70B9\u5149')
    'Hard Mix'           = (U '\u5B9E\u8272\u6DF7\u5408')
    'Difference'         = (U '\u5DEE\u503C')
    'Exclusion'          = (U '\u6392\u9664')
    'Subtract'           = (U '\u51CF\u53BB')
    'Divide'             = (U '\u5212\u5206')
    'Hue'                = (U '\u8272\u76F8')
    'Saturation'         = (U '\u9971\u548C\u5EA6')
    'Color'              = (U '\u989C\u8272')
    'Luminosity'         = (U '\u660E\u5EA6')
}

foreach ($k in $blendAnchors.Keys) {
    if (-not $entriesMap.ContainsKey($k)) {
        throw "FAIL: missing Photoshop blend mode anchor '$k'"
    }
    if ([string]$entriesMap[$k].zh -cne $blendAnchors[$k]) {
        throw "FAIL: blend mode '$k' expected '$($blendAnchors[$k])', got '$($entriesMap[$k].zh)'"
    }
}

$featureAnchors = [ordered]@{
    'Clone Stamp'       = (U '\u4EFF\u5236\u56FE\u7AE0')
    'Spot Healing'      = (U '\u6C61\u70B9\u4FEE\u590D\u753B\u7B14')
    'Liquify'           = (U '\u6DB2\u5316')
    'Magic Wand'        = (U '\u9B54\u68D2')
    'Levels'            = (U '\u8272\u9636')
    'Curves'            = (U '\u66F2\u7EBF')
    'Camera Raw'        = (U 'Camera Raw \u6EE4\u955C')
    'Remove Background' = (U '\u79FB\u9664\u80CC\u666F')
    'Clipping Mask'     = (U '\u526A\u8D34\u8499\u7248')
}

foreach ($k in $featureAnchors.Keys) {
    if (-not $entriesMap.ContainsKey($k)) {
        throw "FAIL: missing core feature anchor '$k'"
    }
    if ([string]$entriesMap[$k].zh -cne $featureAnchors[$k]) {
        throw "FAIL: feature anchor '$k' expected '$($featureAnchors[$k])', got '$($entriesMap[$k].zh)'"
    }
}

# 5. Extracted UI string coverage verification via live C l10n_translate()
if (-not (Test-Path -LiteralPath $extractJson)) {
    if (-not (Test-Path -LiteralPath $extractPs1)) {
        throw "FAIL: extracted_ui_strings.json missing and extract_ui_strings.ps1 not found"
    }
    & powershell -ExecutionPolicy Bypass -File $extractPs1
    if ($LASTEXITCODE -ne 0) {
        throw "FAIL: extract_ui_strings.ps1 failed with exit code $LASTEXITCODE"
    }
}

$extractedText = [System.IO.File]::ReadAllText($extractJson, $strictUtf8)
$extractedDoc  = $extractedText | ConvertFrom-Json
if ($null -eq $extractedDoc.summary -or [int]$extractedDoc.summary.uiFilesScanned -lt 141) {
    throw "FAIL: extracted_ui_strings.json did not scan all 141 src/ui/* files (got $($extractedDoc.summary.uiFilesScanned))"
}
if ($null -eq $extractedDoc.strings -or $extractedDoc.strings.Count -lt 400) {
    throw "FAIL: extracted_ui_strings.json contains suspiciously few strings ($($extractedDoc.strings.Count))"
}

$rawListPath = Join-Path $buildDir 'extracted_raw_lines.txt'
$rawLines = New-Object System.Collections.Generic.List[string]
foreach ($item in $extractedDoc.strings) {
    $s = [string]$item.text
    if (-not [string]::IsNullOrEmpty($s) -and -not $s.Contains("`n") -and -not $s.Contains("`r")) {
        $rawLines.Add($s)
    }
}
[System.IO.File]::WriteAllLines($rawListPath, $rawLines, $strictUtf8)

$covHarnessC = Join-Path $buildDir 'verify_live_coverage.c'
$covHarnessExe = Join-Path $buildDir 'verify_live_coverage.exe'

$cSource = @'
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include "../src/dict.h"

typedef LPWSTR* (WINAPI *fn_CommandLineToArgvW)(LPCWSTR lpCmdLine, int* pNumArgs);

static int check_eq(const char* actual, const char* expected, const char* label) {
    if (!actual || !expected || strcmp(actual, expected) != 0) {
        fprintf(stderr, "SPOT FAIL (%s): expected '%s', got '%s'\n",
                label, expected ? expected : "(null)", actual ? actual : "(null)");
        return 0;
    }
    return 1;
}

int main(void) {
    HMODULE hShell32 = LoadLibraryW(L"shell32.dll");
    if (!hShell32) return 2;
    fn_CommandLineToArgvW pCmd = (fn_CommandLineToArgvW)(void*)GetProcAddress(hShell32, "CommandLineToArgvW");
    if (!pCmd) return 2;
    int wargc = 0;
    LPWSTR* wargv = pCmd(GetCommandLineW(), &wargc);
    if (!wargv || wargc != 3) {
        fprintf(stderr, "Usage: verify_live_coverage.exe <zh_CN.json> <raw_lines.txt>\n");
        return 2;
    }

    if (!l10n_dict_load_file(wargv[1])) {
        fprintf(stderr, "FAIL: l10n_dict_load_file failed\n");
        return 1;
    }

    HANDLE hFile = CreateFileW(wargv[2], GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hFile == INVALID_HANDLE_VALUE) {
        fprintf(stderr, "FAIL: could not open raw_lines.txt\n");
        return 1;
    }
    LARGE_INTEGER sz;
    GetFileSizeEx(hFile, &sz);
    size_t len = (size_t)sz.QuadPart;
    char* buf = (char*)malloc(len + 1);
    DWORD got = 0;
    if (len > 0 && !ReadFile(hFile, buf, (DWORD)len, &got, NULL)) {
        CloseHandle(hFile);
        return 1;
    }
    CloseHandle(hFile);
    buf[len] = '\0';

    int total = 0;
    int missing = 0;
    int badEllipsis = 0;
    char out[1024];
    char tip[1024];

    char* line = buf;
    while (line && *line) {
        char* nl = strchr(line, '\n');
        if (nl) {
            *nl = '\0';
            if (nl > line && *(nl - 1) == '\r') {
                *(nl - 1) = '\0';
            }
        }
        if (*line != '\0') {
            total++;
            l10n_set_mode(L10N_MODE_BILINGUAL);
            bool okBi = l10n_translate(line, L10N_STYLE_FULL, out, sizeof(out), tip, sizeof(tip));
            if (!okBi || out[0] == '\0') {
                if (missing < 25) {
                    fprintf(stderr, "UNTRANSLATED: %s\n", line);
                }
                missing++;
            } else {
                if (strstr(out, "\xE2\x80\xA6\xE2\x80\xA6") != NULL) {
                    fprintf(stderr, "DOUBLE ELLIPSIS: %s -> %s\n", line, out);
                    badEllipsis++;
                }
            }
            l10n_set_mode(L10N_MODE_ZH_ONLY);
            if (!l10n_translate(line, L10N_STYLE_FULL, out, sizeof(out), NULL, 0) || out[0] == '\0') {
                missing++;
            }
        }
        line = nl ? (nl + 1) : NULL;
    }

    /* Spot-check runtime formatted strings */
    int spotOk = 1;
    l10n_set_mode(L10N_MODE_BILINGUAL);
    l10n_translate("&Layer", L10N_STYLE_FULL, out, sizeof(out), tip, sizeof(tip));
    spotOk &= check_eq(out, "\xE5\x9B\xBE\xE5\xB1\x82(&L)", "&Layer BILINGUAL");
    spotOk &= check_eq(tip, "\xE5\x9B\xBE\xE5\xB1\x82 \xE2\x80\x94 Layer", "&Layer tooltip");

    l10n_translate("Multiply", L10N_STYLE_FULL, out, sizeof(out), tip, sizeof(tip));
    spotOk &= check_eq(out, "\xE6\xAD\xA3\xE7\x89\x87\xE5\x8F\xA0\xE5\xBA\x95 (Multiply)", "Multiply BILINGUAL");

    l10n_translate("Gaussian Blur\xE2\x80\xA6", L10N_STYLE_FULL, out, sizeof(out), tip, sizeof(tip));
    spotOk &= check_eq(out, "\xE9\xAB\x98\xE6\x96\xAF\xE6\xA8\xA1\xE7\xB3\x8A (Gaussian Blur)\xE2\x80\xA6", "Gaussian Blur... BILINGUAL");

    free(buf);
    LocalFree(wargv);
    FreeLibrary(hShell32);
    l10n_dict_clear();

    if (missing > 0 || badEllipsis > 0 || !spotOk) {
        fprintf(stderr, "FAIL: total=%d missing=%d badEllipsis=%d spotOk=%d\n", total, missing, badEllipsis, spotOk);
        return 1;
    }
    return 0;
}
'@

[System.IO.File]::WriteAllText($covHarnessC, $cSource, $strictUtf8)
$env:ZIG_GLOBAL_CACHE_DIR = Join-Path $buildDir '.zig-cache-global'
$env:ZIG_LOCAL_CACHE_DIR  = Join-Path $buildDir '.zig-cache-local'
& $zigExe cc -target x86_64-windows-gnu -O2 -Wall -Wextra -Werror `
    $covHarnessC `
    (Join-Path $repoRoot 'l10n\src\dict.c') `
    -o $covHarnessExe
if ($LASTEXITCODE -ne 0) {
    throw "FAIL: verify_live_coverage.exe compilation failed ($LASTEXITCODE)"
}

& $covHarnessExe $jsonPath $rawListPath
$covExit = $LASTEXITCODE
Remove-Item -LiteralPath $covHarnessC, $covHarnessExe, $rawListPath -Force -ErrorAction SilentlyContinue
if ($covExit -ne 0) {
    throw "FAIL: live C l10n_translate coverage verification failed ($covExit)"
}

Write-Output ("PASS: zh_CN.json validated with {0} entries and 100% anchor/UI coverage" -f $entryCount)
