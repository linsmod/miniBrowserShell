# browsershell — Agent 入口

MiniShell 是 miniblink 132 的桌面浏览器外壳（`src/` 下的 `agave_webview_*` 适配层 +
引擎无关的自绘 UI）。本文件只放**测试纪律**和**最容易踩的坑**，功能说明见 `README.md`。

## 提交纪律

**每轮改动编译通过、headless 检查通过后，直接提交**（用户明确要求"下次改了记得提交"）。
仓库根在工作区顶层（`git -C <repo> status`），不要在 `%TEMP%` 里做临时仓库。
提交信息用英文、写清"改了什么 + 为什么"，一个主题一条，不要攒一堆无关改动。

## 测试纪律（最重要）

**所有测试都必须是 headless probe，绝不碰桌面。** 这是硬性要求，不是偏好：

1. **不启动 GUI 壳做测试**。`minishell.exe --probe <url> --eval "probeExit(...)"`，退出码是权威判据
   （0 OK / 1 usage / 2..4 超时或无 exit / 5 加载错误 / 6 空文档）。
2. **不移动真实鼠标、不 `SetForegroundWindow`、不抓桌面截图**。`SetCursorPos` / `mouse_event` /
   `SendInput` / `CopyFromScreen` 一律禁止：用户随时在用桌面，这些操作会抢他的指针和焦点。
3. **需要像素**用 `tools/screenshot.ps1`（= `--probe --shot`，抓控件自己的 mirror buffer，
   窗口从不 `ShowWindow`）。能用数字判断的就不要截图。
4. **需要看 UI 渲染**用 `--ui-shot`（chrome 离屏渲染），不要开窗口。
5. **UI 相关测试偶发失败必须二次确认**：用户可能正在操作桌面影响结果；连续两次才算失败。
6. **测试脚本放 `tools/`，不要放 `%TEMP%`**；高频使用的沉淀成可复用脚本。
7. **测试要快**：新增用例尽量 < 15s，本地文件页不要用大 `--wait/--settle`。
8. **能力缺口要如实记录**：某些行为（真实右键、焦点转移、宿主覆盖窗口）在 probe 里测不到，
   要么加探针能力，要么明确写"只能人工验证"，不要假装测过。
9. **隐藏运行不得把窗口放到桌面上**：测试跑在用户的桌面上，菜单、对话框、状态气泡、元素标记、
   标签搜索这些 overlay 在 `AGB_SHELL_HIDDEN` 下只构建 surface、由消息驱动，绝不 `ShowWindow`
   （统一走 `uiHiddenRun()`，`src/ui_theme.h`）。`tools/window-leak-check.ps1` 采样
   `EnumWindows` 断言该进程可见顶层窗口为 0；新增 overlay 时要接同一个开关。

## 现有工具

**全套回归：`pwsh -File tools\test-all.ps1`**（31 个 headless 脚本并行，`-Jobs` / `-Only` / `-List`；2026-11-16 实测 `-Jobs 6` 约 42–60 s 全绿，取决于同批 `zoom-check` 与机器负载）。每个脚本有自己的日志 `<exe>\logs\<script>.log`（`AGB_LOG_FILE`，由 `test-all` 设置），不再共用一个 `shell.log`。新增脚本时把它加进 `test-all.ps1` 的 `$suite`。

