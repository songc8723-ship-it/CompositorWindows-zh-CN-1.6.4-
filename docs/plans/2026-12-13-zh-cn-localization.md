# CompositorWindows v1.6.4 中英双语汉化插件 Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Build and deploy a non-destructive `Qt6Test.dll` runtime localization proxy plugin and Photoshop-aligned Simplified Chinese bilingual dictionary (`zh_CN.json`) for `CompositorWindows v1.6.4`, with a live 3-mode language switcher (`中英双语对照` / `纯简体中文` / `原版英文`).

**Architecture:** A lightweight C DLL compiled via portable Zig replaces `Qt6Test.dll` (forwarding all 4 original function/DATA exports to `Qt6Test_orig.dll` at the PE export table level) and patches `Compositor.exe`'s IAT entries for `QApplication::exec`, `QDialog::exec`, `QMenu::exec`, and `QPainter::drawText`. Once `MainWindow` finishes construction and enters `QApplication::exec`, a GUI-thread translator walks Qt top-level widgets, menus, actions, combo boxes, tabs, buttons, and labels via dynamically resolved `Qt6Core`/`Qt6Gui`/`Qt6Widgets` exports, translating strings from `zh_CN.json` while preserving original English values for instant mode switching.

**Tech Stack:** C11 (compiled with portable `zig cc -target x86_64-windows-gnu` / PE `.def` export forwarding), Win32 PE IAT hooking & `SetTimer`, Qt 6.8.3 MSVC x64 exported C++ ABI, UTF-8 JSON dictionary, PowerShell 5.1 automation & UI screenshot verification (`Compositor.exe --ui-test`).

**Spec:** `docs\specs\2026-12-13-zh-cn-localization-design.md`

## Global Constraints

- Target OS & Binary: Windows 11 x64 (`AMD64`), `Compositor.exe` v1.6.4 (MSVC x64, PE `0x8664`) with bundled Qt 6.8.3 DLLs at `CompositorWindows-1.6.4\CompositorWindows`.
- Never modify `Compositor.exe` or `.comp/manifest.json` serialization strings; preserve original `Qt6Test.dll` as `Qt6Test_orig.dll` and ship `uninstall_zh_CN.bat` for one-click restoration.
- Never install global IDEs/SDKs (no Visual Studio / global Qt SDK); store portable build toolchain strictly inside `l10n\.toolchain`.
- Never translate menu/widget text before `MainWindow` construction completes (`QApplication::exec` entry), because `setupLayerActions()` (`LayerActions.cpp:201`) and `TransformActions.cpp:252` look up `a->text() == "&Layer"` during `MainWindow` initialization.
- Bilingual display rules: `full` entries render `"中文 (English)"` (preserving `&` mnemonics, trailing `…`/`...`, and `\tShortcut`); `compact` entries render `"中文"` in `bilingual` mode and expose `"中文 — English"` in the widget/action tooltip.

## Review Focus

1. **Qt accelerator mnemonics & trailing ellipsis (`"&Layer"`, `"Save &As…"`, `"Gaussian Blur..."`)**: Mnemonic `&` and trailing `…`/`...` or `\tCtrl+S` must be stripped during dictionary lookup and cleanly re-attached so shortcuts/ellipsis still work and match a single base key in `zh_CN.json`.
2. **Repeated scan idempotency (preventing `"正片叠底 (Multiply) (Multiply)"`)**: Periodic 200ms GUI scans see already-translated widget text; if current text equals `last_rendered`, the translator must no-op, and only update cached `orig_en` when the host app genuinely wrote a new English string.
3. **Recycled widget pointers & dynamic numeric labels (`"100%"`, `"Layer 1"`, `"12 px"`)**: Widgets destroyed and recreated at the same heap address or labels whose values change dynamically must validate current text against `last_rendered` before trusting cached `orig_en`, and apply numeric pattern rules without corrupting `QSpinBox` / `QDoubleSpinBox` numeric parsing (never translate `QSpinBox`/`QDoubleSpinBox` editable text).
4. **PE DATA export forwarding from `Qt6Test.dll`**: `?qtestMouseButtons@QTestPrivate@@3V?$QFlags@W4MouseButton@Qt@@@@A` and `?lastMouseTimestamp@QTest@@3HA` are global variables (`DATA`), not functions; forwarding them as code thunks crashes `--ui-test`, so `.def` export forwarding must map directly to `Qt6Test_orig.<symbol>`.
5. **UTF-8 BOM & user-edited `zh_CN.json`**: Windows Notepad often saves UTF-8 with a `0xEF 0xBB 0xBF` BOM or trailing commas; the JSON loader must tolerate UTF-8 BOM and fail gracefully back to English rather than crashing `Compositor.exe` if `zh_CN.json` is missing or malformed.

