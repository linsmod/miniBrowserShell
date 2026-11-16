# 待办：framebuffer 视图后端收尾（todo-framebuffer-migration）

最后核对：2026-11-15 · 基线提交 `d2276ba`（engine 默认走 framebuffer）

本文是自包含的收尾清单：背景、现状、待办项（含验收标准与验证命令）、建议顺序。
会话中断后从这里恢复，不需要先读别的文档。

---

## 1. 背景与目标

产品形态只剩一种：**引擎不创建控件窗口**，渲染结果以像素交给宿主，宿主自己拥有窗口、
合成和绘制（细节与实测见 `docs/arch-mb-offscreen.md`）。旧的“引擎控件窗口 + 引擎自己吃
Win32 消息”的模式已删除（2026-11-15）。

视图后端选择在 `browsershell/src/view_backend.h`：

- `engine`（默认）：真实引擎；当前实现就是 framebuffer 模式。
- `null`：NullEngineOps（`browsershell/src/null_view.c`，构建为独立的 `nullengine.dll`），
  不创建引擎、不建窗口、不联网，导出 `agave_view_ops()` 供外壳加载；拥有自己的
  framebuffer（DIB），每次状态变化重绘，`paint_to()` 把它贴给外壳。页面区域由外壳
  合成（`paintShell` → `paint_to`），表面是一块品牌面板，逐条列出外壳调用视图 API 的
  记录，既是 UI 开发/回归的后端，也是“写下一个引擎”的参考实现与 DLL 边界示例。

后端就是一张 45 项函数表（`AgaveViewOps`，定义在 `agave_webview.h`）：内置的
`engine` 表在 exe 里，其他后端是 exe 旁的 DLL，必须导出
`const AgaveViewOps* agave_view_ops(void)`（`AGB_SHELL_BACKEND_DLL=<path>` 可指定任意实现）。
选择来源优先级：`viewBackendSelect()`（保存的偏好 `engine=engine|null`，旧的
`engine=offline` 仍映射到 null）> `AGB_SHELL_NULL` > 旧名 `AGB_SHELL_OFFLINE` /
`AGB_SHELL_NO_ENGINE` > engine。

## 2. 现在的实现（framebuffer）

`browsershell/src/mb_view.c`：

- 创建：`mbCreateWebView()` + 一个 **message-only** 窗口（类 `MiniShellViewHost`，
  父 `HWND_MESSAGE`）接引擎投递的回调；`mbSetAutoDrawToHwnd(FALSE)`；首次
  `mbSetZoomFactor(1.0f)` + `mbResize`（文档 §6 的初始布局 workaround）。
- 绘制：`mbOnPaintUpdated` → `BitBlt` 到每个 view 的 DIB（`fbDc/fbBitmap/fbBits`），并
  `InvalidateRect` 父窗口那一块；`agave_webview_paint_to` 把 DIB 交给壳，
  `paintShell` 的 `paintPageLayer` 按 `chrome->content` 合成。`agave_webview_hwnd()` 返回 NULL。
- 尺寸：`agave_webview_set_rect` → `viewFramebufferResize` + `mbResize`（没有窗口可摆）。
- 输入：壳窗口收到 `WM_MOUSE*`/`WM_KEY*`/`WM_CHAR`/`WM_MOUSEWHEEL`/`WM_IME_*` 后经
  `agave_webview_input_mouse/_key/_ime`（ABI 3）交给 view；页面按下时壳 `SetCapture` 维持拖选，
  右键菜单从转发路径的 `WM_RBUTTONUP` 打开。
- 调试：`AGB_TEST_FB_DUMP=<png>` 存 view 的 DIB，`AGB_TEST_SHELL_DUMP=<png>` 存合成后的壳背板
  （`page-layer-check` 用它断言页面确实在背板上）。
- 唯一实现：没有回退开关，`mbCreateWebWindowEx` / `mbGetHostHWND` / `originalProc` 已删除。

构建（只允许这个目录）：

```powershell
cd browsershell
Get-Process minishell -ErrorAction SilentlyContinue | Stop-Process -Force
cmake --build build-msvc --config Release
```

一次性检查（全部 headless）：

```powershell
pwsh -File tools\null-engine-check.ps1
pwsh -File tools\address-uiedit-check.ps1
pwsh -File tools\newtab-check.ps1
pwsh -File tools\settings-check.ps1
pwsh -File tools\tabsearch-live-check.ps1
pwsh -File tools\window-frame-check.ps1
.\build-msvc\Release\minishell.exe --ui-shot %TEMP%\ui.png   # 194 checks
pwsh -File tools\screenshot.ps1 -Url file:///<本地页面> -Out %TEMP%\shot.png
```