| 脚本 | 用途 |
|---|---|
| `tools/probe.ps1` | headless 探针：`-Url -Eval -EvalFile -Inject -Wait -Settle -Timeout [-PassThru]` |
| `tools/screenshot.ps1` | headless 截图：`--probe --shot [-Rect x,y,w,h]` |
| `tools/inspect-check.ps1` | 元素标记（inspect）页面半边的回归：注入内嵌的 `inspect.js`（exe 旁同名文件可覆盖），断言上报的 rect |
| `tools/inspect_hang.ps1` | 卡死时挂 cdb 抓全部线程栈（只读，摘下后恢复） |
| `tools/layered-dib-check.ps1` | 验证 `UpdateLayeredWindow` 的硬性条件：源 DC 里必须还选中着那块 DIB（未选中 → 失败 err=31） |
| `tools/settings-check.ps1` | `minishell://settings` 的双向协议回归：页面请求 → 宿主回值 → 断言主题/搜索引擎/缩放/版本/下载目录都到位；版本半段是指向 GitHub commit 的链接（tag/unknown 退到项目页，`-dirty` 不进 URL），链接用强调色、和构建时间同一行 |
| `tools/zoom-check.ps1` | 页面缩放真的放大页面：每个 zoom 的着色高度 = 40px × zoom × 显示缩放，右边缘不被裁；dpr/innerWidth 仍按显示缩放 |
| `tools/dlserver.ps1` | 下载/新窗口回归用的本地 HTTP 服务 |
| `tools/hangserver.ps1` | 只 accept 不响应的 TCP 服务，用来触发"加载永不提交"和导航守卫 |
| `tools/navguard-check.ps1` | 导航守卫销毁在途控件（请求随后失败）不再把引擎带崩：隐藏壳 + 6 秒后关闭服务端，12 秒仍存活 |
| `tools/repro-destroy-inflight.ps1` | 只依赖 `mb132_x64.dll` 的最小复现（给引擎作者）：在途请求时 `mbDestroyWebView` → 6 秒后服务端关闭即 AV |
| `tools/offscreen-probe.ps1` | 非控件（离屏）集成探针，只依赖 `mb132_x64.dll`，宿主窗口始终隐藏：`-Case basic\|input\|resize\|nohwnd\|autodraw\|dpi\|scale`，验证 `mbCreateWebView` + 绘画回调 + `mbFire*Event` 全链路，见 `docs/arch-mb-offscreen.md` |
| `tools/crash-report-check.ps1` | 崩溃报告要带项目地址、`mb132_x64.dll` SHA-256、脱敏启动参数/环境、**自己的文件名**（`Report <名字>.txt`，只有基名），且不能泄露启动 URL 或路径 |
| `tools/newtab-check.ps1` | 新标签页：默认引擎与百度 `tn=` / Google `client=` 归属参数、内嵌 logo 水印、顶部对齐、浅/深色背景（`AGB_NEWTAB_THEME=dark`） |
| `tools/newtab-open-check.ps1` | 打开新标签页（handoff `--new-tab`，同 Ctrl+T）不能崩：隐藏壳 + 等 2 秒仍存活 |
| `tools/tabsearch-check.ps1` | 标签搜索：加载中不被伪 `WM_ACTIVATE(WA_INACTIVE)` 关掉；`AGB_TEST_TABSEARCH_ACTIVATE` 走弹窗自己的键盘路径激活第 3 项，断言切到 index=2（同 URL 的标签也能区分）且关闭后按钮状态重置；过滤框是共享的 `UiTextEdit`——`AGB_TEST_TABSEARCH_KEYS`（WM_CHAR）/ `_BACK`（VK_BACK）/ `_COMPOSE`（IME 提交）依次把 query 推到 `zz → z → zab` |
| `tools/tabsearch-live-check.ps1` | 打开的标签搜索列表要跟着标签变化：`AGB_TEST_TABSEARCH` + `AGB_TEST_EXTRA_TABS` 开 3 个标签，`AGB_TEST_NEW_TAB_MS` 再开一个，断言日志从 `open (tabs=3)` 跟到 `refresh items=4`（`AGB_TEST_TABSEARCH_SHOT` 可把弹窗自身的 surface 存成 PNG） |
| `tools/settings-restore-check.ps1` | 恢复会话时排在后台的 `minishell://settings` 也能拿到动态数据：临时 profile 写 `restore=1` + settings/文件页两行 session，隐藏壳断言后台请求被回答且 `delivered` 计数达到整组 |
| `tools/favicon-check.ps1` | favicon：`--ui-shot --ui-favicon` 解码并画出真实 PNG/ICO（断言 tab 像素），本地 HTTP 页面验证"页面报 icon URL → `agave_webview_fetch` 走引擎网络栈 → 解码落到 tab"，同一 profile 断网重启验证缓存图标，`AGB_TEST_CLOSE_TAB_MS` 验证下载中关标签不崩 |
| `tools/startup-check.ps1` | 启动时设置：新标签页 / 继续上次会话 / 打开指定网页（多个），以及旧 `restore=`/`home=` 的迁移：每个 case 独立 profile，隐藏壳断言 `tab create` 的 URL |
| `tools/last-tab-close-check.ps1` | 关掉最后一个标签会关闭窗口（单窗口即退出）：隐藏壳 + `AGB_TEST_CLOSE_TAB_MS`，断言进程 0 退出、日志有 close 路径、无崩溃报告 |
| `tools/newtab-slot-check.ps1` | 新标签页落在最右侧：关掉最左标签留下空槽后，`Ctrl+T` / `+` 走的 `createTab` 必须建在最右槽位 +1 而不是填空洞（满槽时退回旧规则）；`AGB_TEST_CLOSE_TAB_MS` + `AGB_TEST_NEW_TAB_MS` 驱动，隐藏壳 |
| `tools/null-engine-check.ps1` | 视图后端开关（`src/view_backend.h`）+ NullEngineOps（`src/null_view.c` → `nullengine.dll`）：`AGB_SHELL_NULL=1`、保存的 `engine=null`、旧的 `engine=offline`、`engine=engine` 四种情况，断言隐藏壳存活、**页面窗口数为 0（null）/ 1（engine）**、`backend dll:` 加载行、DLL 的 `null engine:` 调用日志、以及 `AGB_TEST_NULL_DUMP` 把页面表面渲染成 PNG（>5KB）。null 引擎是一张独立的 45 项函数表 DLL（导出 `agave_view_ops()`），拥有自己的 framebuffer；页面是一块品牌面板 + 外壳调用视图 API 的记录，`AGB_SHELL_BACKEND_DLL=<path>` 可换成任意后端 DLL |
| `tools/address-uiedit-check.ps1` | offscreen 文本字段（null 引擎；字段始终启用，`AGB_SHELL_UI_EDIT` 已无实际作用）：七个 case——地址栏输入替换并 `navigate (enter)`；点 pill 右端再输入 `Z`（点击换算 caret）；`AGB_TEST_UI_EDIT_DRAG=1` 从 pill 左侧拖到右侧（`uiTextEditDrag` → `measurePrefix`，曾崩 GDI+ 的路径）后仍能提交；`AGB_TEST_UI_EDIT_COMPOSE=abc` 走 IME 合成提交；`AGB_TEST_UI_EDIT_PASTE` 用进程内剪贴板验 Ctrl+V（不碰系统剪贴板）；`AGB_TEST_UI_EDIT_RIGHTCLICK=1` + `AGB_TEST_MENU_PICK=62` 验地址栏右键菜单 Paste；查找框 `AGB_SHELL_FIND=1` + `AGB_TEST_FIND_TEXT=alpha` 边打边搜并 `find text='alpha' forward=1`（该行带 pid） |
| `tools/tab-close-slide-check.ps1` | 点 X 关闭后宽度冻结、右侧左移（下一个 X 落到鼠标下），指针离开 tab 条后重新压缩：`AGB_TEST_CLOSE_CHIP` 合成鼠标位置，`--ui-shot --ui-close-slide` 锁几何 |
| `tools/tab-slide-defer-check.ps1` | 关闭/滑动动画进行中指针离开 tab 条：重排要等几何动画结束，解冻重排自身前 200ms 位移为 0（`uiAnimRectTargetDelayed`，不额外起定时器）；先删 tab、后解冻重排，`AGB_TEST_SLIDE_LEAVE_MS=40` 在 150ms 动画里触发离开 |
| `tools/shortcut-check.ps1` | 快捷键表（`src/ui_shortcut.h`）按精确掩码派发：`AGB_TEST_KEY` + `AGB_TEST_MODS` 强制一次合成按键的修饰键掩码（不动真实键盘），断言 `ctrl+T` 导航到 `minishell://newtab`、`ctrl+shift+A` 开标签搜索、`ctrl+A` **不**开、`ctrl+shift+T` 恢复刚关的标签 |
| `tools/shell-api-check.ps1` | 视图侧主机服务表（`ShellHost`）+ SQLite 存储：旧 `history.txt`/`bookmarks.txt`/`session.txt` 首次导入、容器键只读、`query/action/res` 可用、重启后历史与书签仍在；下载记录落库——完成的任务重启后 `state=2`，被杀的进程留下的 `Downloading` 行重启后变 `Interrupted (5)`；`panel(downloads)`、`popup(kind/ms)`、带子菜单的 `menu`；页面通用动作路由（下载页按钮的 `host:action:`，`AGB_TEST_HOST_ACTION` 驱动） |
| `tools/backend-abi-check.ps1` | 后端 ABI 守卫：现场用 `cl` 编译 `tools/backend-abi/old_abi.c`（45 项、声明 `abi_version=1` 的表）当 DLL，断言被拒绝、日志说明原因、回退内置引擎、标签仍能建、无崩溃报告（旧表被调用第 46 项 = 真实崩溃） |
| `tools/engine-active-check.ps1` | 引擎菜单/启动日志显示的是实际生效的后端（不是偏好值）：坏 DLL 被拒后回退内置引擎时 `view backend: engine (built-in, selected backend refused: …)`、`engine menu: active=builtin check=builtin`；null 后端 / 内置引擎时各自 checked，不误报 refused |
| `tools/agave-internal-page-check.ps1` | 外部后端能显示内部页：用 `build-msvc\Release\agaveengine.dll` 跑 `minishell://newtab`/`downloads`，断言 `internal page … len=`（走了 `host->res()`）、页面脚本真的执行（`__agb_newtab_get__`）、表面 dump 不是空占位帧；DLL 不在就 SKIP。`minishell://settings` 是引擎侧崩溃，见 `issues/agave-settings-page-av.md` |
| `tools/agave-assets-check.ps1` | agave 运行时脚本强制校验：`Release\agave\`（或 exe 旁）的 `prelude.js`/`polyfills.js`/`internal.js` 必须存在且非空；临时宿主目录缺 `prelude.js`、或只缺 `internal.js` 时后端必须被拒（`cannot run: missing or empty …`）并回退内置引擎；正常隐藏运行不得出现 `[agave] … not found` / `without the window prelude` 警告 |
| `tools/window-frame-check.ps1` | 页面只让出 1-2px 的外壳条（控件跨线程，不能把命中测试交回）：隐藏壳里断言页面四周内缩 1..6px、外壳边缘 `WM_NCHITTEST` 返回 `HTLEFT/HTBOTTOM`、内容区 `HTCLIENT`，页面自身边缘仍回 `HTTRANSPARENT` |
| `tools/context-menu-check.ps1` | 三处上下文菜单（标签条 / 页面 / 元素标记）非模态：`AGB_TEST_TAB_MENU=<index>`、`AGB_TEST_PAGE_MENU=1`、`AGB_TEST_INSPECT_MENU=1` 从消息循环开菜单，`AGB_TEST_MENU_PICK=<id>` 让 `shellMenuPick`（`shell_menu.h` 的编排侧）走一次真实的选择路径（不动鼠标），断言 "open → after open → choice" 顺序以及复制标签 / 新标签打开链接 / 退出标记的结果 |
| `tools/window-leak-check.ps1` | 隐藏运行不得把窗口放到桌面上：`AGB_TEST_SHELL_MENU` + `AGB_TEST_SHELL_DIALOG` 开菜单和对话框，采样 `EnumWindows` 断言该进程可见顶层窗口为 0，日志必须含 `menu popup: off-screen run` / `dialog popup: off-screen run` |
| `tools/page-input-check.ps1` | 壳窗口收到的输入真的进了页面：`AGB_TEST_PAGE_CLICK` + `AGB_TEST_PAGE_KEYS` 往壳窗口 Post 一次 content 中心的点击和两个 `WM_CHAR`，日志要有 `page input: mouse/key ...`（转发），页面自己的监听器再经 `host:report:pageinput` 回报 `page input landed: click/keypress` |
| `tools/page-layer-check.ps1` | 页面是壳背板里的一层：红色页面 + `AGB_TEST_SHELL_DUMP`，PNG 中心必须是页面像素、工具栏区不能被页面覆盖，日志 `test: shell surface WxH ... ok=1` |
| `tools/find-layer-check.ps1` | 查找条是壳背板上的图层：纯绿页面 + `AGB_TEST_SHELL_DUMP`，查找条关闭时 content 区非页面采样为 0，`AGB_SHELL_FIND=1` 打开时数千个（卡片确实画进了背板） |
| `tools/lite-unit.ps1` | lite 壳（`minishell2.exe`）的纯模型单元测试：`--unit` 跑 `app_tabs` 的槽位/激活/关闭/循环规则，无窗口、无引擎。lite 壳没有 probe/`--ui-shot`/`AGB_TEST` 钩子，也没有 UI 级测试 |
| `tools/gen-shell-version.ps1` | 构建前生成 `build-msvc/generated/shell_version.h`（tag 或 6 位 commit，脏树加 `-dirty`） |

崩溃链路（报告 → 崩溃页）可以 headless 验证，不要开窗口：
`AGB_TEST_CRASH=1 AGB_CRASH_POPUP=0` 写 `agb_crash_test_<时间戳>.txt`（用户运行是
`agb_crash_<时间戳>.txt`，永不混用），崩溃页只在真正未处理的异常上弹，headless 运行
（probe / `--ui-shot` / `AGB_SHELL_HIDDEN`）只往 stderr 打 `[crash] report: <路径>`；
`AGB_SHELL_HIDDEN=1 AGB_CRASH_PAGE_SAVE=1 minishell.exe --crash-page <report>` 渲染崩溃页、
把 HTML 存到 `%TEMP%\MiniShell-crash-page.html` 后自动退出。报告必须保持无隐私
（模块名/偏移，不要路径和 URL）；崩溃页是独立进程，因为它可能正是坏掉的那部分。

报告头部有一行 `Report <文件名>.txt`（只有基名，`crashReportWrite()` 把即将写入的路径
交给 `crashReportFormat()`）：贴出来的栈能直接对上磁盘上哪个文件。
第三方 DLL 的 PDB（例如 `libagave.pdb`/`antjsb.pdb`）放到 exe 旁或 `_NT_SYMBOL_PATH`，
对应帧就会从 `libagave.dll+0x...` 变成 `函数名 (源文件:行)`——这样把栈交给对方团队时
不用他们再复现。

## 引擎侧已知坑（会静默失败）

- **视图没有窗口，页面是壳背板里的一层**：引擎用 `mbCreateWebView()`（不建控件窗口），帧在
  `mbOnPaintUpdated` 里拷进 view 自己的 DIB；`agave_webview_hwnd()` 返回 NULL，
  `agave_webview_paint_to()` 把 DIB 交给壳，`paintShell` 按 `chrome->content` 合成
  （`paintPageLayer`）。输入不再走窗口：壳把自己收到的鼠标/键/IME 经
  `agave_webview_input_mouse/_key/_ime`（ABI 3）交给 view，`input_capture`（inspect）也在这条路径里。
  鼠标与键盘都已经过平台层（`docs/task-platform-boundary.md` P3a/P3b）：`platform_win32.c`
  把 `WM_MOUSE*` 翻成 `UiPointerEvent`、把按键翻成 `UiKeyEvent`（`UiKey` 是**物理键**，
  对齐 `KeyboardEvent.code`：小键盘 `+` 与主键区 `=` 是两个键），业务与 `ui/` 只见事件。
  view 仍然要吃 Win32 参数，所以"事件→view 参数"也归平台（`platformPointerToView`/
  `platformKeyToView`），键表一张、双向查，所以这一路无损。IME 还是原来的消息路径（P4）。
  后端内部仍有一个 **message-only** 窗口（`MiniShellViewHost` 类，父 `HWND_MESSAGE`）接引擎投递的回调，
  它永远不可见。`AGB_TEST_FB_DUMP=<png>` 存 view 的 DIB，`AGB_TEST_SHELL_DUMP=<png>` 存合成后的壳背板。
- **overlay 也是层，没有窗口**：查找条卡片、状态气泡、inspect 标记由 `paintOverlays()` 画在页面层
  之后（B7 P3）；它们的“显示/隐藏/移动”只是 invalidate 对应矩形。菜单、标签搜索、对话框要能超出
  客户区，仍然是 owned popup 窗口，但窗口是**载体**而不是组件（P4d）：`ui/` 只画进载体给的 ARGB
  位图并收事件，窗口过程/capture/focus/上屏在 `platform_win32.c` 的 popup 适配里，开/关与完成回调
  在壳侧（`shell_menu.h` / `shell_dialog.h` / `shell_tabsearch.h`）。见
  `docs/task-platform-boundary.md`、`docs/design-platform-boundary.md` §7。

- `mbSetContextMenuEnabled(FALSE)` 时引擎**吞掉**右键，`WM_CONTEXTMENU` 不会送到宿主；
  右键菜单从控件自己的 `WM_RBUTTONUP` 触发（`mb_view.c`）。
- `mbInit(NULL)` 不读 Windows 代理；`mb_view.c` 用 `WinHttpGetIEProxyConfigForCurrentUser` 显式喂给引擎，
  否则强制代理网络下所有导航静默无响应。
- 首次导航提交前不能 `mbReload`（会丢掉在途加载且不重发）。
- 引擎与宿主的 `on_message` 回调在 blink 线程，必须 `postEvent` 到自己窗口再在 UI 线程处理。
- 页面里的覆盖层会撑出滚动条；元素标记改由宿主窗口绘制（`ui_inspect.c`），
  页面只上报 `getBoundingClientRect()`。标记窗口只画那个框，元素信息显示在左下角状态气泡
  （`updateStatus`）：贴着元素画标签会被元素自身尺寸裁掉，1x1 的元素等于什么都看不到。
- **`mbSetZoomFactor(f)` 会把缩放画两次**：实测 40 CSS px 的条在 125% 屏上，f=1.25 时
  dpr 报 1.25 但着色 62px（1.5625），页面比窗口大、右/下被裁；f=1 还会把显示缩放丢掉。
  页面缩放因此改成注入 CSS `zoom`（`mb_view.c` 的 `viewApplyEngineScale`），dpr/innerWidth
  保持显示缩放，页面只放大一次。`tools/zoom-check.ps1` 锁的是这个行为。
- **文档 ready 前不要排队脚本**：`agave_webview_post_message` / `mbRunJs` 打给一个还没导航的新控件，
  会在引擎换文档后执行到死 frame，崩在 `mb132+0x2508e3`（read 0）。用
  `agave_webview_has_document()` 判断，等 document-ready 再发；新标签页的主题推送踩过这个坑
  （`createTabIn` 先激活标签、后导航，主题消息在那时没有接收方）。
- **请求在途时 `mbDestroyWebView` 会崩**：销毁一个还在导航的控件后，网络完成回到已释放的
  webview，引擎在 `mb132+0x5e666f` 读 `[0xF0]`（read 0）直接 AV；导航守卫"销毁并立即重建"
  正好踩中（`tools/hangserver.ps1 -CloseAfterMs` 可 6 秒稳定复现，
  `tools/repro-destroy-inflight.ps1` 是只依赖 DLL 的最小复现）。提前
  `mbStopLoading` 或 `mbNetCancelRequest` 都**不能**让提前销毁变安全；必须等终止回调：
  已提交的加载等 `mbOnLoadingFinish`，从未提交文档的加载等 `mbOnLoadUrlFail`
  （失败发生在 socket 关闭后十几毫秒）。适配层的 `agave_webview_destroy` 因此在途时
  隐藏控件、等这两个回调之一再真正销毁（`destroyPending` + `MBV_EV_FINALIZE`）。
- **webview 上方不要放任何窗口**：哪怕是一个 1/255 alpha 的分层子窗口，只要盖在页面控件上，
  resize 后页面就不再重绘（停在旧帧）。
- **`UpdateLayeredWindow` 的源 DC 里必须还选中着那块 DIB**：先把 bitmap `SelectObject` 还原再调用，
  会失败并返回 err=31（`ERROR_GEN_FAILURE`），窗口就"消失"了（状态泡泡踩过）。
  `tools/layered-dib-check.ps1` 可以把这条规则单独复现：选中=成功，未选中=31。
- **layered child 不可用**：本机对 `WS_CHILD + WS_EX_LAYERED` 调 `UpdateLayeredWindow` 返回 87，
  只能做成 owned popup（创建时带 `WS_EX_LAYERED` 的 popup 是正常的）。
- **页面消息的 active-tab 闸门只该拦“动作”**：`onPageMessage()` 曾把所有非活动标签的消息直接丢掉。
  恢复会话时后台的 `minishell://settings` 只在 `boot()` 里请求一次，于是永远空白、手动 reload 才回填。
  现在只读请求（`__agb_settings_get__` / `__agb_newtab_get__`）按"请求它的标签"回答，动作类仍只认活动标签；
  `settingsSendAll()` 把实际投递数打到 `settings: values sent delivered=N`（`agave_webview_post_message`
  现在返回是否投递），`tools/settings-restore-check.ps1` 锁这个行为。
