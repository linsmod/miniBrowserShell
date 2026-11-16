# 设计：合成器范围（B7）

> **这是设计记录，冻结在 2026-11-15 的代码事实之上，不是现状。**
> 相关：`docs/design-input-routing.md`（B3，命中链）、
> `docs/design-surface-manager.md`（surface 栈）、
> `docs/todo-framebuffer-migration.md`（T7）、`docs/arch-mb-offscreen.md`（引擎取帧事实）。

## 1. 现状（2026-11-15 核对）

像素现在由**四类地方**各自负责，最后由 Windows 合成：

| 画面 | 谁画 | 载体 |
|---|---|---|
| 页面 | 引擎画到 `mbOnPaintUpdated(hdc, x, y, cx, cy)`，`mb_view.c:471` 拷进宿主 DIB | 每个 view 一个 DIB（`CreateDIBSection`），`MiniShellViewHost` 子窗口 `WM_PAINT` 整帧贴出 |
| chrome（标签条/工具栏/查找条/状态栏） | `uiChromePaint` 进显示列表 → GDI+ 执行器 | 壳窗口的**缓存 DIB**（`main.c:6023-6142`）：每次 `WM_PAINT` 重画整个 chrome，再 `BitBlt` 整个客户区 |
| 查找条 | 自己的子窗口 `MiniShellFindBar`，画 `uiChromePaintFindOverlay` | 独立窗口（位置手工同步 `chrome->findbar.rect`） |
| 状态气泡 | 独立 layered popup，画 `uiChromePaintStatusOverlay` | `main.c` 的 `statusBar` 窗口 |
| 应用菜单 / 标签搜索 | 各自的 layered popup | `ui_menu_host.c` / `ui_tabsearch.c` |
| 元素标记（F12） | 独立 layered tool window | `ui_inspect.c:312` |

已经具备、但没用上的两件东西：

1. **引擎给的是脏矩形**：`mbOnPaintUpdated` 带 `x,y,cx,cy`，现在只是把那个矩形
   `InvalidateRect` 出去，页面侧天然是差分的。
2. **chrome 已经有脏区**：`uiChromeTakeDirty()`（`main.c:6168`）算出最后一次鼠标事件
   改变了哪些矩形，现在只用来缩小 `InvalidateRect`，`WM_PAINT` 里仍然整幅重画。

## 2. 问题

1. **chrome 每帧全画**：状态气泡文字变化会 invalidate 整个窗口；加载时一秒多次，
   每次都要重画 1100×800 的 GDI+ 场景，只有最后那次 `BitBlt` 是必要的。
2. **页面是子窗口**：它自己收输入、自己贴帧、自己设光标；外壳想画一个“盖在页面上”的
   overlay（查找条就是这样）只能再开一个窗口并手工同步位置（B3 文档第 2 节）。
3. **合成顺序靠 z-order**：页面子窗口永远在壳的客户区之上，overlay 只能靠子窗口或
   layered popup 叠上去；带透明/圆角的叠加没有统一 alpha 处理。
4. **没有一处知道“这一帧该重画哪块”**：页面脏区、chrome 脏区、overlay 脏区在三条
   互不相干的路径上。

## 3. 目标模型

一个客户区 DIB（或等价的绘制目标），按层合成：

```
damage = 页面脏矩形 ∪ chrome 脏区 ∪ overlay 脏区
for each damage rect:
    page layer      (view DIB, 直接 copy)
    chrome layer    (显示列表，只画与 damage 相交的组件)
    overlay layers  (查找条 / 状态气泡 / 元素标记 / 拖拽指示)
blit damage 到窗口
```

约束与边界：

- **溢出客户区的 overlay 不能是层**：应用菜单、标签搜索要能盖到窗口外，它们在可预见
  的将来仍是 owned layered popup。合成器负责“客户区内的层”，popup 仍是窗口，但
  输入走 B3 的同一套 surface 栈（不再各写一套 `SetCapture`）。
- **页面不再是子窗口**：引擎帧已经落在我们自己的 DIB 里（`arch-mb-offscreen.md`），
  所以“把页面 DIB 贴进客户区”这件事本来就不需要子窗口；子窗口目前只提供输入和光标。
  收掉它以后，输入走 `uiInputHitTest()`，光标走引擎的 `mbSetCursor`/`onCursorChanged`。
- **IME 的归属变了**：现在页面子窗口有焦点，`WM_IME_*` 由它转给引擎；单窗口后 IME
  落在壳窗口，需要按“页面是否有焦点”决定转给引擎还是地址栏字段。这是 B7 最需要
  单独验证的一块，也正是 `issues/ui-edit-focus-deadlock.md` 的边界。

## 4. 分阶段

| 阶段 | 内容 | 依赖 | 收益 | 风险 |
|---|---|---|---|---|
| **P1** | chrome 按脏区重画：`WM_PAINT` 里取 `GetUpdateRect`，只重画相交组件，只 `BitBlt` 那块；页面侧保持现状 | 无 | 加载/输入时的 CPU 直接下降，可测（同一脚本的 `shell.log` 帧数/耗时） | 低：纯优化，像素必须零差异（**已实施，2026-11-15**） |
| **P2** | 页面 DIB 作为层贴进壳窗口：删 `MiniShellViewHost` 子窗口，输入经 `uiInputHitTest()` 转给 `mbFire*`，光标按引擎通知设置 | P1 + B3a | overlay 可以画在页面上；B3b 的接线点 | 中高：输入、光标、IME、焦点全在这条路径上 |
| **P3** | 查找条、状态气泡、元素标记改为同窗口图层，删 3 个子窗口与位置同步 | P2 | 少 3 个窗口和 `SetCapture`，overlay 可以任意位置/透明 | 中：命中与绘制顺序要切到 `ui_input` |
| **P4** | 菜单 / 标签搜索保持 popup 窗口，但输入与焦点统一走 surface 栈 | P3 | 收尾 B3b | 低 |

