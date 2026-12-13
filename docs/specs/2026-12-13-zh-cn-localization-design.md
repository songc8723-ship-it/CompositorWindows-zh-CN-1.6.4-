# CompositorWindows v1.6.4 中英双语汉化插件设计文档（PS 术语对齐版）

## 1. 背景与目标（Intent & Why）

`CompositorWindows v1.6.4`（`Cengokill/CompositorWindows`）是开源图像编辑器 Compositor 的 Windows 11 x64 移植版。软件全部界面文本（分布在 141 个 C++ UI 源码文件中）均为硬编码英文字符串，未接入 Qt `tr()` / `QTranslator` 国际化框架；同时用户机器未安装 Visual Studio 2022 与 Qt 6.8.3 编译环境（约 10 GB）。

用户将本软件作为 **Adobe Photoshop 的轻量平替** 使用，核心需求是：
1. **术语严格对齐国行 Adobe Photoshop 官方简体中文**（如“正片叠底”“滤色”“剪贴蒙版”“液化”“污点修复画笔”等），降低上手心智负担。
2. **保留英文原词对照**，避免在观看国外英文教程时因意译差异找不到对应的菜单、混合模式或滤镜。
3. **零破坏、免装庞大开发环境**，在不改动原版 `Compositor.exe` 的前提下完成外挂式无损汉化。

---

## 2. 目标、非目标与反目标（Goals, Non-Goals & Anti-Goals）

### Goals（必须达成）
- **覆盖核心工作流全部界面文本**：顶部菜单栏与下拉菜单、左侧工具栏悬停提示、顶部工具选项栏、右侧图层面板（含全部 24+ 种混合模式、图层效果、调整图层）、新建画布/欢迎页、常用调整与滤镜弹窗（色阶、曲线、色相/饱和度、Camera Raw、液化、去背景等）、状态栏与设置/快捷键弹窗。
- **自适应双语排版（宽处双语、窄处防挤压）**：
  - 宽控件（下拉菜单项、混合模式下拉项、滤镜/调整名称、弹窗标题、工具栏 Tooltip）采用 **`PS中文 (English)`** 同屏对照（例如：`正片叠底 (Multiply)`、`高斯模糊 (Gaussian Blur)…`）。
  - 窄控件（顶部一级菜单栏、紧凑按钮如“确定/取消/应用”、窄属性滑块标签如“不透明度”）在双语模式下显示**精简中文**，同时自动将英文原词注入或追加到该控件的 **鼠标悬停提示（Tooltip）** 中，防止界面布局被撑爆或截断。
- **内置三档语言实时切换**：在顶部“帮助 (Help)”菜单注入 **“界面语言 (Language)”** 子菜单，支持无需重启实时切换：
  1. `中英双语对照`（默认）
  2. `纯简体中文`
  3. `原版英文 (English)`
  并将用户选择的模式持久化保存至本地配置文件。
- **外置可编辑词典**：所有词条存放在程序同目录的 UTF-8 `zh_CN.json` 中，用户可随时用文本编辑器微调译名。

### Non-Goals（不在本次范围内）
- 不翻译用户工程文件（`.comp/manifest.json`）的内部字段名、图层默认内部序列化枚举值、日志输出（`AppLogging`）及命令行调试参数（如 `--render-project`）。
- 不重编译 `Compositor.exe` 主程序或任何第三方图像编解码库（`heif.dll`、`onnxruntime.dll`、`Qt6Widgets.dll` 等）。
- 不强求翻译长篇 Markdown 离线文档（`RELEASE-NOTES.md` / `KNOWN-ISSUES.md`）或开源许可证文本；“What's New”更新日志正文可保持英文原文，仅汉化弹窗外壳与按钮。

### Anti-Goals（绝对避免的失败情形）
- **严禁破坏主程序功能逻辑**：源码排查发现 `MainWindow` 初始化阶段存在 `if (a->text() == "&Layer")` 查找菜单的代码（`LayerActions.cpp:201`、`TransformActions.cpp:252`）。汉化必须在 `MainWindow` 构造完成、进入事件循环时执行，绝不能导致“图层”菜单漏项或下拉框/复选框失效。
- **严禁撑爆紧凑面板导致按钮不可点或滑块消失**：短按钮和窄表单标签不得硬塞冗长双语文本。
- **严禁污染用户系统环境**：不安装大型全局 IDE/SDK，仅使用项目目录内的便携式轻量 C/C++ 编译器构建插件 DLL。

---

## 3. 约束条件（Constraints）

- **操作系统与架构**：Windows 11 Home x64（`AMD64`），目标程序 `Compositor.exe` 为 MSVC x64 编译（PE Machine `0x8664`），链接同目录 `Qt6Core.dll` / `Qt6Gui.dll` / `Qt6Widgets.dll` / `Qt6Test.dll`（版本均为 Qt 6.8.3）。
- **无预装 C++ 工具链**：机器无 Visual Studio / CMake / MinGW；仅允许下载免安装的便携式 x64 编译器（如便携版 `w64devkit` 或 `zig` / `llvm-mingw`）至工作区临时构建目录。
- **文件位置**：所有源码、构建脚本与产物均置于 `<repo-root>` 下，同时保留 `Qt6Test_orig.dll` 备份以便随时一键还原原版。