- **`mbOnNetGetFavicon` 是空实现**：DLL 里只把回调和参数存下来，页面加载既不请求 icon 也不会回调
  （本地页面 + `<link rel=icon>` 实测：服务端只收到 `/page.html`；公版源码 `MbnetApi.cpp` 里就是
  `not impl`）。favicon 由外壳自己取：load 完后页面用 `agavePostMessage` 报 `<link rel=icon>` 的 URL，
  宿主用 `agave_webview_fetch()`（内部 = `mbNetCreateWebUrlRequest` + `mbNetStartUrlRequest`，
  走引擎的代理/cookie/TLS）下载，`/favicon.ico` 兜底，`ui_favicon.c` 用 WIC 解码。
  原始字节按页面 URL 存在 `<profile>/favicons/<hash>.bin`：建标签/提交 URL 时先读缓存，
  还原会话不用等网络就能显示图标；加载完成后仍会刷新并覆盖缓存，解不出来的缓存文件直接删掉。
- **`mbNetCreateWebUrlRequest` 的 mime 不能传 NULL**：`mbNetCreateWebUrlRequest(url, "GET", NULL)`
  在引擎里直接 AV（本机 0xc0000005，栈在 mb132 内）；必须给一个真实 mime（如 `"image/png"`）。
  回调在 loader 线程，body 要自己攒起来再 `postEvent` 回 UI 线程。
