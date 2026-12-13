# CompositorWindows v1.6.4 简体中文 / 中英双语汉化补丁（Photoshop 官方术语对齐版）

专为 [CompositorWindows v1.6.4](https://github.com/Cengokill/CompositorWindows)（[Robbie Tilton 开源图像编辑器 Compositor](https://github.com/robbietilton/Compositor) 的 Windows 11 移植版）打造的外挂式无损汉化插件与外置双语词典。

- **PS 官方术语严格对齐**：涵盖全部 27+ 种混合模式（正片叠底、滤色、叠加、柔光、线性减淡等）、蒙版、剪贴蒙版、调整图层、Camera Raw 滤镜、液化、修补与工具栏共 **1,427 条** 界面词条。
- **中英双语同屏对照（防教程脱节）**：菜单项、混合模式、滤镜名称默认显示 `PS中文 (English)`，窄按钮与滑块标签显示清爽中文并在**鼠标悬停时显示 `中文 — English` 对照提示**，看国外英文教程也能一眼对上号。
- **三档语言实时热切换**：顶部 **`帮助(H)` → `界面语言 (Language)`** 内置 **中英双语对照 / 纯简体中文 / 原版英文 (English)** 三档一键切换，无需重启并自动记忆偏好。
- **100% 无损外挂**：不修改原版 `Compositor.exe` 一分一毫，词典 `zh_CN.json` 纯文本外置可自由微调，附带 `uninstall_zh_CN.bat` 一键还原英文原版。

---

## 界面实机预览

![主界面中英双语预览](docs/images/main-bilingual.png)

| 滤镜菜单（PS 双语对照） | 调色面板（紧凑防截断） | 命令面板（`Ctrl+Shift+P`） |
| :---: | :---: | :---: |
| ![滤镜菜单](docs/images/menu-filters-bilingual.png) | ![色相饱和度](docs/images/panel-Hue-Saturation.png) | ![命令面板](docs/images/command-palette-bilingual.png) |

---

## 快速安装方法（普通用户免编译，30 秒搞定）

1. 先下载并解压原版 **[CompositorWindows v1.6.4](https://github.com/Cengokill/CompositorWindows/releases/tag/v1.6.4)**（便携版或安装版均可，找到 `Compositor.exe` 所在文件夹）。
2. 下载本仓库 [`release/CompositorWindows-1.6.4-zh_CN-patch.zip`](release/CompositorWindows-1.6.4-zh_CN-patch.zip) 并解压。
3. **重要第一步**：在你的 `Compositor.exe` 所在目录中，找到原有的 **`Qt6Test.dll`**（约 373 KB），将它**重命名为 `Qt6Test_orig.dll`**（作为原版转发与备份）。
4. 将汉化补丁包里的 3 个文件复制到 `Compositor.exe` 同一目录下：
   - `Qt6Test.dll`（汉化引导插件）
   - `zh_CN.json`（1,427 条 PS 双语词典）
   - `uninstall_zh_CN.bat`（一键卸载还原脚本）
5. 双击运行 **`Compositor.exe`** 即可！
   - 切换显示模式：点击顶部菜单 **`帮助(H)` → `界面语言 (Language)`**。
   - 卸载还原英文原版：关闭软件后双击 **`uninstall_zh_CN.bat`** 即可无损恢复。

---

## 从源码构建与自动化测试（开发者）

本项目无需安装 10 GB 的 Visual Studio 或 Qt6 SDK，`l10n/tools/setup_zig.ps1` 会自动拉取免安装便携版 Zig 编译器至本地 `.toolchain/` 目录完成构建：

```powershell
# 1. 编译 Qt6Test.dll 汉化插件
powershell -ExecutionPolicy Bypass -File .\l10n\build.ps1

# 2. 自动备份原版 DLL 并部署到目标目录
powershell -ExecutionPolicy Bypass -File .\l10n\deploy.ps1 -AppDir "你的Compositor.exe所在目录"

# 3. 运行单元测试、词条覆盖率与实机 UI 回归测试
powershell -ExecutionPolicy Bypass -File .\l10n\tests\test_proxy_forwarding.ps1
.\l10n\build\test_dict.exe
powershell -ExecutionPolicy Bypass -File .\l10n\tests\test_dict_coverage.ps1
powershell -ExecutionPolicy Bypass -File .\l10n\tests\test_live_ui.ps1
```

---

## 致谢与开源协议（Credits & License）

- 原版 macOS **Compositor** 作者：[Robbie Tilton](https://github.com/robbietilton/Compositor)
- Windows 11 移植版 **CompositorWindows** 维护者：[@Cengokill](https://github.com/Cengokill/CompositorWindows) 与 [@IAmTheBlurr](https://github.com/IAmTheBlurr/CompositorWindows)
- 本汉化插件代码与词典采用 [MIT License](LICENSE) 开源发布。