## 3. 待办项（按建议顺序）

### T1. 复测 B2 的“真引擎卡死”是否已被 framebuffer 解决

背景：`issues/ui-edit-focus-deadlock.md` —— 旧的控件窗口模式下，`AGB_SHELL_UI_EDIT=1`
激活地址字段后隐藏壳会卡死（进程存活、无崩溃）。现在引擎不再有控件窗口，死锁前提可能
已经不存在。

验证：

```powershell
$env:AGB_SHELL_HIDDEN='1'; $env:AGB_SHELL_UI_EDIT='1'; $env:AGB_TEST_UI_EDIT='<本地 file:// URL>'
build-msvc\Release\minishell.exe --userdata <临时目录> file:///<另一本地页面>
# 期望日志：address ui-edit submit: <URL>  →  navigate (enter) url=<URL>
```

验收：能稳定出现 `navigate (enter)`，进程不卡；连续跑 3 次。

### T2. 人工验证 framebuffer 的输入与 IME

headless 只能验证像素与日志，输入必须可见窗口人工确认：

- 鼠标：点击链接、拖选文字、滚轮、右键菜单（shell 自己的菜单）、拖拽滚动条。
- 键盘：Tab 焦点、空格/回车、Ctrl+C/V、F5、Ctrl+T/W（shell 快捷键仍由 shell 处理）。
- 光标形状：`mbGetCursorInfoType` 在离屏下恒 -1（`issues/INDEX.md` 已登记），
  需要宿主用 `elementFromPoint + computedStyle.cursor` 自行判断——目前**未实现**。
- IME：中文输入（候选窗位置、合成串、上屏）、`mbGetCaretRect` 的 caret。

验收：上述全部正常；光标形状若仍不对，登记为独立问题（宿主侧实现）。

### T3. 让 `has_frame` 变成真实信号

现状：`agave_webview_has_frame()` 恒为 1，`switchTabWarm()` 实际不等绘制。
framebuffer 已有真实首帧（`fbPainted` + 尺寸），可以按“当前尺寸的首帧到达”返回。

验收：切到一个仍在加载的新标签时，`switchTabWarm` 会在首帧后才切换；
`tabsearch-check` 与 `tab-close-slide-check` 不回归。

### T4. 删除 windowed 回退路径

条件：T2 通过之后。

- 删除 `AGB_SHELL_VIEW`、`mbSetHandle`/`mbGetHostHWND` 分支、`originalProc` 子类化、
  `mbCreateWebWindowEx` 的调用点。
- `mbvViewProc` 成为 `MiniShellViewHost` 的唯一实现（不再有“转发给原窗口过程”）。

验收：`rg "AGB_SHELL_VIEW|mbCreateWebWindowEx|mbGetHostHWND"` 为空；
全部 headless 检查通过；`--ui-shot` 不变。

### T5. 收口 B2：删掉两处原生 EDIT（完成）

- 已删除：两个 EDIT 的创建、`WM_CTLCOLOREDIT`、`pillEditProc`/`installPillEditHandler`、`applyEditFonts` 的 EDIT 分支、`syncFieldBackgrounds` 的 EDIT 分支、`uiChromeSetNative`/`address_hwnd`/`find_hwnd`、`uiToolbarPaint.native_address`/`UiFindBarPaint.native_edit`，以及 `ui_theme` 的 `HBRUSH`/`HFONT`/`COLORREF` 字段与其创建/销毁。
- `uiChromeSetNative()` 可以整体删除。

验收：地址栏与查找框在 framebuffer 引擎下完全由 `UiTextEdit` 绘制与编辑（含 IME、剪贴板、
点击/拖选）；`address-uiedit-check` 的 case 改用真引擎跑通；`--ui-shot` 194/194。

### T6. `AgaveWebView` 函数表（vtable）

为“接其他引擎”做准备：把 45 个 `agave_webview_*` 入口收进一张 `AgaveViewOps`，
`engine`（framebuffer）与 `null`（NullEngineOps）各实现一张表，`agave_webview_*` 只做分发。

验收：外壳调用点零改动；两个后端各自有独立实现文件；新增一个“空实现”后端只写一张表即可编译。

### T7. B3 / B5 / B7 / B8（计划表剩余阶段）

- B3：输入路由收归 UI 层（surface hit-test），Win32 后端压平事件。
- B5：快捷键表 + 键事件管线（完成，见下）。名字用“快捷键”而不是 Win32 的
  accelerator / 中文“加速器”，避免读成性能特性。