- **`mbOnDocumentReady` 对普通快速页面可能根本不触发**：`docReady` 只由这个回调置位，页面就会
  缺 prelude（`agavePostMessage`、find/inspect 辅助函数全没有）。所以 loadingFinish 时若还没
  `docReady`，补一次 prelude 注入。
- **`mbNetStartUrlRequest` 返回的是 1，不是 request id**：导出函数最后就是 `mov eax,1`。把它的返回值
  拿去 `mbNetCancelWebUrlRequest()` 会解引用一个不存在的 id，引擎直接 AV（`mbNetCancelWebUrlRequest+0x8`，
  关标签时 favicon 还在下载就必现）。控件销毁时不要取消，只把 job 与控件分离（`f->v = NULL`），
  终止回调自己释放；图标请求很短，且完成回调只碰 job。
- **`WH_MOUSE_LL` 钩子返回 1 会冻住鼠标**：低层鼠标钩子的返回值是"丢弃该事件"，对 `WM_MOUSEMOVE`
  返回非 0 等于把光标的移动也丢掉，鼠标就动不了了（本机实测锁死）。输入拦截必须走控件自己的消息路径
  —— `agave_webview_set_input_capture`（`mb_view.c` 的 `mbvViewProc`），光标照常移动、页面只是收不到消息。