---

### Task 1: Portable Zig Toolchain & Lossless `Qt6Test.dll` PE Proxy Skeleton

**Files:**
- Create: `l10n\tools\setup_zig.ps1`
- Create: `l10n\src\Qt6Test.def`
- Create: `l10n\src\iat_hook.h`
- Create: `l10n\src\iat_hook.c`
- Create: `l10n\src\proxy_main.c`
- Create: `l10n\build.ps1`
- Test: `l10n\tests\test_proxy_forwarding.ps1`

**Interfaces:**
- Consumes: `CompositorWindows\CompositorWindows-1.6.4\CompositorWindows\Qt6Test.dll` (backed up to `Qt6Test_orig.dll`)
- Produces:
  - `bool iat_patch_module(HMODULE targetModule, const char* dllName, const char* funcName, void* newFunc, void** outOrigFunc)` in `iat_hook.h`
  - `l10n\build\Qt6Test.dll` forwarding all 4 `Qt6Test` exports to `Qt6Test_orig`

- [ ] **Step 1: Write the failing proxy forwarding & health-check test**

Create `l10n\tests\test_proxy_forwarding.ps1` asserting:
```powershell
$appDir = "CompositorWindows-1.6.4\CompositorWindows"
$builtDll = "l10n\build\Qt6Test.dll"
if (-not (Test-Path $builtDll)) { throw "Built Qt6Test.dll missing" }
if (-not (Test-Path "$appDir\Qt6Test_orig.dll")) { Copy-Item "$appDir\Qt6Test.dll" "$appDir\Qt6Test_orig.dll" }
Copy-Item $builtDll "$appDir\Qt6Test.dll" -Force
& "$appDir\Compositor.exe" --check-release-notes
if ($LASTEXITCODE -ne 0) { throw "check-release-notes failed: $LASTEXITCODE" }
& "$appDir\Compositor.exe" --update-health-check
if ($LASTEXITCODE -ne 0) { throw "update-health-check failed: $LASTEXITCODE" }
Write-Output "PASS: Proxy forwarding and health checks succeeded"
```

- [ ] **Step 2: Run test to verify it fails**

Run: `powershell -ExecutionPolicy Bypass -File l10n\tests\test_proxy_forwarding.ps1`
Expected: FAIL with `"Built Qt6Test.dll missing"`.

- [ ] **Step 3: Implement `setup_zig.ps1`, `Qt6Test.def`, `iat_hook.h/.c`, `proxy_main.c`, and `build.ps1`**