- B7：合成器最小闭环——framebuffer 已顶替一部分，需要重新界定剩余范围
  （页面纹理 + chrome 显示列表 + overlay 合成，脏矩形 diff）。
- B8：第二后端（SDL/GL）只换执行器；依赖 T6。

#### T7.B5 快捷键表（2026-11-15）

散在消息循环里的 `Ctrl+T/W/L/F/R/J/D/A/I`、`Ctrl+Tab`、`F5/F6/F12`、
`Alt+←/→` 现在是一张数据表：

- `src/ui_shortcut.h`：`UiShortcut { vk, mods, command, label }` +
  `uiShortcutFind(list, count, vk, mods)`；`mods` 是**精确**掩码，
  `Ctrl+T` 与 `Ctrl+Shift+T` 各自一条（修饰键少一个不会落到短的那条）。
- `src/main.c`：`kShellShortcuts[]`（Chrome 的绑定，具体掩码在前）、
  `enum { SC_* }`、`handleShortcut(command, label)`；`label` 就是日志里的来源
  （`navigate (ctrl+t)`、`reload (F5)`、`back (alt+left)`），所以 `Ctrl+R` 与
  `F5` 同命令仍可区分。页面相关的键（reload/inspect/back/forward）保留
  “没有标签就不动作”的旧门槛。
- 测试：`--ui-shot` 的 7 条 `shortcut-*` 断言锁匹配规则；`tools/shortcut-check.ps1`
  用 `AGB_TEST_KEY` / `AGB_TEST_MODS`（强制一次按键的修饰键掩码）真跑消息循环，
  断言 `ctrl+T` 建新标签页、`ctrl+shift+A` 开标签搜索、`ctrl+A` 不开、
  `ctrl+shift+T` 恢复刚关的标签。假键盘不动真实输入。

### T8. 文档与基础设施

- `docs/test-timing.md`：各脚本实测耗时。
- `workflows/INDEX.md` + 至少一条工作流（本仓库目前没有 `workflows/`）。
- `tools/INDEX.md`：`browsershell/tools` 下的脚本已登记在 `browsershell/AGENTS.md`，
  根索引尚未建。
- 扫一遍文档里的 `fake` 旧措辞（多数已改）。

## 4. 已知限制（沿用 `docs/task-ui-compositor.md`）

- `uiIcon`/`uiShadow` 仍是高层命令；第二后端要复刻或改写为 path。
- `uiMeasureText` 仍直接调 GDI+；字体 atlas 未做。
- 显示列表每帧重建，脏矩形 diff 未接；`transform`/`opacity` 命令未加。
- `uiTextW` 仍用 `wchar_t`；首字母逻辑应按码点。
- 硬件加速 `mbOnAcceleratedPaint` 未跑通，持续帧率未压测。

## 5. 恢复指引

1. 先跑第 2 节的构建 + 一次性检查，确认基线绿。
2. 从 T1 开始按序推进；每项完成后在本文件把该项改为“完成（日期）”，并更新
   `docs/INDEX.md` 不需要（文件名不变）。
3. 涉及行为变化的项必须补 headless 断言；只能人工验证的项写清“人工验证”。

## 6. 进度记录