P1 是唯一可以“零行为变化、可量化”的一刀；P2 才是真正的架构变化。

## 5. 验收

P1：
- `WM_PAINT` 只重画 `GetUpdateRect` 相交的 chrome 组件，只 `BitBlt` 该矩形；
  chrome 全量重画仍保留（用于 resize / 主题切换 / 首次绘制）。
- 像素零差异：`--ui-shot` 212 条断言全绿；`tools/screenshot.ps1` 与改动前逐字节比对
  （PNG 内容同类，允许编码差异，比对解码后的像素）。
- 页面加载脚本（`newtab-check`、`settings-check`）仍绿；记录一次“整窗重画 vs 脏区重画”
  的 `WM_PAINT` 次数或耗时对比，写进 `docs/test-timing.md` 的备注。
- 实施结果（2026-11-15）：`paintShell()` 取 `ps.rcPaint` → `uiPainterClipRect` 后只
  `BitBlt` 该矩形；新分配的背板（首帧 / resize）仍走全幅。`--ui-shot` 用“只画脏区 ==
  全幅重画”的逐像素比对锁住正确性（`paint-dirty-matches-full`）。耗时对比**没做**：
  隐藏窗口不产生 `WM_PAINT`，headless 拿不到“整窗 vs 脏区”的真实数字，
  `AGB_TEST_PAINT_STATS=1` 留给可见会话统计。

P2：
- 客户区里没有子窗口；`mini` 窗口的 `--ui-shot` 仍绿；页面像素通过
  `AGB_TEST_FB_DUMP` 与改动前一致。
- 输入：点击、滚轮、键盘、IME 在**离线模式**下全部通过 headless 脚本；
  真引擎下按键问题仍按 `issues/ui-edit-focus-deadlock.md` 单独跟踪。
- 查找条窗口删除后，`address-uiedit-check` 的 find case 仍绿。
- 实施结果 P2a（2026-11-15）：先在没有引擎的那一侧落地——`NullEngineOps`
  （`src/null_view.c`，独立 45 项函数表）不建窗口、不联网，页面就是它自己的表面；
  外壳在 `paintShell` 里用 `agave_webview_paint_to()` 把它画进内容区（`tab->hwnd == NULL`
  时才画，真引擎有自己的子窗口），导航/重载/查找/缩放后由 `repaintPage()` 同步刷新。
  表面是一块品牌面板，逐条列出外壳调用视图 API 的记录——写下一个引擎的参考。
  `null-engine-check` 断言 null 0 个页面窗口、引擎 1 个，并 dump 该表面为 PNG。
  这验证了“没有页面窗口也能布局/绘制/输入”。
  实施结果 P2b（2026-11-16）：真引擎走同一条路——`MiniShellViewHost` 变成 message-only
  窗口、`agave_webview_hwnd()` 返回 NULL、`paintShell` 无条件把 view 的 DIB 合成进背板；
  指针/键/IME 经 ABI 3 的 `agave_webview_input_*` 交给 view，页面按下时外壳 `SetCapture`
  维持拖选。验收：`page-layer-check`（页面在背板上、不盖 chrome）、`page-input-check`
  （点击与按键到达页面监听器）、`window-leak-check`、`window-frame-check`（无子窗口）、
  `null-engine-check`（engine 也 0 个页面窗口），全套 28 个脚本全绿。光标形状仍是已知缺口
  （`mbGetCursorInfoType` 离屏恒 -1），真实拖选/IME 只能人工确认。
  实施结果 P3（2026-11-16）：查找条、状态气泡、inspect 标记的三个窗口删除，改为
  `paintOverlays()` 在页面层之后的绘制层；`find-layer-check` 断言卡片确实在背板上
  （关闭 0 / 打开 5295 个非页面采样）。P4 不在 `main.c` 里打补丁，改为平台边界
  （`docs/design-platform-boundary.md`）之后的输入统一。

## 6. 选项

- **A（推荐）先做 P1**：低风险、可量化，把“脏区驱动”的机制搭起来，P2 才有地方挂。
- **B 直接做 P2**：一步到位删子窗口，但要同时处理输入/光标/IME/焦点四件事，
  且当前真引擎按键问题未解，回归时很难区分“新引入”和“旧有”。
- **C 保持多窗口，只把 overlay 换成 layered popup**：立刻能画在页面上，但每加一个
  overlay 就多一个窗口和一套 `SetCapture`，与“单后端”目标背道而驰。

## 7. 若改道

- 若放弃“页面作为层”（保留子窗口）：把 P2/P3 标为不做，B3b 只剩“输入走 surface 栈”，
  需要在 `docs/todo-framebuffer-migration.md` 说明原因。
- 若先做 B8（第二后端）：P1 与后端无关，可以并行；P2 之后页面是层，第二后端
  只需要执行同一份层列表，反而更简单。