---

## 4. 方案对比与用户决策（Approaches）

| 方案 | 做法 | 优缺点权衡 | 结论 |
| --- | --- | --- | --- |
| **方案 A：外挂式 Qt 运行时汉化插件（Proxy DLL）+ 外置双语 JSON 词典** | 将原 `Qt6Test.dll` 备份为 `Qt6Test_orig.dll`，编写轻量代理 `Qt6Test.dll` 转发原导出符号，通过挂钩 `Compositor.exe` 导入表（IAT）在进入 Qt 事件循环及弹窗/菜单显示时动态遍历 Qt 对象树，结合外置 `zh_CN.json` 实现双语/纯中/纯英渲染与实时切换。 | **优点**：不改 `Compositor.exe`、无需 10 GB 编译环境、支持三档语言实时热切换、词典外置易维护。<br>**缺点**：少量使用 `QPainter::drawText` 自绘的文本需额外挂钩绘制接口。 | **用户已选定** |
| **方案 B：部署完整 VS2022 + Qt 6.8.3 环境修改源码重编译** | 下载约 8~10 GB 工具链与依赖，修改 141 个 C++ UI 源码文件并重新编译打包。 | **优点**：可直接改源码字面量。<br>**缺点**：下载编译极重、耗时久，软件每次升级均需重新合并编译。 | 已排除 |
| **方案 C：直接二进制修补 `Compositor.exe` 的 `.rdata` 字符串** | 在二进制文件内原地替换英文字符串。 | **缺点**：“中文 (English)”UTF-8 字节长度普遍长于原英文，原地替换会造成缓冲区溢出或截断，技术上不可行。 | 已排除 |

### 用户已确认的设计决策
1. 采用 **方案 A（外挂式 Proxy DLL + 外置 JSON 词典）**。
2. 译名严格对齐 **Adobe Photoshop 官方简体中文术语**。
3. 界面呈现采用 **“宽处同屏双语（`中文 (English)`）、窄处纯中文+悬停显示英文、顶部帮助菜单内置双语/纯中文/纯英文三档切换”**。

---

## 5. 技术架构与实现细节（Builder Specification — 工程实现决策）

以下具体实现细节由开发者（Builder）根据对 `Compositor.exe` 导入表与 `CompositorWindows-source.zip` 的静态分析确定：

### 5.1 Proxy DLL 注入与原符号无损转发
- `Compositor.exe` 仅从 `Qt6Test.dll` 导入 4 个符号：
  - 函数：`?defaultMouseDelay@QTest@@YAHXZ`、`?qWait@QTest@@YAXH@Z`
  - 数据变量（DATA）：`?qtestMouseButtons@QTestPrivate@@3V?$QFlags@W4MouseButton@Qt@@@@A`、`?lastMouseTimestamp@QTest@@3HA`
- **实现方式（Builder 决策）**：将原 `Qt6Test.dll` 重命名为 `Qt6Test_orig.dll`。新编译的 `Qt6Test.dll` 使用 PE 导出转发表（`.def` Export Forwarding，针对数据符号标注 `DATA`），由 Windows PE 加载器在底层将这 4 个符号直接解析至 `Qt6Test_orig.dll` 的真实内存地址，确保即使运行 `--ui-test` 自动化测试也 100% 兼容。

### 5.2 运行时拦截时机与 Qt 控件树翻译引擎
- **安全初始化时机（避开构造期 `"&Layer"` 检查）**：
  - 在 `DllMain(DLL_PROCESS_ATTACH)` 中，仅修改 `Compositor.exe` 模块内存中的 IAT（导入地址表），绝不在 `DllMain` 加载锁内调用任何 Qt 函数。
  - 挂钩 `Compositor.exe` IAT 中的 `?exec@QApplication@@SAHXZ`：当 `main()` 完成 `MainWindow` 及其全部菜单（包括 `setupLayerActions()` 与 `TransformActions`）的构造、准备启动主事件循环时，触发汉化引擎初始化。
- **动态弹窗、右键菜单与新建控件覆盖**：
  - 同时挂钩 `Compositor.exe` IAT 中的 `?exec@QDialog@@UEAAHXZ`（覆盖所有模态滤镜/调整/设置对话框）与 `?exec@QMenu@@QEAAPEAVQAction@@AEBVQPoint@@PEAV2@@Z`（覆盖所有右键菜单、工具栏弹出菜单），并在主线程挂载一个轻量级 `QTimer`（例如每 250ms 增量扫描一次新出现或状态刷新的顶层窗口及子控件，仅对文本发生变化的控件做 O(1) 哈希表查询更新，CPU 开销趋近于 0）。
  - 针对 5 个使用 `QPainter::drawText` 自绘界面提示文字的地方（如图层面板空状态提示、命令面板分类名等），挂钩 `Compositor.exe` IAT 中的 `QPainter::drawText` 重载，对命中词典的静态界面短语按当前语言模式替换后绘制。