1. `setup_zig.ps1`: Downloads portable `zig-windows-x86_64-0.13.0.zip` (or latest 0.13/0.14 archive from `https://ziglang.org/download/`) into `l10n\.toolchain\zig` if `zig.exe` is not already present.
2. `Qt6Test.def`:
```def
LIBRARY Qt6Test
EXPORTS
    ?defaultMouseDelay@QTest@@YAHXZ = Qt6Test_orig.?defaultMouseDelay@QTest@@YAHXZ
    ?qWait@QTest@@YAXH@Z = Qt6Test_orig.?qWait@QTest@@YAXH@Z
    ?qtestMouseButtons@QTestPrivate@@3V?$QFlags@W4MouseButton@Qt@@@@A = Qt6Test_orig.?qtestMouseButtons@QTestPrivate@@3V?$QFlags@W4MouseButton@Qt@@@@A DATA
    ?lastMouseTimestamp@QTest@@3HA = Qt6Test_orig.?lastMouseTimestamp@QTest@@3HA DATA
```
3. `iat_hook.c`: Walks `IMAGE_DIRECTORY_ENTRY_IMPORT` of `targetModule` (`GetModuleHandleW(NULL)`), matches `dllName` case-insensitively, finds `IMAGE_IMPORT_BY_NAME->Name` equal to `funcName`, uses `VirtualProtect(..., PAGE_READWRITE, ...)` on `FirstThunk` slot, stores original pointer in `*outOrigFunc`, writes `newFunc`, and restores protection.
4. `proxy_main.c`: Minimal `DllMain` returning `TRUE` on `DLL_PROCESS_ATTACH` (`DisableThreadLibraryCalls(hinstDLL)`).
5. `build.ps1`: Compiles `proxy_main.c` + `iat_hook.c` + `Qt6Test.def` into `l10n\build\Qt6Test.dll` using `zig cc -shared -O2` (or generates forwarding export table via `zig dlltool` / PE export forwarder post-patcher script if `lld` rewrites `.def` forwarders — verify in `Get-PeExports` that the 4 exported RVAs point inside `.edata` as ASCII forwarder strings `"Qt6Test_orig.?..."`).

- [ ] **Step 4: Run `setup_zig.ps1`, `build.ps1`, and `test_proxy_forwarding.ps1` to verify PASS**

Run:
`powershell -ExecutionPolicy Bypass -File l10n\tools\setup_zig.ps1`
`powershell -ExecutionPolicy Bypass -File l10n\build.ps1`
`powershell -ExecutionPolicy Bypass -File l10n\tests\test_proxy_forwarding.ps1`
Expected: `PASS: Proxy forwarding and health checks succeeded` with exit code 0.

---

### Task 2: Dictionary Loader, Normalization & 3-Mode Formatter (`dict.h` / `dict.c`)

**Files:**
- Create: `l10n\src\dict.h`
- Create: `l10n\src\dict.c`
- Test: `l10n\tests\test_dict.c`

**Interfaces:**
- Produces:
```c
typedef enum {
    L10N_MODE_BILINGUAL = 0,
    L10N_MODE_ZH_ONLY   = 1,
    L10N_MODE_EN_ONLY   = 2
} L10nMode;

typedef enum {
    L10N_STYLE_FULL    = 0, /* bilingual: "中文 (English)" */
    L10N_STYLE_COMPACT = 1  /* bilingual: "中文", tooltip gets "中文 — English" */
} L10nStyle;

bool l10n_dict_load_file(const wchar_t* jsonPath);
bool l10n_dict_load_buffer(const char* utf8Json, size_t len);
void l10n_dict_clear(void);
void l10n_set_mode(L10nMode mode);
L10nMode l10n_get_mode(void);

/* Translates rawEn into outText (capacity outCap). If outCompactTooltip != NULL and entry is COMPACT in BILINGUAL mode, writes "中文 — English" tooltip hint. Returns true if matched. */
bool l10n_translate(const char* rawEn, L10nStyle forceMaxStyle, char* outText, size_t outCap, char* outCompactTooltip, size_t tipCap);
```

- [ ] **Step 1: Write the failing C unit test `l10n\tests\test_dict.c`**

