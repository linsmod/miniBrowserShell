# 任务：抽出平台边界（task-platform-boundary）

> 自包含执行文档。会话中断或上下文丢失后，从这里恢复。
> 设计决策见 `docs/design-platform-boundary.md`（冻结，不是现状）。

## 目标

把“Win32 消息 / 窗口 / DPI / IME / 剪贴板”收进 `browsershell/src/platform_win32.c`，
业务（标签、导航、会话、surface 栈）留在 `shell_app` 侧，`ui/` 只做绘制与命中。
输入用业务事件（`UiPointerEvent` / `UiKeyEvent` / `UiImeEvent` / `UiCommand`），
不再让 `ui/` 或业务代码读 `WM_*`。

## 现状（2026-11-16 核对）

| 文件 | 行数 | 含 `WM_` 的行 | 创建/捕获/显示窗口的调用 |
|---|---|---|---|
| `src/main.c` | 17,092 | 228 | 38 |
| `src/ui_tabsearch.c` | 1,616 | 17 | 4 |
| `src/ui_menu_host.c` | 633 | 13 | 5 |
| `src/ui_dialog.c` | 544 | 10 | 5 |
| `src/ui_input.c` | 110 | 12 | 0 |
| `src/ui_chrome.c` | 1,019 | 0 | 1 |
| `src/ui_inspect.c` | 227 | 1（注释） | 0 |

已经干净的部分：`ui_paint.*`（命令录制）、`ui_chrome` / `ui_tabstrip` / `ui_toolbar` /
`ui_findbar` / `ui_statusbar` / `ui_widgets`（收 `UiMouseEvent` + 时间戳参数）、
`ui_surface` / `ui_focus` / `ui_ring` / `ui_shortcut` / `ui_anim`（纯数据）。
`ui_chrome.c` 剩下的那一处窗口调用在 `--ui-shot` 的离屏路径里，属于执行器，可留。

`main.c` 里平台相关的大块（按搬迁顺序）：

1. `WinMain`（约 400 行）：异常过滤器、日志文件、单实例、`--probe`/`--ui-shot`/handoff 分派、
   窗口创建、消息循环、`agave_webview_shutdown`。
2. `registerShellWindowClass` / `createShellWindow` / `shellProc` / `shellProcInner`
   （约 900 行）：窗口类、创建、`WM_NCCALCSIZE`/`WM_NCHITTEST`/`WM_MOVE`/`WM_SIZE`/
   `WM_DPICHANGED`/`WM_TIMER`/`WM_ACTIVATE`/`WM_ACTIVATEAPP`/`WM_CAPTURECHANGED` 等。
3. `paintShell` / `paintCache*` / `dumpChromeShot` / `dumpShellSurface`（约 300 行）：
   背板、脏区、`BeginPaint`/`BitBlt`。
4. 输入：`uiInputHitTest` 接线、`pageForwardMouse`、`pageInputActive`、
   `shellProcInner` 里的字段/快捷键分发（约 700 行）。
5. IME / 剪贴板 / DPI / 光标：`addressFieldIme`、`findFieldIme`、`uiTabSearchIme`、
   `clipboardWriteText`/`clipboardReadText`、`deviceScalePercent`、`WM_SETCURSOR` 分支。
6. 定时器与探针：`SetTimer` 族、`AGB_TEST_*`、`handoffProbeMain`、`EnumWindows` 钩子、
   `probeRun`/`uiShotMain`（约 3,000 行，可整体留在平台层）。

## 分片计划

每片：改代码 → `cmake --build build-msvc --config Release` → `pwsh -File tools\test-all.ps1 -Jobs 6`
→ `--ui-shot` → 提交（一个主题一条）。业务行为零变化。

### P1 事件契约（不搬代码）

- 新增 `src/ui_event.h`：`UiPointerEvent`、`UiKeyEvent`、`UiImeEvent`，以及
  `UiKey` → `ui_command.h`/`ui_shortcut.h` 的对应关系说明。
- 把 `ui_input.h` 的 `UiInputEvent` 合并进来（保留 `uiInputEventFromMouse` 作为平台的临时翻译，
  迁完之后删除）。
- `ui_chrome`/`ui_input` 的输入函数签名保持，只是类型来自 `ui_event.h`。
- 验收：`--ui-shot` 的 `input-*` 断言只改 include；`rg "UiInputEvent"` 只剩 `ui_input.c` 的翻译函数。

### P2 窗口与消息循环

- 新增 `src/platform_win32.h/.c`：`ShellPlatform` 回调表（`onPointer`/`onKey`/`onIme`/
  `onPaint`/`onCommand`/`onResize`/`onTimer`）+ `platformRun()`。
- 搬 `WinMain` 的窗口部分、`registerShellWindowClass`、`createShellWindow`、
  `shellProc`/`shellProcInner` 的窗口消息分支、`paintShell` + 背板缓存、`WM_NCHITTEST`。