- **Qt 6.8.3 ABI 交互方式（Builder 决策）**：
  - 插件 DLL 通过 `GetModuleHandleW(L"Qt6Core.dll")` / `Qt6Gui.dll` / `Qt6Widgets.dll` 与 `GetProcAddress` 动态获取所需方法指针（按 MSVC x64 修饰名调用）。
  - Qt 6 `QString` 在 x64 下为标准 24 字节结构 `{ void* d; char16_t* ptr; qsizetype size; }`，可直接通过 `QString::fromUtf8` 与 `QString::toUtf8` 的导出函数安全构造与读取，无需重新编译完整 Qt 头文件依赖。

### 5.3 原文缓存与三档语言无损热切换
- 每个被翻译的控件或 `QAction` 均通过内存注册表（或 `QObject::setProperty("_comp_en", ...)`）记录其**原始英文文本**与**原始英文 Tooltip**。
- 当程序动态更新状态文本（例如缩放比例 `"100%"`、图层名或带数值的动态文本 `"Feather (12 px)"`）时：
  - 若当前控件文本既不等于上次写入的译文，也不等于已记录的原文，说明主程序主动刷新了文本，此时更新记录的原文并重新翻译。
  - 支持固定词条精确匹配 + 常见前后缀/模板正则匹配（如快捷键后缀、`&` 助记符剥离与保留、末尾省略号 `...` / `…` 归一化、动态数值如 `"%d layers selected"`）。
- **三档渲染规则**：
  - `bilingual`（默认）：
    - `style = "full"` 的词条（下拉菜单项、混合模式、滤镜名、弹窗标题、长提示）显示为 `"中文 (English)"`（保留原有的 `…` 和快捷键助记符）。
    - `style = "compact"` 的词条（顶部一级菜单栏、按钮、窄表单标签、工具栏短选项）显示为 `"中文"`，并将 Tooltip 自动设为 `"中文 — English"`（若原本已有详细英文 Tooltip，则翻译 Tooltip 并附带原英文）。
  - `zh_only`：所有词条均显示纯中文 `"中文"`，Tooltip 显示中文说明。
  - `en_only`：恢复全部已缓存的原始英文文本与原始 Tooltip。
- **菜单注入与持久化**：
  - 在 `MainWindow` 的“帮助 (`&Help`)”菜单底部添加分隔线与 `界面语言 (Language)` 子菜单，包含三个单选互斥项，点击后立即全局重刷所有打开的窗口控件，并将当前模式写入程序同目录的 `zh_CN.settings.json`（若无写权限则回退至 `%APPDATA%/Compositor Windows/zh_CN.settings.json`）。

### 5.4 外置词典构建流程（`zh_CN.json`）
- 编写自动化提取脚本扫描 `sources/CompositorWindows-source.zip` 中全部 141 个 `src/ui/*` 及相关源码文件，提取所有菜单、工具、混合模式、图层效果、调整、滤镜、对话框标签与提示词条。
- `zh_CN.json` 结构清晰直观：
  ```json
  {
    "meta": {
      "version": "1.6.4-zh.1",
      "default_mode": "bilingual"
    },
    "entries": {
      "Multiply": { "zh": "正片叠底", "mode": "full" },
      "Screen": { "zh": "滤色", "mode": "full" },
      "Clipping Mask": { "zh": "剪贴蒙版", "mode": "full" },
      "Gaussian Blur…": { "zh": "高斯模糊…", "en_label": "Gaussian Blur", "mode": "full" },
      "Opacity": { "zh": "不透明度", "mode": "compact" },
      "Apply": { "zh": "应用", "mode": "compact" }
    },
    "patterns": [
      { "match": "^(\\d+) px$", "zh": "$1 像素", "bilingual": "$1 px" }
    ]
  }
  ```
- 所有专业图像编辑术语严格对照国行 **Adobe Photoshop 2025/2026 官方简体中文界面**（例如 24 种混合模式：正常、溶解、变暗、正片叠底、颜色加深、线性加深、深色、变亮、滤色、颜色减淡、线性减淡(添加)、浅色、叠加、柔光、强光、亮光、线性光、点光、实色混合、差值、排除、减去、划分、色相、饱和度、颜色、明度）。

### 5.5 验证与卸载方案
- **自动化实测验证**：调用程序内置的 `Compositor.exe --ui-test --evidence <dir>` 自动打开主窗口与文档并导出原生界面截图，人工+视觉检查主界面、菜单、图层面板混合模式、工具栏及对话框是否存在漏翻、乱码、文字截断或功能异常。
- **一键卸载还原**：提供 `uninstall_zh_CN.bat`（或将 `Qt6Test_orig.dll` 改回 `Qt6Test.dll`），即可瞬间 100% 恢复英文原版。