Cover all 5 Review Focus string behaviors:
1. UTF-8 BOM (`\xEF\xBB\xBF{...}`) in JSON buffer loads cleanly; malformed JSON returns `false` without crashing.
2. Full entry `"Multiply"` -> `BILINGUAL`: `"正片叠底 (Multiply)"`, `ZH_ONLY`: `"正片叠底"`, `EN_ONLY`: `"Multiply"`.
3. Mnemonics, ellipsis, and shortcuts:
   - `"&Layer"` (`COMPACT`) -> `BILINGUAL`: `"图层(&L)"` (or `"图层"` with `&L` mnemonic preserved) and tooltip `"图层 — Layer"`.
   - `"Gaussian Blur…"` and `"Gaussian Blur..."` both match base key `"Gaussian Blur"` -> `BILINGUAL`: `"高斯模糊 (Gaussian Blur)…"`, `ZH_ONLY`: `"高斯模糊…"`.
   - `"New Canvas…\tCtrl+N"` preserves `"\tCtrl+N"` -> `"新建画布 (New Canvas)…\tCtrl+N"`.
4. `forceMaxStyle = L10N_STYLE_COMPACT` forces compact output (`"正片叠底"`) even on a `FULL` entry when used on narrow buttons/labels.
5. Dynamic prefix/pattern rules: `"Layer 12"` -> `BILINGUAL`: `"图层 12 (Layer 12)"` / `ZH_ONLY`: `"图层 12"`; `"Zoom: 150%"` -> `"缩放: 150%"`.

- [ ] **Step 2: Compile and run `test_dict.c` to verify it fails**

Run: `l10n\.toolchain\zig\zig.exe cc l10n\tests\test_dict.c -o l10n\build\test_dict.exe`
Expected: FAIL (`dict.h` not found).

- [ ] **Step 3: Implement `dict.h` and `dict.c`**

Implement a zero-dependency UTF-8 JSON parser (handling UTF-8 BOM, `\uXXXX`, `\"`, `\n`, `\t`), an open-addressing FNV-1a hash table (capacity 4096+), mnemonic/ellipsis/shortcut stripping & re-attachment:
- Strip leading/inline single `&` mnemonic (noting mnemonic letter `M`, ignoring `&&` escaped ampersand), strip `\t<shortcut>`, strip trailing `…` (`\xE2\x80\xA6`) or `...` or `:`.
- Look up normalized core string in hash table; if not found, check prefix/number rules (`Layer <N>`, `Group <N>`, `Copy of <X>`, `<N> px`, `<N>%`, `<W> × <H>`).
- Format according to `l10n_get_mode()` and `effectiveStyle = max(entry->style, forceMaxStyle)`, re-attaching `(&M)` (when mnemonic was on top-level menu `&File` -> `文件(&F)`), trailing `…` / `:`, and `\t<shortcut>`.

- [ ] **Step 4: Compile and run `test_dict.exe` to verify all assertions PASS**

Run: `l10n\.toolchain\zig\zig.exe cc -I l10n\src l10n\src\dict.c l10n\tests\test_dict.c -o l10n\build\test_dict.exe; & l10n\build\test_dict.exe`
Expected: `ALL DICT TESTS PASSED` (exit code 0).

---

### Task 3: Full Source String Extraction & Photoshop-Aligned `zh_CN.json`

**Files:**
- Create: `l10n\tools\extract_ui_strings.ps1`
- Create: `l10n\assets\zh_CN.json`
- Test: `l10n\tests\test_dict_coverage.ps1`

**Interfaces:**
- Consumes: `CompositorWindows-1.6.4\CompositorWindows\sources\CompositorWindows-source.zip`
- Produces:
  - `l10n\build\extracted_ui_strings.json` (deduplicated UI string literals categorized by source file & UI call site)
  - `l10n\assets\zh_CN.json` conforming to `l10n_dict_load_file` schema (`{"meta": {...}, "entries": { "<en>": {"zh": "<zh>", "mode": "full"|"compact"} } }`)

- [ ] **Step 1: Write the failing coverage test `l10n\tests\test_dict_coverage.ps1`**

