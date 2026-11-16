# 设计：平台边界（platform_win32 / shell_app / ui）

> **这是设计记录，冻结在 2026-11-16 的决策上，不是现状。**
> 现状见 `docs/arch-*.md` 与 `docs/task-platform-boundary.md`（执行文档）。
> 相关：`docs/design-input-routing.md`（B3 命中链）、`docs/design-compositor.md`（B7 合成器）、
> `docs/task-ui-compositor.md`（组件化阶段表）。

## 1. 问题

`ui/` 号称平台无关，实际只做到了“不出现 GDI+ 句柄”：

- `ui_menu_host.c` / `ui_dialog.c` / `ui_tabsearch.c` 各自持有窗口、`SetCapture`、
  `SetFocus`、`UpdateLayeredWindow`，各自解释 `WM_*` 与鼠标捕获语义。
- `main.c` 17,000 行里混着 `WinMain`、窗口类、消息循环、`shellProcInner`、`WM_NCHITTEST`、
  DPI、IME、剪贴板、`EnumWindows` 探针钩子；业务（标签、导航、会话、菜单/查找/对话框语义）
  被夹在平台代码中间。
- 结果是每加一个 overlay 或一处交互，都要在 `main.c` 里再写一段 Win32 翻译（B7 P4 的
  “popup 返回 HTTRANSPARENT、壳窗口转发”就是这样长出来的）。

正确形态是三层，输入与窗口都属于平台层：

```
platform_win32.c   Win32 消息 / 窗口 / DPI / IME / 剪贴板 / EnumWindows
      │  翻译成业务事件：UiPointerEvent / UiKeyEvent / UiImeEvent / UiCommand
      ▼
shell_app.c        标签、导航、会话、surface 栈、菜单/查找/对话框语义
      │  只调用 ui/ 的绘制与命中，不出现 HWND/HDC
      ▼
ui/                纯绘制 + 命中（B0–B2 已完成的部分）
```

## 2. 事件契约

新增 `src/ui_event.h`，不含 `windows.h`：

- `UiPointerEvent { kind, button, mods, x, y, wheel }`：`kind` = move/down/up/dblclk/wheel；
  坐标是**壳客户区**坐标（像素）。已有的 `UiInputEvent`（`ui_input.h`）并入或成为别名，
  只保留一份定义。
- `UiKeyEvent { UiKey key, mods, text }`：`UiKey` 是业务键码（`UI_KEY_A..Z`、`UI_KEY_LEFT`、
  `UI_KEY_F5`、`UI_KEY_ESCAPE` …），不是 VK；`text` 是 `WM_CHAR` 那一层（0 表示没有字符）。
  VK→`UiKey` 的映射只在 `platform_win32.c`。
- `UiImeEvent { phase, text, caret_x, caret_y }`：开始/更新/结束，平台层负责
  `ImmGetCompositionString` 与候选窗定位。
- `UiCommand`：已有 `ui_command.h` 的 `UI_CMD_*` 与 `ui_shortcut.h` 的 `SC_*` 已经是业务命令，
  继续用；平台层只负责“哪个键产生哪个命令”。
- 命中链 `uiInputHitTest()` 保持现在的签名（chrome + page rect + surface 栈），但输入改为
  `UiPointerEvent`，不再从 `WM_*` 现算。

## 3. 职责边界

`platform_win32.c` 负责：
- `WinMain`、窗口类注册、`CreateWindowEx`、消息循环、`WM_NCHITTEST`/`HTTRANSPARENT` 等
  “窗口怎么被系统看见”的一切。
- 把 Win32 消息翻译成事件；把 UI 画好的背板 `BitBlt` 到窗口（`WM_PAINT` 只在这里）。
- DPI、光标形状、IME、剪贴板、`EnumWindows` 探针钩子、handoff/单实例。

`shell_app.c` 负责：
- 标签模型、导航、会话恢复、下载、快捷键分派、surface 栈、focus 令牌。
- 决定“这个事件归谁”：surface 栈 → chrome → 页面 → 无。
- 调用 `ui/` 的绘制（`uiChromePaint*`）与命中（`uiChromeHitTest`）。

`ui/` 负责：
- 组件、布局、绘制命令、命中矩形、焦点环、动画状态。
- 不 include `windows.h`（`ui_theme.h` 仍有 `HWND` 参数的地方要一并收口）；不 `ShowWindow`、
  不 `SetCapture`、不读 `WM_*`。

## 4. 迁移策略

不重写 UI，也不换图形框架；只把已有的东西搬到正确的层，分 4 片（见
`docs/task-platform-boundary.md`）：

1. 窗口与消息循环（`WinMain` + 类注册 + `paintShell` 的窗口部分）。
2. 输入（`shellProcInner` 的鼠标/键盘翻译 + `pageForwardMouse` + `ui_input.c` 的 WM 部分）。
3. IME / 剪贴板 / DPI / 光标。
4. 定时器与动画时钟、探针钩子、handoff（`AGB_TEST_*` 全部留在平台层）。

每片独立构建、独立跑 `test-all`、独立提交；业务行为零变化。

## 5. 验收

- `ui/` 下（除 `ui_paint_gdiplus.c` 这个执行器）没有 `windows.h`、`HWND`、`WM_*`。
- `main.c`（或拆分后的 `shell_app.c`）里没有 `WM_*` 常量、没有 `CreateWindow`、没有
  `SetCapture`/`SetFocus`。
- 全套 headless 脚本保持全绿；`--ui-shot` 断言不变。
- 新增的事件类型有 `--ui-shot` 级别的纯逻辑断言（`platform` 层的 VK→`UiKey` 映射单独测）。

## 6. 不做什么

- 不引入第二套 UI 工具包（SDL/GTK/Qt）；`ui/` 仍是自绘。
- 不做“跨平台可编译”承诺：只要求 `ui/` 和 `shell_app` 不依赖 Win32 API，
  平台层只有一份 Win32 实现。
- 不在这一步改输入语义（命中顺序、模态、overlay 层级保持 B7 P3 之后的样子）。

## 7. popup 也是内容（2026-11-16 补充，P4d 的决策）

菜单 / 对话框 / 标签搜索是**内容组件**，不是窗口；窗口只是它们的载体之一。
三段责任彻底分开：

- **内容组件**（`ui/`，`ui_menu` / `ui_dialog` / `ui_tabsearch` 的内容部分）：
  布局 + `UiPainter` 绘制 + `UiPointerEvent`/`UiKeyEvent` 语义 + dismiss/chosen
  决策。零 Win32，不知道自己被画在哪。
- **窗口载体**（`platform_win32.c` 的 popup 适配）：一个可复用的 owned popup
  窗口——类注册、`CreateWindowEx`、过程、capture/focus、layered 上屏、
  消息→事件翻译。它不知道上面画的是菜单还是对话框。
- **编排**（`shell_app` / `main.c`）：何时打开哪个组件、接到哪个载体上、
  dismiss 后恢复什么焦点、完成后跑哪个回调。

同一组件将来可以换载体：画进主窗口 surface（overlay 层，`design-input-routing.md`
B3b 的目标）而组件一行不改；测试同理——组件直接吃手工构造的事件、画到离屏
位图断言（`--ui-shot` 的模式）。这是对第 3 节“`ui/` 不 ShowWindow、不
SetCapture”的强化：popup 的窗口机制也不属于 `ui/`，`ui_menu_host.c` 这个
“持窗口的 host”在 P4d 拆散。