- `main.c` 只留 `platformRun()` 调用与回调实现（业务）。
- 验收：`main.c`（或 `shell_app.c`）不再出现 `CreateWindow`/`BeginPaint`/`WM_PAINT`；
  全套脚本绿；`--ui-shot` 不变。

### P3 输入

- 鼠标：`WM_MOUSE*`/`WM_MOUSEWHEEL` 在平台层变成 `UiPointerEvent`；业务层只做
  `uiInputHitTest` → chrome / page / surface。
- 键盘：`WM_KEYDOWN`/`WM_CHAR` 在平台层变成 `UiKeyEvent`（VK→`UiKey` 映射表放平台层）；
  字段编辑、快捷键表、页面转发都收 `UiKeyEvent`。
- 删除 `ui_input.c` 的 `WM_*` 映射；`pageForwardMouse` 只做业务判断与
  `agave_webview_input_mouse` 调用。
- 验收：新增 `--ui-shot` 断言锁 VK→`UiKey` 的映射（纯逻辑，可在平台层单测）；
  `shortcut-check`、`page-input-check`、`address-uiedit-check` 全绿。

### P4 IME / 剪贴板 / DPI / 光标，以及残留窗口

- IME：`ImmGetContext`/`ImmGetCompositionString`/`ImmSetCompositionWindow` 全部搬进平台层，
  业务只收 `UiImeEvent`（phase + 文本 + caret 位置）。
- 剪贴板：`OpenClipboard`/`CF_UNICODETEXT` 搬进平台层，业务收 `char*`。
- DPI/光标：`GetDpiForWindow`、`LoadCursor`、`WM_SETCURSOR` 判定搬进平台层。
- 菜单/标签搜索/对话框的窗口：保留窗口（它们要超出客户区），但窗口过程、`SetCapture`、
  `SetFocus` 收进 `platform_win32.c` 的 popup 适配；`ui_menu_host`/`ui_dialog`/`ui_tabsearch`
  只暴露“绘制到给定 DC + 收 `UiPointerEvent`/`UiKeyEvent`”的接口（B7 P4 的目标，
  按新事件类型重做，不再用 `main.c` 里的 `HTTRANSPARENT` 补丁）。
- 验收：`ui/` 下 `rg "WM_|CreateWindow|SetCapture|SetFocus"` 为空（`ui_paint_gdiplus.c`
  与 `--ui-shot` 的离屏 DC 除外）；`window-leak-check`、`context-menu-check`、`tabsearch-check` 绿。

### P5 定时器 / 探针 / handoff

- `SetTimer` 族、`AGB_TEST_*`、`handoffProbeMain`、`EnumWindows` 钩子整理进平台层；
  `shellOps` 里能抽象成“tick/时钟”的保持现状。
- 验收：全套 `test-all` 绿；`docs/test-timing.md` 更新。

## 命令

```powershell
cd browsershell
Get-Process minishell -ErrorAction SilentlyContinue | Stop-Process -Force
cmake --build build-msvc --config Release
pwsh -File tools\test-all.ps1 -Jobs 6
.\build-msvc\Release\minishell.exe --ui-shot %TEMP%\ui.png
```

## 风险与边界

- `main.c` 里平台与业务耦合最深的是探针钩子（`AGB_TEST_*` 直接调用业务函数）与
  `handoffProbeMain`；这些按“平台层可以调用业务”处理，不强行解耦。
- 每片必须保持 `--ui-shot` 与全套 headless 绿；像素断言是“没搬坏”的主要信号。
- 不引入新 GUI 框架，不改输入语义（命中顺序、模态、overlay 层级保持 B7 P3 之后的样子）。
- 真实鼠标/键盘/IME 仍只能人工验证（见 `browsershell/AGENTS.md` 测试纪律）。

## 进度

| 片 | 状态 |
|---|---|
| P1 事件契约 | 完成（2026-11-16）：`src/ui_event.h`（`UiPointerKind/Event`、`UiKey/Event`、`UiImePhase/Event`、`UI_MOD_*` 唯一定义）；`ui_shortcut.h` 改为 include 它，`ui_input.h` 的 `UiInputEvent`/`UiInputKind` 删除，`uiInputEventFromMouse` 直接产出 `UiPointerEvent`；`--ui-shot` 的 `input-event-*` 断言改用新名。全套 29/29 绿 |
| P2 窗口与消息循环 | 未开始 |
| P3 输入 | 未开始 |
| P4 IME/剪贴板/DPI/光标 + popup 窗口收口 | 未开始 |
| P5 定时器/探针/handoff | 未开始 |

## 恢复指引

1. `git status --short` + `git log --oneline -5`，确认工作树只含本任务改动。
2. 读 `docs/design-platform-boundary.md` 的事件契约与职责边界。
3. 从进度表第一个“未开始”的片继续；每片完成后更新本表并提交。
