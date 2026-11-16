# 任务：抽出平台边界（task-platform-boundary）

> 自包含执行文档。会话中断或上下文丢失后，从这里恢复。
> 设计决策见 `docs/design-platform-boundary.md`（冻结，不是现状）。

## 目标

把“Win32 消息 / 窗口 / DPI / IME / 剪贴板”收进 `browsershell/src/platform_win32.c`，
业务（标签、导航、会话、surface 栈）留在 `shell_app` 侧，`ui/` 只做绘制与命中。
输入用业务事件（`UiPointerEvent` / `UiKeyEvent` / `UiImeEvent` / `UiCommand`），
不再让 `ui/` 或业务代码读 `WM_*`。

## 现状（2026-11-16，P4d-1 之后核对）

行数是**非空行**（`(Get-Content file | ? Trim).Count`），`WM_` 列是**代码行**（去掉注释行，
和 `tools/boundary-check.ps1` 同口径）。

| 文件 | 非空行 | 含 `WM_` 的代码行 | 说明 |
|---|---|---|---|
| `src/main.c` | 14,603 | 93（棘轮） | 壳 + 编排：`WinMain`、窗口过程剩余分支、`shell_menu.*` / `shell_dialog.*` / `shell_tabsearch.*` 的 popup 编排（P4d）、`shellWindowTick`（P5b-1） |
| `src/platform_win32.c` | 1,665 | 105 | 唯一的消息翻译点（含 `WM_TIMER`→tick）+ 唯一的键表 + 剪贴板 + IME + **popup 载体**（P4d）+ **定时器原语**（P5a）；窗口创建/capture/focus/timer 的唯一调用点 |
| `src/platform_win32.h` | 217 | 2 | `ShellPlatformOps`（含 `tick`）+ `UiPopupOps` 契约、`platformTimerStart/Stop`、`platformWorkAreaForWindow` |
| `src/ui_tabsearch.c` | 1,091 | 0 | P4d-3 之后是纯内容：`UiPointerEvent`/`UiKeyEvent`/`UiImeEvent` 进，无窗口 |
| `src/ui_dialog.c` | 197 | 0 | P4d-2 之后是纯内容：`UiPointerEvent`/`UiKeyEvent` 进，无窗口 |
| `src/ui_menu.c` | 799 | 0 | P4d-1 之后是纯内容：`UiKey` 进，无窗口 |
| `src/ui_textedit.c` | 481 | 0 | 键事件按 `UiKey`，不再 include `<windows.h>` |
| `src/ui_input.c` | 74 | 0 | 不再 include `<windows.h>`，命中链就是线上路由 |
| `src/ui_chrome.c` | 826 | 0 | 1 处窗口调用在 `--ui-shot` 的离屏路径，属于执行器，可留 |
| `src/ui_inspect.c` | 184 | 0 | 已干净 |

已经干净的部分：`ui_paint.*`（命令录制）、`ui_chrome` / `ui_tabstrip` / `ui_toolbar` /
`ui_findbar` / `ui_statusbar` / `ui_widgets`（收 `UiMouseEvent` + 时间戳参数）、
`ui_surface` / `ui_focus` / `ui_ring` / `ui_shortcut` / `ui_anim` / `ui_textedit`（纯数据 /
纯模型）、`ui_input.*`（只有 `uiInputHitTest` 与 `uiMouseEventFromPointer`，零 Win32）。
`ui_menu.c` 在 P4d-1 归零：菜单的窗口机制已经搬进 `platform_win32.c` 的 popup 载体。

已知的 `ui/` 残留：**没有 popup 窗口了**。`ui_menu.c`（P4d-1）、`ui_dialog.c`（P4d-2）、
`ui_tabsearch.c`（P4d-3）的边界符号全部归零，窗口类/过程、`CreateWindowEx`、capture、
focus、`UpdateLayeredWindow`、工作区查询都在 `platform_win32.c` 的 popup 载体里。
`ui_chrome.c` 那 1 处窗口调用在 `--ui-shot` 的离屏执行器里，不属于 popup。

`main.c` 里平台相关的大块（按搬迁顺序）：

1. `WinMain`（约 400 行）：异常过滤器、日志文件、单实例、`--probe`/`--ui-shot`/handoff 分派、
   窗口创建、消息循环、`agave_webview_shutdown`。
2. 窗口过程剩下的分支（P3a 之后约 520 行）：字段按键、IME、`WM_TIMER` 族、
   `WM_ACTIVATE`/`WM_ACTIVATEAPP`、`WM_DPICHANGED`、`WM_SETCURSOR`、`WM_COMMAND`、
   posted app 消息。
3. ~~`paintShell` / `paintCache*`~~（P2a 搬走）；`--ui-shot` 的三兄弟精简版仍留着服务离屏执行器。
4. 输入：`shellPointer`（指针路由）、`pageForwardPointer`、`pageInputActive`、
   `addressFieldMouse`/`findFieldMouse`、`WinMain` 的键盘 pre-dispatch（P3b）。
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

P2 拆成两段，因为 `shellProcInner` 里业务与消息翻译是交织的，一次搬完要同时改输入语义：

- **P2a（已完成）**：`src/platform_win32.h/.c` 的骨架 + 窗口类、创建、窗口过程、
  `WM_PAINT` 背板、`WM_NCHITTEST` 的边框判定、DPI 边框/区域、DWM 框、`platformWindowDump`。
  业务侧交一张 `ShellPlatformOps` 表（`measure`/`theme`/`paintChrome`/`paintPage`/
  `paintOverlays`/`message`/`resize`/`move`/`hitTest`/`destroying`）。