## 构建

```powershell
# 先杀掉残留进程：正在运行的 minishell.exe 会锁住 exe，链接报 LNK1104
Get-Process minishell -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 500
cmake --build build-msvc --config Release
```

构建前会跑 `tools/gen-shell-version.ps1`（需要 `pwsh` 和 `git`），生成
`build-msvc/generated/shell_version.h`；不在 git 仓库里时版本是 `unknown`。

Release 用 `/Zi` + `/DEBUG` 构建，`build-msvc/Release/minishell.pdb` 是崩溃报告的符号：
必须在 exe 旁（或进 `_NT_SYMBOL_PATH`）。引擎没有 PDB，帧退化成最近的导出名并标 `(export)`。

**只允许 `build-msvc`，禁止另建构建目录。** 用户测试的就是
`build-msvc\Release\minishell.exe`；用 `build-check`、`build-x` 之类的目录编出来的 exe
和用户手上的不是同一个文件（时间戳、复制过去的 DLL/脚本都可能不同），测试结论就对不上。
exe 被占用时先按上面的命令杀进程，不要换目录绕开。

编译完必须确认输出行是 `build-msvc\Release\minishell.exe`，再跑 `tools/` 里的脚本（它们固定用这个路径）。

**两个目标**：`minishell.exe` 是完整壳（含 probe / `--ui-shot` / `AGB_TEST_*`，30 个 headless
测试跑它 + `lite-unit` 跑 lite 壳的模型单测）；`minishell2.exe` 是基于同一批机制**另写**的 lite 壳（窗口/chrome/页面/导航/多标签/
popup 三件，无 probe、无测试钩子，见 `docs/task-shell-lite.md`）。两者共享静态库 `shellcore`
（`platform_win32`、`ui_*`、`view_*`、`shell_store/pages/downloads/api`、`sqlite`）。lite 壳只做
纯模型单测：`pwsh -File tools\lite-unit.ps1`。旧 `main.c` 不因为 lite 壳而改动。

