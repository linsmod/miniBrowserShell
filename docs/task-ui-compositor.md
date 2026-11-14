# 任务：UI 层组件化 / 多后端绘制基础（task-ui-compositor）

> 自包含任务文档。会话中断或上下文丢失后，从这里恢复。
> 设计讨论的事实依据全部来自 `browsershell/src/`（2026-11-14 核对）。

## 目标

把浏览器外壳的 UI 从“Win32 窗口 + GDI+ 立即模式”改造成：

1. **组件化**：主题 token、布局、绘制、命中、动效状态分层，组件之间不共享全局。
2. **平台无关**：`ui/` 里不出现 HDC、GDI+ 句柄、HWND；平台能力通过回调和能力位提供。
3. **多后端**：先 GDI+，之后可以用同一个绘制模型接 SDL/OpenGL；引擎侧已确认会支持非 HWND 模式（自家人）。
4. **可测**：几何/命中/动画用显示列表和纯逻辑断言，headless 跑，不碰桌面。

## 已确认的决策

- **不新开仓库**。同仓独立目录 + 硬包含墙（`ui/` 只许标准头）+ 一个 demo 宿主。等浏览器完全跑在上面再抽。
- **多 surface 模型**：逻辑窗口（MODAL / POPUP / PANEL / HUD）拥有自己的组件树、ring、动画状态；一个 `UiFocusManager` 管 activation 栈、每个 surface 的焦点记忆、restore token。
- **ring 是每个 surface 一个，且是图不是数组**（menu 是层次、tab search 是两级、chrome/find 是线性）。
- **快捷键三类分开**：命令加速器（表驱动，精确匹配 mods，先于焦点控件）、导航键（ring）、文本/编辑键（控件）。
- **绘制先变成显示列表**，后端只是执行器；clip/transform/opacity 必须一开始就有。
- **合成后端**：页面是普通图层（`native_child` / `shared_texture` 两种呈现，只有合成器分支）；overlay 不再需要独立窗口。
- **像素格式统一预乘 alpha**；布局用 DIP，描边在 paint 时吸附设备像素；**场景快照不可变**（为以后渲染线程留口）。

## 分阶段计划

| 阶段 | 内容 | 状态 |
|---|---|---|
| B0.1 | 绘制接口去 GDI+：`UiPainter` 不透明、`UiFont` 不透明、三处 overlay 绘制入口收 `UiPainter*`、clip API | 完成（2026-11-14） |
| B0.2 | 显示列表：`UiPainter` 变成命令缓冲，GDI+ 执行器独立成 `ui_paint_gdiplus.c` | 未开始 |
| B0.3 | record 后端：命令序列可断言，几何测试迁过去 | 未开始 |
| B1 | 组件拆分（tabstrip / toolbar / findbar / statusbar / windowctrl） | 未开始 |
| B2 | `UiTextEdit`：offscreen 可编辑模式，替换原生 EDIT | 未开始 |
| B3 | 输入路由收归 UI 层（surface hit-test），Win32 后端压平事件 | 未开始 |
| B4 | surface + FocusManager + ring（纯逻辑，headless 可测） | 未开始 |
| B5 | 加速器表 + 键事件管线 | 未开始 |
| B6 | 动效：`UiAnim` + 单时钟，接到 ring/surface | 未开始 |
| B7 | 合成器最小闭环（页面纹理 + chrome 列表 + 一个 overlay 层） | 未开始 |
| B8 | 第二后端（SDL/GL）只是换执行器 | 未开始 |

## 当前阶段 B0.1 的范围与验收

改什么：

- 新增 `src/ui_paint.h`：`UiRect` / `UiAlign` / `UiIcon` / `UI_ARGB` 从 `ui_theme.h` 移过来；`UiPainter`、`UiFont`、`UiFontFamily`、`UiStringFormat` 变成不透明类型；绘制函数与 clip API 在这里。
- 新增 `src/ui_paint_gdiplus.h`：后端工厂 `uiPaintBeginHdc` / `uiPaintBeginGraphics` / `uiPaintEnd`，只给平台代码用。
- `ui_theme.h`：不再 include `gdiplus_c.h`，字体字段变 `UiFont*`。
- `ui_chrome.h/.c`：`uiChromePaint` / `uiChromePaintFindOverlay` / `uiChromePaintStatusOverlay` 收 `UiPainter*`，不再收 HDC。
- `ui_widgets.c` / `ui_tabsearch.c`：不再直接访问 `painter->g`，改用 `uiPainterClipRect` / `uiPainterClipReset`。
- `ui_menu_host.c` / `ui_inspect.c` / `main.c`：用工厂创建 painter（堆上），调用点加一层薄包装。