- **P2b（未开始）**：`shellWindowMessageInner` 里剩下的分支逐块搬。它们都需要先有 P3/P4 的
  事件类型，否则搬出去只是换了个地方读 `WM_*`：
  - 输入（`WM_MOUSE*`/`WM_KEY*`/`WM_CHAR`/`WM_MOUSEWHEEL`/`WM_SETCURSOR`/`WM_CAPTURECHANGED`）→ P3；
  - IME（`WM_IME_*`）、`WM_DPICHANGED`、光标 → P4；
  - `WM_TIMER` 族和 `AGB_TEST_*` → P5；
  - `WinMain` 的消息循环：`GetMessage` 之前那段全是业务 pre-dispatch（标签搜索弹窗按键、
    Ctrl+滚轮缩放、Esc、焦点环、快捷键表），等 P3 把它变成 `UiKeyEvent` 之后整段进平台层。

验收（按 P2 的真实范围修正过）：`main.c` 里没有 `BeginPaint`/`EndPaint`/`WM_PAINT`
处理；`CreateWindowEx` 只剩挂起提示框（P4 的 popup）、探针窗口和 handoff 窗口（P5）；
全套脚本绿；`--ui-shot` 断言数不变（215）。

### P3 输入

P3 拆成两段，理由同 P2：鼠标和键盘共用的一条接缝（谁翻译、谁持有 capture、测试怎么注入）
要先立起来，键盘才能"只换个类型"。

- **P3a（已完成，2026-11-16）**：鼠标。
  - `WM_MOUSE*`/`WM_NCMOUSE*`/`WM_MOUSEWHEEL`/`WM_NCLBUTTONDOWN`（`HTMINBUTTON` 等三个
    标题栏按钮）在 `platform_win32.c` 的 `platformMouseMessage` 里变成 `UiPointerEvent`，
    走新回调 `ShellPlatformOps::pointer`；`WM_NCLBUTTONDBLCLK` 的吞掉判定也归平台。
  - 平台同时收走这一圈窗口机制：`TrackMouseEvent`（含 `TME_NONCLIENT`）、屏幕↔客户区
    换算、`WM_MOUSELEAVE`/`WM_NCMOUSELEAVE` 的"其实还在窗口里"判定
    （`platformCursorInClient`/`platformCursorInWindow`，从 `main.c` 搬来）、
    `WM_CAPTURECHANGED` → `captureLost(user)` 回调。
  - capture 策略留在业务（谁该在按下后继续收 move），机制是平台函数：
    `platformWindowCapture(hwnd, on)`（`SetCapture`/`ReleaseCapture` 的唯一调用点）。
  - 业务把 `UiPointerEvent` 交给 `uiMouseEventFromPointer`（`ui_input.c`，纯逻辑）转成
    chrome 认的 `UiMouseEvent`。`UiPointerEvent` 新增 `nonclient`（标题栏按钮那次按下，
    P3c 合并路由时已删除；`held` 一度加过，P3b 按“状态不进事件”撤掉了——见下）。
  - 页面转发：view 的 ABI 仍然说 Win32（`agave_webview.h` ABI 3 明写如此），所以
    "事件→view 参数"的映射归平台：`platformPointerToView()`。业务只判断"这次该不该给
    页面"。
  - 测试注入：`platformWindowPostPointer(hwnd, event)`（平台把事件按 OS 的方式 Post 回去，
    所以 `AGB_TEST_*` 与 `--ui-shot` 之外的地方不再出现 `WM_MOUSE*`）。
  - 结果：`main.c` 13,884 → 13,796 行（净 -88：删掉约 250 行鼠标分支，新增 `shellPointer`
    及其路由）；`SetCapture`/`ReleaseCapture`/`GetCapture`/`TrackMouseEvent` 在 `main.c`
    归零；`ui_input.c` 110 → 70 行、不再 include `<windows.h>`；`--ui-shot`
    `input-event-*` 换成 `input-pointer-*`（215 checks 不变）；全套 30/30 绿（40.1 s，
    新增 `boundary-check`）。