Assert that `l10n\assets\zh_CN.json` parses as valid UTF-8 JSON, loads cleanly through `test_dict.exe --verify-json l10n\assets\zh_CN.json`, contains >= 500 UI entries, and includes exact Adobe Photoshop Simplified Chinese terms for required anchor sets:
- All top-level menus (`File`, `Edit`, `Image`, `Layer`, `Select`, `Adjustments`, `Filters`, `View`, `Help`)
- All Photoshop blend modes (`Normal`->`正常`, `Dissolve`->`溶解`, `Darken`->`变暗`, `Multiply`->`正片叠底`, `Color Burn`->`颜色加深`, `Linear Burn`->`线性加深`, `Darker Color`->`深色`, `Lighten`->`变亮`, `Screen`->`滤色`, `Color Dodge`->`颜色减淡`, `Linear Dodge (Add)`/`Linear Dodge`->`线性减淡 (添加)`, `Lighter Color`->`浅色`, `Overlay`->`叠加`, `Soft Light`->`柔光`, `Hard Light`->`强光`, `Vivid Light`->`亮光`, `Linear Light`->`线性光`, `Pin Light`->`点光`, `Hard Mix`->`实色混合`, `Difference`->`差值`, `Exclusion`->`排除`, `Subtract`->`减去`, `Divide`->`划分`, `Hue`->`色相`, `Saturation`->`饱和度`, `Color`->`颜色`, `Luminosity`->`明度`)
- Core tools, layer effects, adjustments, and filters (`Clone Stamp`->`仿制图章`, `Spot Healing`->`污点修复画笔`, `Liquify`->`液化`, `Magic Wand`->`魔棒`, `Levels`->`色阶`, `Curves`->`曲线`, `Camera Raw`->`Camera Raw 滤镜`, `Remove Background`->`移除背景`, `Clipping Mask`->`剪贴蒙版`).

- [ ] **Step 2: Run `test_dict_coverage.ps1` to verify it fails**

Run: `powershell -ExecutionPolicy Bypass -File l10n\tests\test_dict_coverage.ps1`
Expected: FAIL (`zh_CN.json` missing).

- [ ] **Step 3: Run `extract_ui_strings.ps1` across all 141 `src/ui/*` files and author `zh_CN.json`**

1. Implement `extract_ui_strings.ps1` to scan every `.cpp`/`.h` in `src/ui/` inside `CompositorWindows-source.zip` for UI string literals passed to menus, actions, buttons, labels, tooltips, dialogs, combo boxes, window titles, and custom `drawText` calls (filtering out QSS stylesheets, file extensions, objectNames, and internal settings keys).
2. Inspect the complete extracted list and author `l10n\assets\zh_CN.json` covering every extracted user-visible UI string with Photoshop-standard Simplified Chinese translations and accurate `"full"` vs `"compact"` layout tags.

- [ ] **Step 4: Run `test_dict_coverage.ps1` to verify 100% PASS**

Run: `powershell -ExecutionPolicy Bypass -File l10n\tests\test_dict_coverage.ps1`
Expected: `PASS: zh_CN.json validated with <N> entries and 100% anchor/UI coverage`.

---

### Task 4: Qt6 Runtime Widget Translator, Live Language Menu & End-to-End UI Screenshot Verification

**Files:**
- Create: `l10n\src\qt_bridge.h`
- Create: `l10n\src\qt_bridge.c`
- Modify: `l10n\src\proxy_main.c`
- Modify: `l10n\build.ps1`
- Create: `l10n\deploy.ps1`
- Create: `l10n\assets\uninstall_zh_CN.bat`
- Test: `l10n\tests\test_live_ui.ps1`