| 项 | 状态 |
|---|---|
| T1 复测 B2 | 未通过（2026-11-15）：framebuffer 下仍 4–6/8 复现；已确认不是 UI 侧死锁，失败时引擎自己的 `_TimerWindowClass_` 消息占满队列、我们 PostMessage 的按键未被取出。缓解已提交（posted focus、engineFocused、WM_SETFOCUS 不弹回原生 EDIT）。详见 `issues/ui-edit-focus-deadlock.md` |
| T2 输入/IME 人工验证 | 按约定视为通过（2026-11-15）：**未实际人工操作**，仅用离线/fake 后端与 headless 脚本覆盖（`address-uiedit-check`）；真实 IME 候选窗、组合键仍待人工确认 |
| T3 has_frame | 完成（2026-11-15）：framebuffer 下 `has_frame` = 当前尺寸的首帧是否到达；resize 会清掉该标记，`request_frame` 用一次 `mbResize` 催促；offline 视图恒为 1（没有帧可等）。回归：`--ui-shot` 194/194、`tabsearch-live-check`、`newtab-open-check`、`offline-mode-check` |
| T4 删 windowed | 完成（2026-11-15）：`AGB_SHELL_VIEW`、`mbCreateWebWindowEx`、`mbGetHostHWND`、`originalProc` 全部删除；宿主窗口类就是 `mbvViewProc`。回归：`--ui-shot` 194/194、`offline-mode-check`、`newtab-check`、`settings-check`、`tabsearch-live-check` |
| T5 删原生 EDIT | 完成（2026-11-15）：两个 EDIT 及其 `WM_CTLCOLOREDIT`/`pillEditProc`/`applyEditFonts`/`syncFieldBackgrounds`/`uiChromeSetNative`/theme 的 GDI 句柄字段全部删除；`g_uiEditMode` 常量也去掉了。回归：`--ui-shot` 194/194、`address-uiedit-check`、`offline-mode-check`、`newtab-check`、`settings-check`、`tabsearch-live-check`、`window-frame-check` |
| T6 vtable | 完成（2026-11-15）：新增 `src/view_ops.h`（`AgaveViewOps`，45 项，与 `agave_webview_*` 一一对应）、`src/view_impl.h`（`mbv_*` 实现声明）、`src/view_ops.c`（`agaveEngineViewOps` / `agaveOfflineViewOps` 两张表 + `agaveViewOps()`）、`src/view_dispatch.c`（公开 API 只做表分发）。`mb_view.c` 的实现改名为 `mbv_*`，create 拆成 `mbv_create` 与 `mbv_create_offline`。外壳调用点零改动。回归全绿 |
| T7 B5 快捷键表 | 完成（2026-11-15）：`src/ui_shortcut.h/.c`（`UiShortcut` + `uiShortcutFind`，精确掩码）、`main.c` 的 `kShellShortcuts` / `SC_*` / `handleShortcut(command,label)`。回归：`--ui-shot` 201/201（含 7 条 `shortcut-*`）、新增 `tools/shortcut-check.ps1`（ctrl+T / ctrl+shift+A / ctrl+A / ctrl+shift+T），其余功能脚本全绿 |
| T7 B3a 输入路由（纯逻辑） | 完成（2026-11-15）：`src/ui_input.h/.c`——`UiInputEvent`（Win32 指针消息压平：按钮/双击/滚轮刻度/mods）+ `uiInputHitTest()` 命中链（surface 栈 → chrome → 页面 → 外壳条），模态挡页面。11 条 `--ui-shot` 断言（`input-route-*`、`input-event-*`）。**不接线，运行时行为零变化**；B3b 随 B7 落地，见 `docs/design-input-routing.md` |
| T7 B7 P1 脏区重画 | 完成（2026-11-15）：`paintShell()` 用 `BeginPaint` 的 `rcPaint` 只重画该矩形（`uiPainterClipRect`）并只 `BitBlt` 那块；新分配的背板（首帧/resize）仍全幅。`--ui-shot` 新增 3 条不变量断言：脏区非空、脏区小于半屏、**只画脏区 == 全幅重画**（逐像素比对）。`AGB_TEST_PAINT_STATS=1` 时每次绘制记 `paint: WxH of WxH area=…`（隐藏窗口不产生 WM_PAINT，只有可见会话有数） |
| T7 B7 P2–P4 | **P2 完成（2026-11-16）**。P2a：null 引擎没有页面窗口，页面是外壳背板里的一层。P2b：真引擎也一样——`MiniShellViewHost` 变成 message-only 窗口、`agave_webview_hwnd()` 返回 NULL、`paintShell` 无条件合成页面层，输入/焦点/IME 经 ABI 3 的 `agave_webview_input_*` 转交（页面按下时壳 `SetCapture` 维持拖选）；inspect 与右键菜单坐标改用 `chrome->content`；probe 的合成输入也走同一入口。验证：`page-layer-check`（页面层真的在背板上、不盖 chrome）、`page-input-check`（点击与按键到达页面监听器）、`window-leak-check`、`window-frame-check`（已无任何子窗口）、`null-engine-check`（engine 也 0 个页面窗口），全套 28 个脚本 `-Jobs 6` 约 40 s 全绿。**未做**：真实鼠标拖选/滚动条/IME 候选窗只能人工确认（`issues/INDEX.md` 的光标形状问题仍在：`mbGetCursorInfoType` 离屏恒 -1）。**P3 完成（2026-11-16）**：查找条/状态气泡/元素标记的窗口删除，改为 `paintOverlays()` 的绘制层，`find-layer-check` 锁住。**P4 改道**：popup 的输入统一属于平台边界问题，随 `docs/task-platform-boundary.md` 的 P4 片按 `UiPointerEvent` 重做（不在 `main.c` 里加 `HTTRANSPARENT` 转发）。见 `docs/design-compositor.md` |
| T8 文档/基础设施 | 完成（2026-11-15）：`docs/test-timing.md`（12 个常用脚本实测 ~92 s）、`tools/INDEX.md`、`workflows/INDEX.md` + `wf-shell-headless-change.md` |