- **P3b（已完成，2026-11-16）**：键盘。
  - `UiKey` 从“命令键 + `UI_KEY_CHAR`”改成**完整物理键空间**（字母/数字/标点位/小键盘/
    24 个功能键/修饰键/浏览器与多媒体键/IME 键，对齐标准的 `KeyboardEvent.code`）。
    字符是 `UiKeyEvent::text`，`typed` 区分“文字输入”与“按键”。这样小键盘 `+` 与主键区
    `=` 是两个键（快捷键表里两条绑定都在），F13/多媒体键也照旧到页面——抽象不再吃掉标准。
  - 平台侧 `kPlatformKeys[]` 是**一张表两个方向**（`platformKeyFromVk`/`platformVkFromKey`），
    所以不存在正反表漂移，也不需要把虚拟键塞进业务事件（曾考虑过的 `native` 字段与
    “一次分发”的 scratch 都不必要）。`platformKeyModelOk()` 自检：每个 `UiKey` 恰好一行、
    没有两个键共用一个 VK、没有枚举缺行；`--ui-shot` 只断言这个布尔值，断言里不出现 VK。
  - `platformKeyEvent` 把 `WM_KEYDOWN/UP`、`WM_SYS*`、`WM_CHAR`、`WM_IME_CHAR` 翻成事件；
    `platformKeyToView` 反向给出 view ABI 的 `(msg, vk)`，无损（小键盘保真）。
  - 消费方全部换事件：`addressFieldKey`/`findFieldKey`/`pageForwardKey`/`uiTextEditKey`
    （`ui_textedit.c` 不再有 `windows.h`）/`uiShortcutFind(list, count, &event)`/
    `uiTabSearchKey(&event)`/`WinMain` 的 pre-dispatch。业务里的 `GetKeyState` 全部消失，
    `mods` 来自事件。
  - `held` 撤销：按钮状态是输入**状态**，平台在翻译时记 `g_pointerKeys`（来自消息的
    `MK_*`），只给 `platformPointerToView` 用；测试注入原语自己维护假按钮状态。
  - 注入：`platformWindowPostKey`；`AGB_TEST_KEY` 现在讲 `UiKey`（`tab`/`f5`/`T`），
    `AGB_TEST_MODS` 走 `platformModifiersForce`（平台侧惰性开关）。
  - 顺带修掉一个真缺陷：以前只有 `WM_KEYDOWN` 会查快捷键表，而 Alt+键在 Windows 上是
    `WM_SYSKEYDOWN`，`alt+left`/`alt+right` 因此从来没触发过；现在任何按下都查。
  - 结果：`main.c` 13,796 → 13,877 行（删键盘分支，但平台表/翻译进来的是 `platform_win32.c`
    848 → 1,081）；`main.c` 的 `WM_*` 行 164 → 149；`ui_textedit.c` 的边界符号 10 → 0；
    `ui_tabsearch.c` 32 → 15；`--ui-shot` 215 → 220 checks；全套 30/30 绿。
- **P3c（已完成，2026-11-16）**：路由合并。
  - `shellPointer` 每次事件先问一次 `uiInputHitTest`（surface → chrome → page → 边框条），
    再按答案分派：`SURFACE`/`BLOCKED` 吞掉（popup 有自己的窗口与 capture），`CHROME` 交给
    地址栏/查找栏的状态机或 `uiChromeMouse`，`PAGE` 交给 `pageForwardPointer`，`NONE` 落到
    chrome（清 hover）或 `DefWindowProc`。业务里的矩形判断删掉了：`pageInputPoint` 删除，
    `findFieldMouse`/`addressFieldMouse` 的命中条件改用 `hit.part`，`pageForwardPointer` 的
    页面坐标改用 `hit.page_x/page_y`。只剩两处“状态”在命中链之外：地址栏拖拽与页面拖拽
    （平台持有真实 capture，业务侧是它的镜像）。
  - `UiPointerEvent::nonclient` 删除。标题栏按钮的按下在平台侧只是普通客户区 press，
    命中链给出 `UI_PART_WINDOW_MIN/MAX/CLOSE`，业务用 `partIsCaptionButton()` 回答
    “这是窗口控制，不是内容区点击”，所以地址栏不会因为点窗口按钮而关闭。
  - `uiInputHitTest` 补一条语义：`UI_PART_STATUS` 是画在页面上的 HUD，不拥有指针，点继续
    落给页面（原先靠“先转发页面”的顺序偶然成立）。
  - 顺带修掉一个真缺陷：查找卡浮在页面矩形内，`uiChromeHitTest` 认得它，但旧 if 链先问
    页面，所以查找卡的 prev/next/× 按钮点击被页面吃掉。现在命中链先给 chrome。
    这条是行为变化（`input-route-find-close` 钉住）。
  - `--ui-shot` 220 → 223 checks：新增 `input-route-find-close`、`input-route-caption`、
    `input-route-status-hud`。全套 30/30 绿（41 s）。
  - 行数：`main.c` 13,877 → 13,924（净 +47：路由改写 + 三个断言）；`main.c` 的 `WM_` 行
    101 不变（boundary 棘轮不动）；`ui_input.c` 70 → 90；`platform_win32.c` 1,081 → 1,082。

### 测试能力归属

平台层包含测试**机制**，绝不包含测试**策略**：

| 归属 | 内容 | 判据 |
|---|---|---|
| 平台（机制） | 把一次点击/按键按 OS 的方式投递（`platformWindowPostPointer`/`…PostKey`）、离屏 dump、`SetTimer` 节拍、枚举同进程窗口、假光标几何 | 必须能对着 **OS 接口**撒谎，否则测试越过了要验证的那条接缝 |
| 业务（策略） | `AGB_TEST_FIND` 打开查找条、`AGB_TEST_UI_EDIT` 往地址栏打字、`AGB_TEST_CLOSE_CHIP` 点标签的 X | 只有业务知道"查找条""地址栏""标签 X"是什么 |
| UI 套件 | `--ui-shot` 的断言 | 不要窗口、不要消息，只要 `UiChrome` + 画笔 |

两条纪律：

- **惰性**：环境变量没设时，平台里的测试钩子一条分支都不多走、不分配、不改变行为
  （`AGB_TEST_PAINT_STATS` 是模板）。
- **不读业务状态**：平台测试代码不许碰 `g_cur`/`g_tabs`/`CHROME`。一旦需要业务状态，
  这条策略属于业务层——写成"业务测试钩子 + 平台原语"的组合。