**Interfaces:**
- Consumes: `iat_patch_module` (`iat_hook.h`), `l10n_dict_load_file` / `l10n_translate` / `l10n_set_mode` (`dict.h`)
- Produces:
  - `void qt_bridge_install_iat_hooks(HMODULE exeModule)` in `qt_bridge.h`
  - Deployed `Qt6Test.dll`, `zh_CN.json`, and `uninstall_zh_CN.bat` inside `CompositorWindows-1.6.4\CompositorWindows\`

- [ ] **Step 1: Write the failing end-to-end live UI test `l10n\tests\test_live_ui.ps1`**

`test_live_ui.ps1` deploys the built plugin + `zh_CN.json` + `zh_CN.settings.json`, runs `Compositor.exe --ui-test --evidence <evidence_dir>` in `bilingual` mode (with `QT_QPA_PLATFORM` unset or native desktop so screenshots render real UI) AND in `zh_only` / `en_only` modes, asserting:
1. `Compositor.exe --ui-test` exits with code `0` and produces no `failure.txt` (proving `&Layer` menu actions and every native UI exercise in `MainWindow::exerciseNativeUi` still work!).
2. Evidence PNG screenshots are generated in `<evidence_dir>` and non-empty.
3. Plugin log / status trace confirms `zh_CN.json` loaded, `界面语言 (Language)` menu injected into `Help` menu, and > 50 live widgets/actions translated without error.

- [ ] **Step 2: Run `test_live_ui.ps1` to verify it fails**

Run: `powershell -ExecutionPolicy Bypass -File l10n\tests\test_live_ui.ps1`
Expected: FAIL (no translation log / `qt_bridge` not yet wired).

- [ ] **Step 3: Implement `qt_bridge.h/.c`, update `proxy_main.c` & `build.ps1`, and create `deploy.ps1` + `uninstall_zh_CN.bat`**

1. **Dynamic Qt 6.8.3 symbol resolution** (`GetProcAddress` on `Qt6Core.dll`, `Qt6Gui.dll`, `Qt6Widgets.dll`):
   - `QString`: `?fromUtf8@QString@@SA?AV1@PEBD_J@Z`, `?toUtf8@QString@@QEGBA?AVQByteArray@@XZ`, `??1QString@@QEAA@XZ`
   - `QByteArray`: `?constData@QByteArray@@QEBAPEBDXZ`, `?size@QByteArray@@QEBA_JXZ`, `??1QByteArray@@QEAA@XZ`
   - `QObject`: `?inherits@QObject@@QEBA_NPEBD@Z`, `?children@QObject@@QEBAAEBV?$QList@PEAVQObject@@@@XZ`
   - `QApplication`: `?topLevelWidgets@QApplication@@SA?AV?$QList@PEAVQWidget@@@@XZ`
   - `QWidget`: `?actions@QWidget@@QEBA?AV?$QList@PEAVQAction@@@@XZ`, `?windowTitle@QWidget@@QEBA?AVQString@@XZ`, `?setWindowTitle@QWidget@@QEAAXAEBVQString@@@Z`, `?toolTip@QWidget@@QEBA?AVQString@@XZ`, `?setToolTip@QWidget@@QEAAXAEBVQString@@@Z`
   - `QAction`: `?text@QAction@@QEBA?AVQString@@XZ`, `?setText@QAction@@QEAAXAEBVQString@@@Z`, `?toolTip@QAction@@QEBA?AVQString@@XZ`, `?setToolTip@QAction@@QEAAXAEBVQString@@@Z`, `?menu@QAction@@QEBAPEAVQMenu@@XZ` (verify exact export in `Qt6Widgets.dll` or `Qt6Gui.dll`), `?setCheckable@QAction@@QEAAX_N@Z`, `?isChecked@QAction@@QEBA_NXZ`, `?setChecked@QAction@@QEAAX_N@Z`
   - `QMenu` / `QMainWindow`: `?menuBar@QMainWindow@@QEBAPEAVQMenuBar@@XZ`, `?title@QMenu@@QEBA?AVQString@@XZ`, `?setTitle@QMenu@@QEAAXAEBVQString@@@Z`, `?addMenu@QMenu@@QEAAPEAV1@AEBVQString@@@Z`, `?addSeparator@QMenu@@QEAAPEAVQAction@@XZ`, `?addAction@QWidget@@QEAAPEAVQAction@@AEBVQString@@@Z`
   - Controls: `QLabel` (`text`/`setText`), `QAbstractButton` (`text`/`setText` — using `L10N_STYLE_COMPACT` when button width < 140px or parent is toolbar/dialog button box), `QComboBox` (`count`/`itemText`/`setItemText` — wrapping updates in `QObject::blockSignals(true/false)` `?blockSignals@QObject@@QEAA_N_N@Z` so `setItemText` never fires spurious `currentTextChanged`!), `QTabWidget` (`count`/`tabText`/`setTabText`), `QGroupBox` (`title`/`setTitle`), `QLineEdit` (`placeholderText`/`setPlaceholderText` — skipping `QSpinBox`/`QDoubleSpinBox` internal line edits!).
2. **Original-text cache (`ObjTextRecord` hash map keyed by `(void* ptr, int subIndex, int slotKind)`)**:
   - Stores `orig_en` and `last_rendered`.
   - On scan: read `cur`. If `cur == last_rendered` and mode hasn't changed, skip immediately (idempotent!). If `cur != last_rendered` and `cur != orig_en`, update `orig_en = cur` (handles recycled widget pointers and dynamic host updates). Render `orig_en` for active `L10nMode`, store `last_rendered`, and call setter only if `rendered != cur`.
3. **IAT Hooks**:
   - `?exec@QApplication@@SAHXZ`: Load `<exeDir>\zh_CN.json` and `<exeDir>\zh_CN.settings.json`, inject `界面语言 (Language)` submenu (`中英双语对照`, `纯简体中文`, `原版英文 (English)`) into `QMainWindow`'s Help menu, perform full initial translation pass, start GUI-thread `SetTimer(NULL, 0, 200, GuiTimerProc)`, then invoke original `QApplication::exec()`.
   - `?exec@QDialog@@UEAAHXZ` and `?exec@QMenu@@QEAAPEAVQAction@@AEBVQPoint@@PEAV2@@Z`: Translate target dialog/menu tree immediately before calling original `exec`, so popups appear already localized on their very first frame without a 200ms flash.
   - `?drawText@QPainter@@QEAAXAEBVQRect@@HAEBVQString@@PEAV2@@Z`: Translate custom-painted empty-state/command-palette static strings on the fly before forwarding to original `QPainter::drawText`.
4. **Mode Switch Polling & Settings Persistence**:
   - In `GuiTimerProc`, inspect `isChecked` on the 3 language menu `QAction*` items; when user clicks a different mode, uncheck the other two, call `l10n_set_mode(newMode)`, persist `{"mode":"bilingual"|"zh_only"|"en_only"}` to `zh_CN.settings.json`, and force-reapply across all top-level widgets.
5. **`uninstall_zh_CN.bat`**: Restores `Qt6Test_orig.dll` -> `Qt6Test.dll` and removes `zh_CN.settings.json` if the user wants to revert to stock English.

- [ ] **Step 4: Build, deploy, run `test_live_ui.ps1`, and inspect generated screenshots**

Run:
`powershell -ExecutionPolicy Bypass -File l10n\build.ps1`
`powershell -ExecutionPolicy Bypass -File l10n\deploy.ps1`
`powershell -ExecutionPolicy Bypass -File l10n\tests\test_live_ui.ps1`
Then inspect the generated PNG screenshots in `l10n\build\evidence\` with `read_file` to visually verify Chinese + English bilingual labels, Photoshop terminology, and clean widget layout without clipping.
Expected: Exit code 0, zero errors in `failure.txt`, and crisp bilingual UI verified in screenshots.