`nullengine.dll` 是同一个构建的第二产物（`add_library(nullengine SHARED src/null_view.c)`），
POST_BUILD 复制到 exe 旁边。外壳按 `agave_view_ops()` 加载它（`view_ops.c`），
路径取自 exe 目录而不是工作目录（测试脚本用临时目录当 cwd）。
`AGB_SHELL_BACKEND_DLL=<path>` 可以换成任意实现了该导出的后端 DLL；缺 DLL 时外壳会
在日志里写明 `backend dll: cannot load ...` 并退回内置引擎，不会白屏。

**ABI 版本必须对得上（否则拒绝加载）**：`AgaveViewOps` 仍然 49 项，尾部三项是
`set_host`、`input_mouse`、`input_key` / `input_ime`；ABI 4 给
`AgaveWebViewCallback` 追加了 `on_damage(view, x, y, w, h, user)`（后端通知宿主表面
脏区，宿主自己失效页面矩形并在 WM_PAINT 里调 `paint_to`；`w/h <= 0` 表示整页），
所以当前是 `AGW_ABI_VERSION 4`。
`agave_backend_info()` 报告的 `abi_version` 与主机不同，`view_ops.c` 直接拒绝这个 DLL：
日志写 `was built for abi N, rebuild it for abi 4`，然后退回内置引擎。这条检查来自真实崩溃
——旧的 `agaveengine.dll`（45 项）在第一个标签调 `set_host` 时读到表尾内存
（`ACCESS_VIOLATION` in `agave_webview_set_host`）；ABI 4 之后旧 ABI
的 `agaveengine.dll`（如 abi 2/3）同样被拒、`tools/agave-internal-page-check.ps1` 报 SKIP，
重建该后端后恢复。当前部署的 `dilloengine.dll` / `agaveengine.dll` 已升到 ABI 4：
dillo 从 `E:\mybrowsers\dillo-master\build-dilloengine` 构建，agave 从
`E:\mybrowsers\agave\build-zig-release` 构建（同时同步 `libagave.dll` / `antjsb.dll`）。
agave 后端还必须把 `prelude.js` / `polyfills.js` / `internal.js` 一起部署到
`build-msvc\Release\agave\`（该目录一旦存在即权威，否则 libagave 找 exe 旁；也可用
`AGB_PRELUDE`/`AGB_POLYFILLS`/`AGB_INTERNAL` 覆盖）。缺脚本时 libagave 只打警告继续跑，
页面事件系统会静默失效；`agave_engine.c` 的 `ae_check_deps` 现在强制校验这三个脚本存在且非空
（以及 `antjsb.dll`），缺失就报 `cannot run: missing or empty …` 并由外壳拒绝、回退内置引擎。
改脚本部署后用 `tools/agave-assets-check.ps1` 验证。
没有 `agave_backend_info()` 的 DLL 表长未知，主机服务会被关掉但仍可使用。
改了表项或回调结构就要升 `AGW_ABI_VERSION` 并重编所有后端；`tools/backend-abi-check.ps1`
从 `agave_webview.h` 读当前 ABI 并用一张声明 abi=1 的假 DLL 锁住"拒绝 + 回退"这条路。

**已有实测样例：** `E:\mybrowsers\agave` 的 `agaveengine` 目标（它的
`examples/shell_backend/agave_engine.c`）把 agave 引擎接成后端 DLL；构建、拷贝与缺口
记录见 `workflows/wf-attach-engine-backend.md` 与 `docs/design-backend-abi.md`。
本仓库不保存那份适配器源码，也不做跨仓库构建脚本。

**自动枚举与选择：** 外壳启动时扫描自己所在目录（`backend_scan.c`：用
`LoadLibraryEx(DONT_RESOLVE_DLL_REFERENCES)` 读导出表，不跑 DllMain、不加载依赖），
凡是导出 `agave_view_ops()` 的 DLL 都算后端；`agave_backend_info()` 可选，用于在加载时
打印 id/name/version/abi/capabilities。选择来源：`prefs.txt` 的 `engine=<id 或文件名>`
（菜单是 "Engine" 子菜单，列出扫描结果）> `AGB_SHELL_BACKEND=<id>` >
`AGB_SHELL_BACKEND_DLL=<绝对路径>` > `AGB_SHELL_NULL`/`AGB_SHELL_OFFLINE`（null 引擎）。

## 编译坑

- **别把局部变量命名为 `small`**：老 Windows SDK 的 `rpcndr.h` 里有 `#define small char`，
  `RECT small;` 会报 `C2059 语法错误:“类型”`，看起来像头文件坏了。改个名字即可。
- 绘制统计：`AGB_TEST_PAINT_STATS=1` 时每次 `WM_PAINT` 记一行
  `paint: WxH of WxH frames=… area=…`（脏区 vs 全幅）。隐藏窗口不产生 `WM_PAINT`，
  这个数字只在可见会话里有意义。

改 DLL 后重生成导入库：`pwsh -File tools\gen_import_lib.ps1`。