测试套件**不认平台消息**：`--ui-shot` 只构造 `UiPointerEvent`/`UiKeyEvent` 并断言事件行为；
`WM_*`/`VK_*` 只允许出现在"扮演 OS"的端到端脚本注入路径里（`page-input-check` 的
`AGB_TEST_PAGE_CLICK`、`shortcut-check` 的 `AGB_TEST_KEY`、`window-frame-check` 的
`WM_NCHITTEST`），它们断言用户可见结果，不锁内部映射表。`tools/boundary-check.ps1` 是这
条规则的棘轮：`ui_*` 不得出现 `WM_|VK_|MK_|GetKeyState|CreateWindow|SetCapture|SetFocus`，
`main.c` 的 `WM_` 出现次数记成上限，每片只能减。

### P4 IME / 剪贴板 / DPI / 光标，以及残留窗口

P4 是四件互不依赖的事，按这个顺序做（每片一次构建、一次全套、一次提交）：

- **P4a 剪贴板（已完成，2026-11-16）**：`platformClipboardSet(owner, utf8, bytes)` /
  `platformClipboardGet(owner, utf8, cap)` 收走 `OpenClipboard`/`CF_UNICODETEXT`/宽窄转换。
  `main.c` 的 `clipboardWriteText`/`clipboardReadText`/`copyUtf8ToClipboard` 与右键菜单的
  “复制链接”都改成一行调用；标签搜索的过滤器不再自己开剪贴板，改由
  `UiTabSearchCallbacks::clipboard_get/clipboard_set` 由宿主（`main.c` → 平台）提供。
  行数：`main.c` −110 行左右，`ui_tabsearch.c` −45。
- **P4b 光标 + DPI（已完成，2026-11-16）**：光标形状成为数据——`ui_widgets.h` 新增
  `UiCursor`（DEFAULT/ARROW/IBEAM/CROSS）与 `uiPartCursor(part)`（两个字段要 IBEAM，
  其余 chrome 部件 ARROW，HUD/边框条 DEFAULT）；平台收走 `WM_SETCURSOR` 的全部判定
  （HTCLIENT、`GetCursorPos`/`ScreenToClient`、`LoadCursor`/`SetCursor`），业务只剩
  `ShellPlatformOps::cursor` 回调答形状；inspect 模式的十字光标改走
  `platformCursorApply(UI_CURSOR_CROSS)`。DPI：`GetDpiForWindow`/awareness 本就在
  `shell_ops`；`WM_DPICHANGED` 的 `SetWindowPos(suggested)` 换成
  `platformWindowApplySuggestedRect(hwnd, lp)`，业务不再解 `RECT`。
  棘轮：`main.c` 的 `WM_*` 行 101 → 100。
- **P4c IME（已完成，2026-11-16）**：`platformImeEvent(hwnd, message, flags, …)` 把
  `WM_IME_START/COMPOSITION/END` 一次翻成 `UiImePhase` + UTF-8 文本 + committed
  （`ImmGetContext`/`ImmGetCompositionStringW`/宽窄转换都在平台）；
  `platformImeAnchor(hwnd, screen_x, screen_y)` 收走候选窗定位。三个字段消费方
  （地址栏/查找栏/标签搜索）不再出现 `Imm*`/`GCS_*`；标签搜索改收
  `uiTabSearchIme(phase, utf8, committed)`，候选窗位置经
  `UiTabSearchCallbacks::ime_anchor` 回调给宿主。页面转发保持原始消息
  （view ABI 说 Win32，见 P3a）。`main.c` 的 `WM_*` 行 100 → 94（棘轮下调）。