验收：

- `cmake --build build-msvc --config Release` 通过，输出 `build-msvc\Release\minishell.exe`。
- `tools/` 下 headless 检查全绿（至少 `--ui-shot` 相关的 ui 断言、`tab-close-slide-check`、`window-frame-check`、`settings-check`）。
- 像素/几何零差异（本次只动接口，不动绘制结果）。
- 提交后再更新本文件的进度表。

## 已完成：B0.1（2026-11-14）

改动文件：`src/ui_paint.h`（新）、`src/ui_paint_gdiplus.h`（新）、`ui_theme.h/.c`、
`ui_chrome.h/.c`、`ui_widgets.c`、`ui_menu.c`、`ui_menu_host.c`、`ui_tabsearch.c`、
`ui_inspect.c`、`ui_favicon.c`、`main.c`。

结果：

- `ui_theme.h` 不再 include `gdiplus_c.h`；`UiPainter` / `UiFont` / `UiFontFamily` /
  `UiStringFormat` / `UiImage` 都是不透明类型，实现只在 `ui_theme.c`。
- 组件头文件里已经没有 HDC / GpFont / GDI+ 句柄：`uiChromePaint*` 收 `UiPainter*`。
- `painter->g` 的两处裁剪（tab strip、tab search）改成 `uiPainterClipRect/Reset`；
  favicon 绘制改成 `uiPaintImage`。
- `main.c` 新增 `paintChromeToDc` / `paintFindOverlayToDc` / `paintStatusOverlayToDc`
  三个薄包装，HDC 只出现在平台文件里。

验证（2026-11-14，Release）：

- `cmake --build build-msvc --config Release` 通过，输出 `build-msvc\Release\minishell.exe`。
- `minishell.exe --ui-shot`：light 107 项、dark 107 项、`--ui-menu` 134 项，全部 `fails=0`。
- `tools/tab-close-slide-check.ps1` PASS；`tools/favicon-check.ps1` PASS（PNG/ICO 都画出 196 像素）；
  `tools/tabsearch-check.ps1` PASS；`tools/window-frame-check.ps1` PASS；
  `tools/settings-check.ps1` PASS；`tools/inspect-check.ps1` PASS；`tools/newtab-check.ps1` PASS。
- 未跑：`zoom-check`、`navguard-check`、`startup-check` 等与绘制接口无关的用例。

## 恢复指引

- 构建：`browsershell/build.bat` 或
  `Get-Process minishell -ErrorAction SilentlyContinue | Stop-Process -Force; cmake --build build-msvc --config Release`（工作目录 `browsershell/`）。
- 只允许 `browsershell/build-msvc`，不要新建构建目录。
- 测试纪律见 `browsershell/AGENTS.md`：只跑 headless probe，不碰桌面。
- **`minishell.exe` 是 GUI 子系统程序**：直接 `.\minishell.exe --ui-shot ...` 时 PowerShell 不会等它，
  `$LASTEXITCODE` 是空的、输出可能只看到一部分。要判退出码必须用
  `Start-Process -Wait -PassThru -RedirectStandardOutput ...`。
- 退出时 stderr 上的 `#00 exe+0x...` 是 `shellExitTrace()`（atexit 诊断），**不是崩溃**；
  崩溃会先打 `[crash]` / `[crash-firstchance]`，且退出码非 0。
- 下一步从“分阶段计划”里状态为“进行中/未开始”的第一项继续。

## 已知限制（本阶段）

- `ui_theme.h` 仍暴露 `HBRUSH` / `HFONT` / `COLORREF`：那是原生 EDIT 的颜色和字体，等 `UiTextEdit` 落地后消失。
- `uiTextW` 仍用 `wchar_t`：`ui_widgets.c` 的“首字母”应改成码点输入，属后面的 P0 项。
- 显示列表还没做，所以 `UiPainter` 仍然是立即模式；后端能力位（transform / opacity）在 B0.2 一起加。