- **P4d popup 收口**（形状见 `design-platform-boundary.md` §7：popup 是内容，
  窗口是载体）。不再是“搬窗口过程”，而是把三个持窗口的 host 拆开：
  - **内容组件**（`ui/`，零 Win32）：`ui_menu` / `ui_dialog` / `ui_tabsearch`
    只留布局 + 绘制（painter 画进平台给的 ARGB 位图）+ 事件语义
    （`UiPointerEvent`/`UiKeyEvent`，键全部 `UiKey`）+ dismiss/chosen 决策。
  - **窗口载体**（平台，通用 popup 适配）：类注册/创建/过程/capture/focus/
    `UpdateLayeredWindow` 上屏/消息翻译，`UiPopupOps` 回调（pointer/key/
    activate/captureLost/appMessage）。载体不知道画的是谁。
  - **编排**（`main.c`）：开/关、焦点保存恢复、完成回调、测试钩子
    （`AGB_TEST_MENU_PICK` 等）。
  - 拆分顺序：menu（最薄）→ dialog → tabsearch；`ui_dialog.c` 的
    `platform_win32.h` 过渡 include 在 dialog 收口时清掉。
  - **P4d-1 菜单（已完成，2026-11-16）**：`ui_menu_host.c/.h`（633 行的持窗口 host）
    删除，拆成三段：
    - 平台载体（`platform_win32.c`）：`UiPopupOps`（`pointer`/`key`/`activate`/
      `captureLost`/`appMessage`）+ `platformPopupCreate/Destroy/Show/Capture/Focus`、
      `platformPopupFocusSave/Restore`、`platformPopupSurface`（32bpp ARGB DIB，尺寸不变时复用）/
      `platformPopupPresent`（`UpdateLayeredWindow` 的唯一调用点）、
      `platformWorkAreaAt`（多显示器工作区）。窗口类 `MiniShellPopupWindow`，
      `WS_EX_LAYERED|TOOLWINDOW|TOPMOST` + `SW_SHOWNOACTIVATE`，与旧 host 同构；
      载体的 `WM_APP` 段转给组件的 `appMessage`（完成/测试消息），组件不知道载体存在。
    - 内容（`ui_menu.c/.h`）：`uiMenuSessionKey` 的 `vk` 改成 `UiKey`，`ui_menu.c`
      的边界符号归零——布局、绘制、`UiPointerEvent`/`UiKeyEvent` 语义、dismiss/chosen
      决策全在这里，不再有窗口。
    - 编排（`shell_menu.h` + `main.c`）：`shellMenuShow/Cancel/Deliver`、
      `shellMenuPick`（`AGB_TEST_MENU_PICK` 的真实点击路径）、`shellMenuReopenPoint`；
      捕获丢失/Alt-Tab/右键重开/隐藏运行（`uiHiddenRun()`，日志
      `menu popup: off-screen run`）都在这里决策。
    - 行数：`main.c` 非空行 13,806 → 14,136（编排 + 渲染 + 测试钩子）；`platform_win32.c`
      1,294 → 1,596；`ui_menu.c` 边界符号 10 → 0；`main.c` 的 `WM_*` 代码行 94 不变
      （编排里没有新的 `WM_*`）。`--ui-shot` 224 checks 不变（菜单键盘断言改用 `UI_KEY_*`）；
      全套 30/30 绿（43.4 s）。
    - **P4d-3 标签搜索（已完成，2026-11-16）**：`ui_tabsearch.c` 从 1,235 行的持窗口 popup
    收成 1,091 行的纯内容，边界符号 9 → 0：
    - 内容：保留快照/过滤/焦点环/滚动/绘制，新增 `uiTabSearchPaint(UiPainter*)`、
      `uiTabSearchSize/Origin`、`uiTabSearchPointer`（返回 NONE/PAINT/CLOSE）、
      `uiTabSearchTick`、`uiTabSearchTakeDirty`；内部 18 处直接 `tsRender()` 改成置
      dirty 位，由编排在事件后统一重画。`tsProc`、类注册、`CreateWindowExA`、`SetCapture`、
      `SetTimer`/`GetCaretBlinkTime`、`ShowWindow`、`SetWindowPos`、
      `MonitorFromWindow`、`UpdateLayeredWindow`、DIB/DC、`ClientToScreen` 全部删除；
      IME 候选窗位置改成"内容原点 + 字段 caret"（原点由编排在 open 时传入）。
    - 载体补两个通用能力：`platformPopupCreateEx(..., ex_style)`（tab search 传
      `WS_EX_NOACTIVATE`，载体对这类窗口回 `MA_NOACTIVATE`）、
      `platformPopupPlace(hwnd, x, y, w, h)`（载体在两次打开之间保留，重新定位后再显示）；
      `platformCaretBlinkMs()` 收走 `GetCaretBlinkTime`。
    - 编排（新 `shell_tabsearch.h` + `main.c`）：`shellTabSearchOpen/Refresh/Close/IsOpen/
      Surface` 与 `Key/Ime/InsertText/Composition/Wheel` 包装（内容不 open 时拆载体、
      dirty 时重画）；光标闪烁用 P5a 的 `platformTimerStart` + `UiPopupOps::tick`；
      捕获丢失日志 `tab search: capture lost to hwnd=...`、`open (tabs=N hidden=M)`、
      `close`、`query="..."` 全部保持原样（`agb_log` 新增 `agbLogProcessId()`，让 `ui/`
      打 pid 而不 include `<windows.h>`）。原 `shellTabSearchIme(HWND,UINT,LPARAM)`
      这个平台消息处理器改名 `shellTabSearchImeMessage`，避免与新的内容转发同名。
    - 行数：`main.c` 非空行 14,360 → 14,595；`platform_win32.c` 1,635 → 1,660；
      `ui_tabsearch.c` 1,235 → 1,091（边界符号 9 → 0，`boundary-check` 上限改 0）。
    - `--ui-shot` 224 checks 不变；`tabsearch-check`、`tabsearch-live-check`、
      `shortcut-check`（Ctrl+Shift+A）绿；全套 30/30 绿（54.6 s）。
  - **P4d-2 对话框（已完成，2026-11-16）**：`ui_dialog.c` 从 556 行的持窗口 popup
    收成 197 行的纯内容：`uiDialogInit/Measure/Paint/Pointer/Key`，窗口过程、类注册、
    `CreateWindowEx`、`SetCapture`/`SetFocus`、`UpdateLayeredWindow`、`platform_win32.h`
    的过渡 include 全部删除，`ui_dialog.h` 不再 include `<windows.h>`。载体复用 P4d-1
    的 `UiPopupOps`/`platformPopup*`，只新增 `platformWorkAreaForWindow(hwnd)`（对话框按
    所在显示器工作区居中；原来是 `MonitorFromWindow` + `MONITORINFO` 直写在 `ui/`）。
    编排新增 `shell_dialog.h` + `main.c` 的 `shellDialogShow/Cancel/Deliver`：焦点保存
    恢复、`UI_DIALOG_MSG_CLOSE` 延迟拆除、隐藏运行日志 `dialog popup: off-screen run`
    不变。内容返回 `UiDialogAction`（NONE/PAINT/CLOSE），编排据此重画或关闭；按键与
    文本统一走 `UiKeyEvent`（`typed` 插字、Esc/Enter 决策），不再有 `WM_CHAR`/`WM_KEYDOWN`
    分支。顺带修掉 P4d-1 的一个小泄漏：菜单拆除前先 `GdipDisposeImage` 再销毁载体
    （GDI+ 视图包着载体内存）。
    - 行数：`main.c` 非空行 14,136 → 14,362；`platform_win32.c` 1,596 → 1,614；
      `ui_dialog.c` 444 → 197，边界符号 18 → 0（`boundary-check` 上限改 0）。
    - `--ui-shot` 224 checks 不变；全套 30/30 绿（41.6 s）。`window-leak-check`、
      `shell-api-check` 的 `AGB_TEST_SHELL_DIALOG` 路径绿（dialog show → after show →
      done text=(cancelled)）。

验收：`ui/` 下 `rg "WM_|CreateWindow|SetCapture|SetFocus|Imm[A-Z]|OpenClipboard"` 为空
（`ui_paint_gdiplus.c` 与 `--ui-shot` 的离屏 DC 除外）；`window-leak-check`、
`context-menu-check`、`tabsearch-check` 绿。

### P5 定时器 / 探针 / handoff

拆成两段：定时器是 popup 载体要用的原语（tabsearch 的光标闪烁），先做；探针与
`WM_TIMER` 的翻译留 P5b。

- **P5a 定时器原语（已完成，2026-11-16）**：`platformTimerStart(hwnd, id, ms)` /
  `platformTimerStop(hwnd, id)` 成为 `SetTimer`/`KillTimer` 的唯一进程内调用点；
  `main.c` 的 45 处 `SetTimer`、28 处 `KillTimer` 机械替换（行为不变，id/间隔原样）。
  popup 载体新增 `UiPopupOps::tick`：编排用 `platformTimerStart` 在载体窗口上装时钟，
  载体的 `WM_TIMER` 转给组件的 tick（tabsearch 的 caret 闪烁走这条）。
  **P5a 没做**：`WM_TIMER` → `ShellPlatformOps::tick` 的翻译留给 P5b-1，`main.c` 的
  `WM_TIMER` 大 switch 在 P5a 时原样保留，所以 `main.c` 的 `WM_*` 行数当时不变（94）。
  `crash_page.c`（独立的崩溃进程，不是壳）仍有一处裸调用，不属本任务。
- **P5b-1 `WM_TIMER` 翻译（已完成，2026-11-16）**：`ShellPlatformOps` 新增
  `tick(user, hwnd, id)`；`platform_win32.c` 的壳窗口过程在把消息交给 `message` 之前
  拦下 `WM_TIMER`，按平台自己的 id 调 `tick`，消息不再进入 `main.c` 的 switch。
  `main.c` 的 `case WM_TIMER:` 连同 320 行 body 一起收进 `shellWindowTick()`
  （body 里的 `wParam` 改成 `id`，末尾 `break` 变 `return 0`），壳的
  `kShellPlatformOps` 按位置填 `shellWindowTick`。
  棘轮：`main.c` 的 `WM_*` 行 94 → 93（`boundary-check.ps1` 上限同步降到 93）。
  全套 30/30 绿（42.5 s）；`startup-check` 在同批负载下失败过一次（等日志竞态，单独 2/2
  通过、下一次全套通过）。
- **P5b-2 探针 / handoff**：`handoffProbeMain`、`EnumWindows` 钩子整理进平台层；
  `AGB_TEST_*` 按「测试能力归属」拆：注入原语与计时/枚举进平台，业务钩子
  （打开查找条、往地址栏打字、点某个标签的 X）留业务，两者组合使用。平台钩子必须惰性、
  不读业务状态。
- `--ui-shot` 独立成文件（它不需要窗口，`main.c` 里却占上千行，也是 `main.c` 说 `WM_*`
  的来源之一）；搬完 `main.c` 只剩真正需要窗口的东西。
- 验收：全套 `test-all` 绿；`docs/test-timing.md` 更新；`boundary-check` 的 `main.c`
  上限继续下降。

## 拆分方法（每片都走这条）

手工在 14k 行里圈「哪些是平台代码」一定会漏依赖，所以每片先出清单、再搬、再删：

1. `tools/funcmap.py` 解析**片开始前**的 `main.c`，输出 CSV：每行是函数定义或声明，
   带 `kind`（def/proto）、`linkage`（static/extern）、`start/end/lines`、`sig`、
   一级 `callees`、`dep_of`，以及 `role`（seed/dep/other）、`in_target`（1 进目标文件，
   0 留原文件）、`why`。`in_target` 就是「不用再回去查」的那一列。
   另一份 CSV 记每个函数用到的外部符号，`class` 区分 `win32` 与 `other`（业务/UI/CRT），
   它就是回调表要覆盖的面。
2. `tools/platform-split.ps1` 固定 seed（进平台层的函数）与 stay（被它们调用但留在
   `main.c`、之后改成回调的）两张表，跑出 CSV + `platform_win32.draft.c`（逐字拷贝，
   按源文件顺序，块头带行号）。
3. 读草稿定边界：草稿里出现的 `g_*` / `CHROME` 是必须穿过边界的状态，草稿调到的业务函数
   就是 `ShellPlatformOps` 的成员。**先读后写**，表是代码逼出来的，不是先拍脑袋定的。
4. 写真正的 `platform_win32.c`（草稿 + 适配），编过、跑过，再从 `main.c` 按同样的行号
   范围删除并改调用点。旧代码在新代码验证通过之前不删。

## 命令

```powershell
cd browsershell
Get-Process minishell -ErrorAction SilentlyContinue | Stop-Process -Force
cmake --build build-msvc --config Release
pwsh -File tools\test-all.ps1 -Jobs 6
.\build-msvc\Release\minishell.exe --ui-shot %TEMP%\ui.png

# 拆分清单（每片的输入）：CSV + 一级依赖 + 逐字草稿，见 tools/funcmap.py
git show <片开始前的提交>:browsershell/src/main.c > temp\funcmap\main-pre-pX.c
pwsh -File tools\platform-split.ps1 -Source temp\funcmap\main-pre-pX.c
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
| P2a 窗口类/过程/paint | 完成（2026-11-16）：新增 `src/platform_win32.{h,c}`（`ShellPlatformOps` 十个回调 + `platformClassRegister`/`platformWindowCreate`/`platformWindowDump`/`platformWindowApplyFrame`/`platformWindowUpdateRegion`/`platformFrameBorder`/`platformWindowUser`）；`main.c` 交回调、`GWLP_USERDATA` 归平台（`platformWindowUser` 用 HWND 表校验，不解析别人的窗口数据）。搬走 13 个函数 / 1,404 行，`main.c` 17,092 → 13,884。`WM_NCHITTEST` 拆成「边框（平台）+ 标题栏按钮/拖拽区（`shellHitTest`）」。全套 29/29 绿（43.7 s），`--ui-shot` 215 checks 不变 |
| P2b 消息分支 | 未开始：输入/IME/定时器/WinMain 循环，被 P3/P4/P5 吃掉（见 P2 节） |
| P3a 鼠标 | 完成（2026-11-16）：`platformMouseMessage`（`platform_win32.c`）把鼠标/非客户区/滚轮消息翻成 `UiPointerEvent`，新增 `ShellPlatformOps::pointer` 与 `captureLost`、`platformWindowCapture`、`platformPointerToView`、`platformWindowPostPointer`、`platformCursorInClient/Window`。`UiPointerEvent` 加 `nonclient`（`held` 在 P3b 撤销）。`main.c` 交出新回调 `shellPointer`（地址栏 → 查找栏 → 页面 → chrome 的顺序不变），删掉 11 个鼠标分支与 `cursorInClient/Window`；`ui_input.c` 删 `uiInputEventFromMouse`（不再 include `<windows.h>`），只留 `uiHitTest` + `uiMouseEventFromPointer`。`--ui-shot` 的 `input-event-*`（断言 WM→事件）删除，换成 `input-pointer-*` 事件级断言，215 checks 不变。新增 `tools/boundary-check.ps1` 棘轮并进 `test-all`。全套 30/30 绿（40.1 s） |
| P3b 键盘 | 完成（2026-11-16）：`UiKey` 改为完整物理键空间（对齐 `KeyboardEvent.code`，小键盘/24 个功能键/多媒体键都在）；`UiKeyEvent { key, text, mods, down, typed }`；平台一张 `kPlatformKeys` 表双向查（`platformKeyFromVk`/`platformVkFromKey`）+ `platformKeyModelOk()` 自检；`platformKeyEvent`/`platformKeyToView`/`platformWindowPostKey`/`platformModifiersForce`。消费方全部换事件：字段、页面转发、`uiTextEditKey`、`uiShortcutFind`、`uiTabSearchKey`、`WinMain` pre-dispatch、`ui_dialog` 的按键。业务里 `GetKeyState` 归零；`held` 撤销（平台 `g_pointerKeys`）。顺带修好 Alt+键：`WM_SYSKEYDOWN` 之前不查快捷键表，`alt+left/right` 从未生效。`--ui-shot` 220 checks；`ui_textedit.c` 边界符号 10 → 0，`ui_tabsearch.c` 32 → 15；全套 30/30 绿 |
| P3c 路由合并 | 完成（2026-11-16）：`shellPointer` 每次事件问一次 `uiInputHitTest` 并按其答案分派，删掉业务里的矩形判断（`pageInputPoint` 删除）；`UiPointerEvent::nonclient` 删除，标题栏按钮改由 `UI_PART_WINDOW_*` 回答；`UI_PART_STATUS` 明确为穿透页面的 HUD；顺带修好查找卡按钮点击被页面吃掉。`--ui-shot` 223 checks；全套 30/30 绿（41 s） |
| P4a 剪贴板 | 完成（2026-11-16）：新增 `platformClipboardSet/Get`（CF_UNICODETEXT + 宽窄转换）；`main.c` 的三处复制与 shell host API 都改成一行；标签搜索的过滤器改走 `UiTabSearchCallbacks::clipboard_get/set`，`ui_tabsearch.c` 不再开剪贴板。`main.c` 13,924 → 13,853，`ui_tabsearch.c` 1,311 → 1,277；`--ui-shot` 223 checks；全套 30/30 绿（42.4 s） |
| P4b 光标 + DPI | 完成（2026-11-16）：`UiCursor` + `uiPartCursor`（ui_widgets/ui_chrome，纯数据）；`WM_SETCURSOR` 全部判定进平台（`ShellPlatformOps::cursor` 答形状），inspect 十字走 `platformCursorApply`；`WM_DPICHANGED` 的 suggested rect 由 `platformWindowApplySuggestedRect` 应用。`--ui-shot` 224 checks（新增 `cursor-shape-map`）；棘轮 101 → 100；全套 30/30 绿（37.1 s） |
| P4c IME | 完成（2026-11-16）：`platformImeEvent`（消息 → `UiImePhase` + UTF-8 文本 + committed）与 `platformImeAnchor`（候选窗定位）进平台；地址栏/查找栏/标签搜索不再出现 `Imm*`/`GCS_*`，标签搜索改收 phase+文本并经 `ime_anchor` 回调定位候选窗。棘轮 100 → 94；`--ui-shot` 224 checks；全套 30/30 绿（37.6 s） |
| P4d-1 菜单 popup | 完成（2026-11-16）：`ui_menu_host.c/.h` 删除，拆成「平台载体 / 内容 / 编排」三段。载体（`platform_win32.c`）：`UiPopupOps` + `platformPopupCreate/Destroy/Show/Capture/Focus`、`platformPopupFocusSave/Restore`、`platformPopupSurface`/`platformPopupPresent`（`UpdateLayeredWindow` 唯一调用点）、`platformWorkAreaAt`，窗口类 `MiniShellPopupWindow`（layered/toolwindow/topmost + `SW_SHOWNOACTIVATE`），`WM_*`/`WM_APP` 全部翻成事件与组件消息；内容（`ui_menu.c`）：`uiMenuSessionKey` 收 `UiKey`，边界符号 10 → 0；编排（`shell_menu.h` + `main.c`）：`shellMenuShow/Cancel/Deliver/Pick/ReopenPoint`、捕获丢失/Alt-Tab/右键重开/隐藏运行。`--ui-shot` 224 checks 不变；`main.c` 的 `WM_*` 代码行 94 不变；全套 30/30 绿（43.4 s）。定向：`context-menu-check`、`window-leak-check` 绿 |
| P4d-2 对话框 popup | 完成（2026-11-16）：`ui_dialog.c` 收成纯内容（`uiDialogInit/Measure/Paint/Pointer/Key`，`UiDialogAction` 三态），窗口过程/类/`CreateWindowEx`/capture/focus/上屏/`platform_win32.h` 过渡 include 全部删除，`ui_dialog.h` 不再 include `<windows.h>`；载体复用 P4d-1，新增 `platformWorkAreaForWindow`；编排新增 `shell_dialog.h`（`shellDialogShow/Cancel/Deliver`、`UI_DIALOG_MSG_DONE/CLOSE`）。`ui_dialog.c` 边界符号 18 → 0，`boundary-check` 上限改 0；`--ui-shot` 224 checks；全套 30/30 绿（41.6 s）；`shell-api-check` 的 dialog 路径绿 |
| P4d-3 标签搜索 popup | 完成（2026-11-16）：`ui_tabsearch.c` 收成纯内容（`uiTabSearchPaint/Size/Origin/Pointer/Tick/TakeDirty`），窗口过程/类/`CreateWindowExA`/capture/timer/`SetWindowPos`/`MonitorFromWindow`/`UpdateLayeredWindow`/DIB/`ClientToScreen` 全部删除；载体补 `platformPopupCreateEx`（`WS_EX_NOACTIVATE` + `MA_NOACTIVATE`）、`platformPopupPlace`、`platformCaretBlinkMs`；编排新增 `shell_tabsearch.h`（Open/Refresh/Close/IsOpen/Surface + Key/Ime/Text/Wheel 包装、光标闪烁走 `platformTimerStart`+`tick`）。`ui_tabsearch.c` 边界符号 9 → 0（上限改 0），`ui/` 的 popup 窗口机制归零；`--ui-shot` 224 checks；`tabsearch-check`/`tabsearch-live-check`/`shortcut-check` 绿；全套 30/30 绿（54.6 s） |
| P5a 定时器原语 | 完成（2026-11-16）：`platformTimerStart/Stop`（`SetTimer`/`KillTimer` 的唯一壳内调用点），`main.c` 45 处 `SetTimer` + 28 处 `KillTimer` 机械替换；popup 载体加 `UiPopupOps::tick` 转 `WM_TIMER`。`main.c` 的 `WM_*` 代码行 94 不变（`WM_TIMER` switch 留给 P5b）；全套 30/30 绿（45.9 s，另有一次 `newtab-slot-check` 日志读取竞态，重跑绿） |
| P5b-1 `WM_TIMER` 翻译 | 完成（2026-11-16）：`ShellPlatformOps::tick` + 平台在 `message` 之前拦 `WM_TIMER`；`main.c` 的 `case WM_TIMER:` 与 320 行 body 收进 `shellWindowTick()`（`wParam`→`id`）。棘轮 94 → 93（`boundary-check` 上限同步降）；全套 30/30 绿（42.5 s） |
| P5b-2 探针/handoff | 未开始（`handoffProbeMain`、`EnumWindows` 钩子、`AGB_TEST_*` 归属拆分、`--ui-shot` 独立成文件） |

## 恢复指引

1. `git status --short` + `git log --oneline -5`，确认工作树只含本任务改动。
2. 读 `docs/design-platform-boundary.md` 的事件契约与职责边界。
3. 从进度表第一个“未开始”的片继续；每片完成后更新本表并提交。
