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
| B0.2 | 显示列表：`UiPainter` 变成命令缓冲，GDI+ 执行器独立成 `ui_paint_gdiplus.c` | 完成（2026-11-14） |
| B0.3 | record 后端：命令序列可断言，几何测试迁过去 | 完成（2026-11-14，文本 dump + `--ui-cmdlist`） |
| B1 | 组件拆分（tabstrip / toolbar / findbar / statusbar / windowctrl） | 完成（2026-11-14：五个组件的布局/绘制/命中/输入/dirty 全归位，焦点环收进 `ui_ring`） |
| B2 | `UiTextEdit`：offscreen 可编辑模式，替换原生 EDIT | 完成（2026-11-15：地址栏/查找框均由 `UiTextEdit` 绘制与编辑，原生 EDIT 与相关 GDI 句柄已删除；真引擎按键偶发不送达仍见 `issues/ui-edit-focus-deadlock.md`） |
| B3 | 输入路由收归 UI 层（surface hit-test），Win32 后端压平事件 | 未开始 |
| B4 | surface + FocusManager + ring（纯逻辑，headless 可测） | 进行中（S1–S3 完成，S4a 菜单登记；S4b 去模态待专项，2026-11-14） |
| B5 | 加速器表 + 键事件管线 | 未开始 |
| B6 | 动效：`UiAnim` + 单时钟，接到 ring/surface | 进行中（hover 淡入、关闭滑动、打开/压缩、`+` 跟随，2026-11-14） |
| B7 | 合成器最小闭环（页面纹理 + chrome 列表 + 一个 overlay 层） | 进行中（P1 脏区、P2 页面成层、P3 overlay 入层完成 2026-11-16；P4 改为随平台层重做，见 `docs/task-platform-boundary.md`） |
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

## 已完成：B0.2（2026-11-14）

改动文件：`src/ui_paint_cmd.h`（新）、`src/ui_paint.c`（新）、
`src/ui_paint_gdiplus.c`（新）、`ui_theme.c`、`main.c`、`CMakeLists.txt`。

结构：

- 一个 painter 现在就是一张命令表（`ui_paint_cmd.h` 里的 `UiPaintCmd` + 文本 arena）。
  `uiFillRect` / `uiText` / `uiIcon` / `uiPaintImage` / `uiPainterClipRect` 全部只是 append。
- `ui_paint.c` 是纯录制层：不调 GDI+、不碰设备上下文。
- `ui_paint_gdiplus.c` 是执行器：遍历命令表，用 GDI+ 画；图标和 shadow 的高层命令也在这里展开。
- `uiPaintBeginHdc` / `uiPaintBeginGraphics` 仍然保持“一次 begin/end”的旧用法：内部先录、
  到 `uiPaintEnd` 再执行，所以 8 个调用点一行都不用改。
- `ui_theme.c` 只剩 token、字体、度量；painter 和图标代码整段搬走。

验证（2026-11-14，Release）：

- 构建通过，输出 `build-msvc\Release\minishell.exe`；新增 7 条 `GpSolidFill*→GpBrush*` 警告，
  与搬迁前 ui_theme.c 里同样的调用一一对应（非新增类型问题）。
- `minishell.exe --ui-shot --ui-menu`：`checks=138 fails=0`，其中新增 4 条命令表断言
  （`cmdlist-count` / `cmdlist-rect` / `cmdlist-clip` / `cmdlist-text-owned`）。
- `tools/favicon-check.ps1` PASS（走 `uiPaintImage` 命令 → GDI+ 执行）；`tab-close-slide` PASS；
  `tabsearch-check` PASS（layered graphics 路径）；`inspect-check` PASS。
- 像素结果与 B0.1 一致：原有 134 条 UI 检查全部仍然通过。

## 已完成：B0.3（2026-11-14）

`ui_paint_cmd.h` 增加 `UiPaintDump`：把命令表写成一行一条的稳定文本
（`rect 0,0,1000,600 FF3C3C3C`、`text … font=ui "…"`、`clip …`、`icon back …`）。
字体输出的是 `ui` / `small` / `address`，不输出指针或字体族名，所以同一台机器上两次构建可直接 diff。

用途不是“再写一个后端”，而是给 B1 组件拆分一个严格判据：**代码可以搬文件，命令序列不能变**。

命令行：`minishell.exe --ui-shot out.png --ui-cmdlist dump.txt [--ui-size WxH]`，
dump 与同一帧的 DIB 一一对应（示例菜单不在里面，它是单独画的）。

`--ui-shot` 新增 4 条断言：`cmdlist-nonempty` / `cmdlist-has-text` /
`cmdlist-deterministic`（同一帧画两遍，文本必须完全一致）/ `cmdlist-written`。

验证：`--ui-shot --ui-cmdlist` → `checks=115 fails=0`，dump 51 条命令。

## 已完成：B1 切片 1 — toolbar（2026-11-14）

新增 `src/ui_toolbar.h/.c`：

- `UiToolbar` 结构从 `ui_chrome.h` 搬到这里（组件拥有自己的几何），`ui_chrome.h` 改为 include 它。
- `paintAddress` / `paintToolbar` 整段搬走，签名换成 `uiToolbarPaint(const UiToolbarPaint*, UiPainter*)`；
  `UiToolbarPaint` 带 bar / theme / model / content / address_state / native_address，
  不再依赖 `UiChrome`。
- `ui_chrome.c` 里的 `paintToolbar` 只剩 12 行：填 ctx 然后调用组件。
- `startWithNoCase`、`CLAMP`、`CHROME_SHOW_PROGRESS` 跟着搬走，`ui_chrome.c` 不再有这些私有细节。

验证：`--ui-shot --ui-cmdlist` → `checks=115 fails=0`，且命令 dump 与拆分前**逐字节相同**
（`Compare-Object` 返回 IDENTICAL）。这正是 B0.3 那个 golden 的用途。

下一步切片顺序：statusbubble → tabstrip 布局 → window controls。

## 已完成：B1 切片 2 — find bar（2026-11-14）

新增 `src/ui_findbar.h/.c`：`UiFindBar` 搬过去，`paintFindBar` 改成
`uiFindBarPaint(const UiFindBarPaint*, UiPainter*)`（bar / theme / model / field_state /
native_edit / dx / dy）。`uiChromePaintFindOverlay` 只剩填 ctx + 调用组件 + 焦点环，
dx/dy 也由组件自己用。

验证：

- `--ui-shot --ui-cmdlist`：`checks=115 fails=0`，chrome 帧 dump 与拆分前逐字节相同。
- 覆盖层像素：`b03.png-find.png`（拆分前）与 `b1b.png-find.png`（拆分后）**SHA-256 相同**，
  chrome 帧 PNG 也相同。find bar 是单独画的，所以这条比 dump 更有说服力。
- 未跑其他脚本：绘制路径未变，且上述两个产物已经逐字节比对。

## 已完成：B1 切片 3 — status bubble（2026-11-14）

新增 `src/ui_statusbar.h/.c`：`UiStatusBar` 搬过去，`uiStatusBarPaint` 收
`UiStatusBarPaint`（bar / theme / status / dx / dy）。`ui_chrome.c` 里只剩 12 行填 ctx。

验证：`--ui-shot` `checks=115 fails=0`（含 `pixel-status-bubble` /
`pixel-status-alpha-corner` / `pixel-status-alpha-fill`）；chrome 帧 PNG、find 覆盖层 PNG
和命令 dump 与拆分前**全部逐字节相同**。

`ui_chrome.c` 从 1351 行降到 1165 行；剩下的是 layout、命中、焦点环、dirty 和 tab strip 组合。

## 已完成：B1 切片 4 — tab strip（2026-11-14）

`UiTabStrip` 本来就已是组件（布局/绘制/命中/鼠标都在 `ui_widgets.c` 里，chrome 只调用），
所以这一步是把它搬成独立文件，并顺手收口 favicon 的接口：

- 新增 `src/ui_tabstrip.h/.c`：槽布局、压缩规则、隐藏尾部、close slide、命中/鼠标、tab 绘制
  全部在这里。`ui_widgets.c` 从 1124 行降到 263 行，只剩 `UiButton` 和 favicon 字母片。
- `ui_widgets.h` 不再声明 tab strip；`ui_chrome.h` include `ui_tabstrip.h`。
- favicon：原来的 static `paintFavicon` 改成公开的 `uiFaviconChipEx(painter, theme, rect, icon, url, title)`，
  `uiFaviconChip` 变成它传 `icon = NULL` 的薄包装（tab search 仍用旧的）。

验证（用 stash 回到拆分前的 HEAD 生成基线，再 pop 回来对比）：

- `--ui-shot`：两次都是 `checks=115 fails=0`。
- PNG `SHA-256`：拆分前后 **相同**（`154103ED…02D763`）。
- `--ui-cmdlist`：**逐字节相同**（51 条命令）。
- 未跑其他脚本；绘制与布局路径未变，上面两项已逐字节覆盖。

## 已完成：B1 切片 5 — 布局归位（2026-11-14）

绘制归位之后，布局也跟着组件走：

- `uiToolbarLayout(bar, theme, width, top)` → `ui_toolbar.c`；`UiToolbar` 新增 `edit` 字段
  （原生 EDIT 的位置），chrome 仍把它镜像到 `address_edit`，main.c 调用点不变。
- `uiFindBarLayout(bar, theme, content, inset, visible)` → `ui_findbar.c`。隐藏时只清几何，
  保留按钮的 id/icon/visible（老代码里那条 `memset` 踩过的坑连同注释一起保留）。
- `uiStatusBarLayout(bar, theme, model, content, height)` → `ui_statusbar.c`。

`uiChromeLayout` 从 278 行降到约 45 行，只剩：窗口控制按钮的 three-rect 摆放、tab strip 调用、
content 矩形、以及三个组件 layout 调用。chrome->address_edit / find_edit 继续由 chrome 镜像。

验证：

- `--ui-shot`：`checks=115 fails=0`。
- PNG `SHA-256` 与拆分前相同（`154103ED…02D763`），`--ui-cmdlist` 51 条命令**逐字节相同**。
- `tools/tab-close-slide-check.ps1` PASS（布局 + close slide 行为）。

## 已完成：B4 第一步 — 把 ring 变成数据（2026-11-14）

新增 `src/ui_ring.h/.c`（纯逻辑）：

```c
typedef struct {
    const int* order;              /* UiPart 顺序表 */
    int        count;
    int        wrap;               /* 1 = 圈内循环；0 = 走出端点交给上层 */
    int        empty_anchor_forward;   /* 什么都没有时的起点 */
    int        empty_anchor_backward;
} UiRing;
int uiRingStep(const UiRing*, UiRingVisibleFn, void* user,
               int current, int anchor, int forward);
```

- chrome ring：7 个 stop、不 wrap、空起点为“圈外”。
- find bar ring：4 个 stop、wrap、空起点 forward=field / backward=close。
- 可见性仍是回调（按钮隐藏/禁用、find 未打开、原生 EDIT 在 offscreen 模式下不算 stop）。
- `ui_chrome.c` 的 `uiChromeFocusStepFrom` / `uiChromeFindFocusStepFrom` 各自变成 3 行，
  共用一个 `applyRingStep`（移动 + 标脏）。

顺手锁住两条以前没测过的路径：`find-ring-empty-forward`（空 ring 按 Tab → prev）、
`find-ring-empty-backward`（→ next）。旧注释声称 Shift+Tab 会落到 close，实际是 next；
新注释按实际行为写。

验证：`--ui-shot` `checks=117 fails=0`（115 + 2 条新断言），PNG SHA-256 与改动前相同，
`--ui-cmdlist` **逐字节相同**。

## 已完成：B4 第二步 — 每 surface 的焦点记忆（2026-11-14）

新增 `src/ui_focus.h/.c`：

```c
typedef enum { UI_FOCUS_SURFACE_CHROME, UI_FOCUS_SURFACE_FIND, UI_FOCUS_SURFACE_COUNT } UiFocusSurface;
typedef struct { const UiRing* ring; int last; } UiFocusSurfaceState;
typedef struct { UiFocusSurfaceState surface[UI_FOCUS_SURFACE_COUNT]; int active; } UiFocus;
```

- `chrome->focus_part` 删除，换成 `chrome->focus`；所有读写走 `uiFocusCurrent` /
  `uiFocusStepFrom` / `uiFocusClear`。
- 步进一个 surface 会把它设为 active，**另一个 surface 的 `last` 保留**；
  这就是“关闭对话框后焦点回到原处”的最小内核。
- 行为变化（有意）：chrome ring 的位置不再被 find ring 覆盖，切回去会恢复。
  现有断言不覆盖这条，所以新加了两条：`focus-surface-memory` / `find-surface-memory`。

验证：`--ui-shot` `checks=118 fails=0`（含新增两条）；PNG SHA-256 与基线
`154103ED…02D763` **相同**（这次没有保留命令 dump 基线文件，所以没有做 dump 逐字节比较，
像素一致是同一条命令序列的结果）。

## 已完成：B4 第三步 — surface 激活栈（S1，2026-11-14）

新增 `src/ui_surface.h/.c`（纯逻辑，无窗口）：

- `UiSurfaceKind`：MAIN / PANEL / POPUP / MODAL / HUD。
- `uiSurfaceOpen(m, surface, restore)`：只接受 POPUP/MODAL，重复打开返回 0。
- `uiSurfaceClose(m, surface, &restored)`：**连同它上面的一起弹**（关菜单顺带关子菜单），
  返回打开时存的 restore token。
- `uiSurfaceBlocksAccels` / `uiSurfaceBlocksMouse`：前者看声明里的
  `UI_SURFACE_BLOCKS_ACCELS`，后者只看更高层有没有 MODAL。
- `ui_focus.h` 增加 `UiFocusToken { surface, part }` + `uiFocusSave/Restore`，
  枚举扩到 CHROME / FIND / MENU / TABSEARCH，并加 `uiFocusSetRing`（S3/S4 接 ring 用）。

**还没有接到任何现有交互上**：菜单和标签搜索仍走原来的窗口路径，这一刀只落模型 + 断言。

第一次跑时 `surface-menu-blocks` 失败：我的断言把 POPUP 当成“阻断下层输入”，
实际语义是 POPUP 只处理点外关闭、不全局吞输入。改的是断言（POPUP 不阻断鼠标、
MODAL 阻断），不是实现语义。

验证：`--ui-shot` `checks=128 fails=0`（118 + 10 条新断言）；PNG SHA-256 与基线相同。

## 已完成：B4 第四步 — find 变成 PANEL surface（S2，2026-11-14）

- `ui_focus` 增加 `uiFocusActivate`。
- `uiChromeSetFocusField`：原生 EDIT 抢到键盘时同时切换 active surface ——
  查找框（field 2）→ `UI_FOCUS_SURFACE_FIND`，地址栏/失焦 → `UI_FOCUS_SURFACE_CHROME`。
- 效果：查找框聚焦期间 chrome ring 不再画（pill 自带焦点环），Tabb 回查找条时
  从它上次的 stop 继续。`UiSurfaceManager` 里 FIND 声明为 PANEL（不抢激活）。

行为差异（有意，很小）：以前查找框有焦点、chrome ring 还停在某个按钮上时，两者会同时画环；
现在 chrome 环让位。现有像素断言与基线一致（没有场景同时命中这两者）。

验证：`--ui-shot` `checks=130 fails=0`（新增 `find-field-activates-surface` /
`field-close-restores-surface`）；PNG SHA-256 与基线相同。

## 已完成：B4 第五步 — 标签搜索 = POPUP surface（S3，2026-11-14）

- `UiChrome` 拥有 `UiSurfaceManager`；init 时声明 CHROME=MAIN、FIND=PANEL、
  MENU=POPUP+BLOCKS_ACCELS、TABSEARCH=POPUP。
- 新 API：`uiChromePopupOpen/Close/IsOpen/Top`；打开时记 focus token，
  关闭只出栈（**S3 不移动焦点**，保持现状）。
- `main.c` 的 7 个关闭点统一走 `closeTabSearchPopup()`（先关窗口再出栈），
  打开成功后 push。窗口路径、所有关闭触发（点外 / Esc / Tab / Enter /
  `WM_ACTIVATEAPP` / 最小化 / 那条“忽略合成 WA_INACTIVE”特判）**一个都没动**。

验证：

- `--ui-shot` `checks=131 fails=0`（新增 `chrome-popup-stack`）；PNG 哈希未变。
- `tools/tabsearch-check.ps1` PASS（`case open: opened=1 closed=0 ignoredSynthetic=True`，
  `case activate: switched=True closed=True reset=True`）——键盘路径和合成激活守卫都还在。

## 已完成：B4 第六步 — 菜单登记到 surface 栈（S4a，2026-11-14）

四个 `uiMenuHostRun` 调用点（inspect 右键菜单、页面右键菜单、标签右键菜单、应用菜单）
在调用前后 push/pop `UI_FOCUS_SURFACE_MENU`，用调用时刻的 `g_cur` 保存 owner，
避免嵌套循环里 `g_cur` 变化后 pop 到别的窗口。**菜单仍是嵌套消息循环**，行为不变。

验证：`--ui-shot --ui-menu` `checks=158 fails=0`。

### 完整的去模态（S4b）为什么先不做

`uiMenuHostRun` 是同步 API：四个调用点都在栈上构造 `UiMenu`，拿到 `choice` 后
立刻 `switch` 执行动作。去模态要求：

1. 菜单对象和 `UiMenu` 数据活过调用（现在在栈上）；
2. 四个 `switch (choice)` 从“函数内联”搬到“主循环在菜单关闭后调用”；
3. 主循环新增“菜单在顶”分支，跳过快捷键/标签搜索预处理，只做 Translate+Dispatch；
4. 键鼠路由、`SetCapture`、reopen 行为全部重新验证。

4 个 switch 合计数百行，覆盖 inspect / 页面 / 标签 / 书签 / 缩放等动作；而现有
headless 测试只覆盖菜单的几何与模型（`--ui-shot --ui-menu`），**不覆盖真实菜单里点选一项**。
在这种覆盖率下做去模态，回归风险高于收益。

结论：S4a 先落（栈登记，零行为），S4b 需要一个专门任务文档，并先补一个
“能在 headless 下驱动真实菜单并断言选择结果”的探针，再动手。

## 已完成：B6 第一步 — 动画原语（2026-11-14）

新增 `src/ui_anim.h/.c`（纯数学，`now_ms` 是参数）：

- `UiAnimValue` / `UiAnimRect`：current / from / target / t0 / duration。
- 中途改目标**从当前值重新起段**，不跳变；缓动是 ease-out cubic。
- `uiAnimRectInts` 给绘制/命中用取整矩形。

断言（headless 步进时间，不用定时器）：`anim-eases-out`（半程已过 50%）、
`anim-monotonic`、`anim-settles`、`anim-retarget-no-jump`、`anim-rect-moves`、
`anim-rect-settles`。`--ui-shot` `checks=137 fails=0`。

### 两个发现（影响下一步选哪个动效）

1. ~~close slide 不能动画化~~ —— **这条已被推翻**（2026-11-14 用户指正）：
   不要求指点后立刻落到指针下，只要求**动画结束时**落到位。于是有了更好的分工：
   **布局照旧算目标（含 close slide 的冻结目标），绘制插值过去，命中用目标**。
   连点关闭依然很快（命中用目标），视觉上是滑过去的。见“B6 第四步”。
2. 合适的第一个消费者是 hover 淡入（按钮/标签 pill 的颜色插值，不动布局），已完成。

## 已完成：B6 第四步 — 关闭滑动改成“目标 + 插值”（2026-11-14）

- `UiTabStrip` 增加 `anim[128]` + `anim_ready[128]`：**状态变化时起动画**——
  `uiTabStripLayout(..., now_ms)` 在布局算出新状态的那一刻调用 `uiAnimRectTarget`，
  `uiTabStripTick` 只推进、不再“发现目标变了”。`now_ms` 由 `uiChromeStamp` 提供
  （`layoutAll()` 在布局前盖时间戳）。
- 绘制读 `anim`，命中/关闭键也读 `anim`（未到位不响应）。
- 分隔线、active tab 的 base flare 也跟着动画矩形走，滑动时不会“钉”在原地。
- 只有**关闭滑动**（`strip->slide` 期间）才给几何做动画。切换活动标签会改变活动宽度，
  但必须立即到位；新标签出现也一样。条条都滑会显得卡。
  断言：`tab-switch-no-anim`（切活动标签后 `anim` 必须等于 `tab`）。
- **窗口缩放直接吸附**：布局比较 strip 宽度，变了就 snap，拖边框时标签跟手。
- 任何一次布局都会 arm 帧定时器，所以键盘关闭、重排等不依赖鼠标也能动。
- 冻结语义不变：关掉一个 tab 后目标仍是“下一个 X 落到指针下”，只是现在滑过去。

验证：`--ui-shot --ui-close-slide` `checks=165 fails=0`，新增
`close-slide-anim-mid`（旧位置 → 中间 → 目标，单调）、`close-slide-anim-settles`、
`close-slide-hit-not-arrived` / `close-slide-hit-arrived`（未到位不响应、到位才响应）、
`tab-anim-resize-snaps`；普通 `--ui-shot` 141 项、PNG 与基线逐字节相同；
`tab-close-slide-check.ps1` PASS（冻结/解冻语义没变）。

残留：指针不动时，滑动结束后的 hover 不会自动重算（要等下一次鼠标移动）。
如果需要“落位后立刻高亮”，可以在动画 settle 时补一次 `refreshTabHoverFromCursor`。

## 已完成：B6 第二步 — hover 淡入（2026-11-14）

链路的完整闭环，第一个真实消费者：

- `UiButton` 带 `hover_fade`（`UiAnimValue`）；`uiButtonTick` 只在目标变化时重新起段，
  `uiButtonSnapHover` 用于非动画路径。
- `uiButtonPaint` 用 `uiColorScaleAlpha(button_hover, fade)` 画淡入；`fade >= 1` 时
  返回原色，所以**静止帧与改动前逐字节一致**。
- `uiChromeTick(now)` 推进所有按钮（工具栏 5 个、窗口控制 3 个、查找栏 3 个），
  返回“还要不要下一帧”，并把变化的按钮标进既有 dirty 并集。
- `uiChromePaint` 在 `chrome->animate == 0` 时先 `uiChromeSettle`（离屏/测试看到静止态）。
- `main.c`：真实窗口 `chrome.animate = 1`；鼠标事件后 arm 一个 16ms 的
  `CHROME_ANIM_TIMER`，`uiChromeTick` 返回 0 时自己 KillTimer。

验证：

- `--ui-shot` `checks=139 fails=0`，新增 `hover-fade-mid`（0 < 中间值 < 1）和
  `hover-fade-settles`（150ms 后回到 1 且不再要帧）。
- `--ui-shot` 的 PNG 与基线**逐字节相同**（离屏走 settle 路径）。
- `tools/tab-close-slide-check.ps1` PASS（真实窗口 + 定时器路径的冒烟）。

已知限制：标签条上的 tab hover/pill 还是瞬变（它不走 `UiButton`），下一步再动画化。

## 已完成：B6 第三步 — tab pill hover 淡入（2026-11-14）

- `UiTabStrip` 增加 `fade_tab[128]` / `fade_close[128]` / `fade_new` / `fade_search`。
- `uiTabStripTick(strip, now)` 推进这些 fade（首次使用时补 150ms 时长，因为
  chrome 是 memset 出来的零值）；`uiTabStripSettle` 给离屏路径。
- 绘制：pill 用 `uiColorScaleAlpha(tab_hover, fade)`；关闭 chip 的圆和图标颜色分别用
  scaleAlpha / `uiColorMix(text_muted, text, fade)`；`+`/`v` 两个按钮同理。
- `uiChromeTick` 里一并 tick：有条目在动就把整条 tab strip 标进 dirty 并集。
- 新增 `uiColorMix`（逐通道线性混合）。

验证：`--ui-shot` `checks=141 fails=0`（新增 `tab-hover-fade-mid` /
`tab-hover-fade-settles`）；PNG 与基线逐字节相同；`tab-close-slide-check` PASS。

残留：tab 标题颜色仍是二值切换（fade>0 就变亮），没有逐帧插值；hover 关闭 chip 时
标题和图标的变化节奏略不一致，后续可以一起插值。

## 已完成：B6 第五步 — 所有动画都由状态变化触发（2026-11-14）

- `uiButtonTick` / `uiTabStripTick` **只推进**，不再比较目标。
- 状态在哪里变，就在哪里起动画：
  - 鼠标：`uiButtonMouse` / `uiTabStripMouse` / `uiTabStripLeave` 收到 `now_ms`；
  - 模型变化：`uiChromeSync`（按钮被禁用）、`uiTabStripLayout`（tab 消失/重排）也同步目标；
  - 布局：`uiTabStripLayout(..., now_ms)` 起几何滑动。
- `now_ms` 的来源是 `chrome->anim_now`：`main.c` 在分发每个鼠标消息前、以及每次
  `layoutAll()` 前都用 `GetTickCount64()` 盖一次时间戳。**没有**往 `UiMouseEvent`
  里加字段——试过，16 个构造点一旦漏初始化就是未定义时间戳（实际踩到了），
  而“分发前盖戳”只有一个地方要维护。
- 帧定时器由 `layoutAll()` 和鼠标处理共同 arm，所以键盘关闭、模型变化也能动。

验证：`--ui-shot` 141/141、`--ui-close-slide` 165/165，PNG 与基线逐字节相同；
`tab-close-slide-check.ps1` PASS。

## 修复：hover 动画不重绘（2026-11-14）

现象：hover in 没有任何变化，hover out 反而出现/变化。

根因：`WM_TIMER` 的动画分支先调 `uiChromeTakeDirty()`，而 `invalidateChromeDirty()` 内部
**也会** `uiChromeTakeDirty()`。第一次调用把 dirty 清空了，第二次拿到空集直接返回，
于是 tick 一直在推进、**一帧都没重画**。hover in 时值从 0 涨到 1 但屏幕不动；
指针离开时走的另一条路径触发了重画，才把当时的值（≈1）画出来——看起来就像“出去才变”。

修法：定时器分支只调 `invalidateChromeDirty(hwnd)`，由它消费 dirty。
新增断言 `anim-tick-marks-dirty`：tick 必须让 `uiChromeTakeDirty` 返回非空。
真实窗口的观感需要人工确认（本任务不移动真实鼠标）。

## 动画速度（设置页）

设置页 **Display → Animation speed** 是一个连续滑块：

- 最左 = 0.10x（慢十倍），中间 = 1x，最右 = 10x（快十倍）；位置按对数映射
  （`percent = 10^(pos/100)`），所以两端的调节手感对称。
- 全局是**倍速**，不是固定时长：每个控件可以有自己的 `duration_ms`，
  `progress()` 用 `duration / speed`，所以以后给某个动画单独设更长的时长不会被打乱。
- 存 `<profile>/prefs.txt` 的 `anim_speed=`（百分比整数，10..1000），
  启动时 `uiAnimSetSpeed(v/100)`；页面上拖动立即生效并持久化。
- 滑块和数值标签包在一个 `flex:none` 的行内容器里，标签固定 `4.5em` 右对齐：
  否则 `1x → 0.10x → 10.0x` 的文本变宽会把整条轨道推来推去（拖动手感上的
  “长度跳动”）。`settings-check.ps1` 用 `getBoundingClientRect` 断言三档下轨道的
  `left/width` 不变。
- `AGB_ANIM_SLOW=N` 仍然可用：首启时等价于 speed = 1/N。

## 测试钩子：AGB_ANIM_SLOW

`AGB_ANIM_SLOW=10` 把所有动画放慢 10 倍（`ui_anim.c` 在 `progress()` 里乘系数，进程内读一次）。
用法（PowerShell）：

```powershell
$env:AGB_ANIM_SLOW=10; .\build-msvc\Release\minishell.exe
```

不设或设 1 时行为与之前完全一致；不要带着这个变量跑 `--ui-shot` 的动画断言
（它们按 150ms 的绝对时间写死，会被拉长后失效）。

## 已完成：B6 第六步 — 关闭活动标签：先切换，再收起（2026-11-14）

用户要求：关闭活动标签时**先**把选中态交给下一个，**再**让被关的那个消失；不要幽灵。

做法（延迟执行逻辑，不做幽灵）：

- `uiTabStripBeginClose(strip, index, now)`：标签**仍留在 model 里**，strip 记住
  `closing_index` 并启动 0→1 的进度。
- 绘制时只把这一个 tab 裁剪到 `w * (1 - t)`，所以看到它横向收窄；其余不动。
- `main.c` 的 `closeTab` 对**活动**标签先 `setActiveTab(下一个)`、再开始收窄、记下
  `g_closePending`，然后返回；真正的移除（销毁 webview、冻结宽度、重排）发生在
  `WM_TIMER` 看到 `uiChromeCloseFinished()` 的那一帧。
- 后台标签关闭不切换活动标签，走原路径（Chrome 行为）。
- 收窄期间 `uiTabStripHit` 跳过这个标签，避免重复触发。

断言：`close-defers-model`（收窄期间 model 里还有它）、`close-collapsing`（中间值）、
`close-finishes`（tick 只报一次结束）、`close-cleared`。

验证：`--ui-shot` 147/147、`--ui-close-slide` 171/171，PNG 与基线逐字节相同，
`tab-close-slide-check.ps1` PASS（真实窗口里三次连点关闭仍然工作）。

## 已完成：B6 第七步 — 关闭时只有右侧重排（2026-11-14）

用户指正：整行按等分重新分配会让左边的标签也变宽/移动，是错的。正确语义是
**左边完全不动，右边整体左移一格**，被关的标签原地收窄。

- `uiChromeBeginCloseTab(chrome, index, fill)` 先 `uiTabStripSlideAfterClose` 冻结宽度表，
  再启动收窄：左半部分的目标与原来完全相同（不动），右半部分的目标是“左移一格”，
  被关的标签从行里排除（不参与分配），单独按 `closing_w` 绘制。
- 右边标签的目标在关闭那一帧就确定，所以它们的滑动和收窄**同时开始**。
- 动画结束后移除标签、`uiTabStripEndClose`；冻结表继续有效（直到指针离开 strip），
  所以移除不会造成二次跳动。
- 真实关闭时不再重复 `SlideAfterClose`（那时 model 已经少了一个，会少算一格）。

断言：`close-keeps-left`（左侧 x/w 不变）、`close-shifts-right`（右侧目标左移）、
`close-defers-model` / `close-collapsing` / `close-collapsed` / `close-finishes`。

几何矩阵（`close-chip-lands-matrix`）：标签数 2/3/4/6/8 × 窗口宽 420/900/1600 ×
活动标签位置（在被关的位置 / 最左 / 最右），断言“落位后下一个 X 的坐标 = 被点 X 的坐标（±1px）”。
被关标签本身没有 X（压缩到不显示）的配置跳过——没有可点的 X，就没有“落到指针下”。
另外 `close-chip-lands-last` 覆盖关最右标签（没有右邻居，走 grow 路径）。

验证：`--ui-shot` 150/150、`--ui-close-slide` 174/174，PNG 与基线逐字节相同，
`tab-close-slide-check.ps1` 改成断言“三次关闭都是先选中下一个再收窄”，PASS。

## 已完成：B6 第八步 — 修复两处关闭交互（2026-11-14）

1. **左侧被重排的根因**：`setActiveTab()` 有一条规则“用户切换标签会结束 close slide”
   （`g_closingTab` 白名单里只有 closeTab 自己那次激活）。延迟关闭路径直接调了
   `setActiveTab`，冻结当场解除，布局回到自然等分——左边因此变宽、右边按等分移动。
   修法：延迟路径里激活下一个时同样置 `g_closingTab`，冻结得以保留。
2. **动画期间不接收输入**：收窄/滑动期间 `uiTabStripHit` 一律返回 `UI_PART_NONE`，
   连点不会命中还在路上的标签，落位后才恢复响应。
3. **关最右标签**：`fill < 0` 时延迟路径以前直接跳过（走自然重排）；现在也进入延迟路径，
   选中态交给左邻居，走冻结表的 grow 分支（剩余标签向被关标签的右边缘生长）。

验证：`--ui-shot` 154/154、`--ui-close-slide` 178/178，PNG 与基线逐字节相同；
`tab-close-slide-check.ps1` 现在要求三次关闭的 `close landed` 行里
`active == hover_close == hit`（指针确实落在 X 上）。

已知几何限制：**关最右标签时 X 不可能落在指针下**——指针在行的右端，没有任何标签在那里；
grow 只能把行撑到自然宽度上限。真实日志（4 个标签、关最右）：`chip=851 cursor=1127`。

## 已完成：B6 第九步 — 解冻也做动画（2026-11-14）

指针离开标签条、冻结解除时，行会从冻结宽度回到自然宽度；这一步原来是一次性跳变。
现在 `uiTabStripSlideEnd` 置一个一次性标志 `animate_next`，下一次布局据此把动画目标设为
自然布局（从当前冻结位置出发），于是解冻也是滑过去的，而不是瞬间跳。

其他布局（切换活动标签、新标签、窗口缩放）仍然立即到位，因为标志只由解冻设置。

断言：`close-slide-unfreeze-anim`（解冻后绘制矩形 ≠ 自然矩形）、
`close-slide-unfreeze-settles`（150ms 后收敛到自然布局）。

验证：`--ui-shot --ui-close-slide` 180/180、默认 154/154，PNG 与基线逐字节相同，
`tab-close-slide-check.ps1` PASS。

## 已完成：B6 第十步 — 新标签出现也做动画（2026-11-14）

- 布局记住上次的 used 数量（`seen_total`，初始 -1 表示“还没排过版”）。
- 本次比上次多 → 视为“新标签出现”：整个行进入动画模式，新标签从**零宽度**在自己的槽位长出来，
  同时右侧标签滑开让位。
- 首帧（启动时的初始布局）不做动画，避免开窗时所有标签一起长出来。
- 关闭标签使数量减少，不触发；恢复会话的批量创建发生在首帧，也不触发。

断言：`tab-open-anim-starts`（新标签绘制宽度 < 目标）、`tab-open-anim-mid`（中间值）、
`tab-open-anim-settles`（收敛到目标）。

验证：`--ui-shot` 157/157、`--ui-close-slide` 183/183，PNG 与基线逐字节相同，
`tab-close-slide-check.ps1` PASS。

## 已完成：B6 第十一步 — 生长方向与遮挡顺序（2026-11-14）

- **关闭**：左侧固定、右侧被裁掉（内容从右往左消失）。
- **新增**：**不固定位置**——标签矩形始终在自己的槽位上，只有宽度从 0 展开到目标，
  内容随宽度出现。位置在动画过程中不变（早先尝试过“钉住右边缘”，已撤回）。
- 新增标签按 **left | center | right** 三段处理：
  - **左帽**（左上圆角 + 左内边距）跟着移动的左边缘；
  - **中间内容**（图标/标题）按最终宽度排版，只被裁剪；
  - **右帽**（关闭键 + 右上圆角 + 右下内凹角）钉在槽位右边缘。
  所以两个上圆角、两个下内凹角都在动画里，不会在结束时“弹出来”。
- **遮挡顺序**：正在关闭的标签**最先绘制**（分隔线之后、其它标签之前），
  滑进来的标签盖住它，而不是它盖住别人。
- **正在关闭的标签不参与出现动画**：布局把它的 `anim` 标记清掉，绘制直接用
  “收窄宽度”；否则它会先走一遍 0→满宽的“出现”过渡，再开始收缩
  （现象：`[][a][ab][abc][ab][a][]`）。断言 `close-shrinks-only` /
  `close-shrinks-monotonic`。

验证：`--ui-shot` 157/157、`--ui-close-slide` 183/183，PNG 与基线逐字节相同，
`tab-close-slide-check.ps1` PASS。`tab-open-anim-*` 断言位置固定、宽度增长。

## 已完成：B6 第十二步 — 关闭时只裁切、不重排内容（2026-11-14）

用户指正：收窄时内容（padding / 图标 / 标题）跟着变，看起来像“又在生长”。

- 被关标签的**布局矩形保持原样**（`closing_rect`），只有绘制时按 `closing_w` 裁剪右侧，
  所以内容和 padding 完全不动，视觉上只是右侧被切掉。
- `closing_w` 单独记录，tick 只更新它；`tab[]` 不参与收窄。
- 裁剪需要和 strip 自己的裁剪（避开窗口按钮）叠加，绘制完会重新设置 strip 裁剪。

## 已完成：B6 第十三步 — 双击不泄露给系统（2026-11-14）

空白的标签条区域 `WM_NCHITTEST` 返回 `HTCAPTION`（为了能拖动窗口），副作用是
**双击那里会被系统当成标题栏双击而最大化**。`WM_NCLBUTTONDBLCLK` 现在对
`HTCAPTION` 也返回 0，双击不再交给 `DefWindowProc`。

验证：`--ui-shot` 159/159、`--ui-close-slide` 185/185，PNG 与基线逐字节相同，
`tab-close-slide-check.ps1` / `window-frame-check.ps1` PASS。
双击最大化这一条只能在真实窗口里人工确认（headless 无法验证 OS 行为）。

## 已完成：B6 第十四步 — 展开中标签的轮廓、底角与内容（2026-11-14）

- `88e9314`：底角 flare 原先按标签的最终矩形绘制，左下角在右侧展开时静止；现在从右锚定的
  动画矩形绘制：右角留在槽位右缘，左角跟着左缘移动，两个角都参与动画。
- `903da6b`：标签改成三部分画——背景轮廓（圆角）用动画矩形，close chip 和右圆角固定在槽位右缘，
  内容（图标、标题）按最终宽度布局后裁切。之前整块按最终矩形布局、只裁切轮廓，左圆角会到最后才跳出来。

验证：`--ui-shot` 159/159、`--ui-close-slide` 185/185，frame hash 与基线相同，`tab-close-slide-check.ps1` PASS。

## 已完成：B6 第十五步 — 连按新建标签（2026-11-14）

- `ccd6fb8`：仍在展开的标签遇到下一个标签时**取消展开**（落到当时的槽位宽度），随后和整行一起
  压缩；`+` 用独立动画矩形：关闭/滑动时跟随行移动，打开时直接到位（否则会被画在展开中的标签上）。
  没有这一步时，未跟上目标的展开动画会继续“变宽”，看起来像还在展开，只有最早那个标签在挤。
- `ab7dcfb`：新建标签（Ctrl+T / `+` / 启动页 / 会话恢复）落在**最右槽位 +1**；槽位用满时退回旧的
  first-free 规则。槽位是稀疏的、永不搬移，所以之前的“填第一个空槽”会把新标签插到邻居之间。

验证：`--ui-shot` 165 条全绿（含 `burst-open-*` 5 条：展开被取消、先回到槽位宽度、再压到新宽度、
新标签自己仍从 0 展开）；`tools/newtab-slot-check.ps1` PASS（关掉槽位 0 后新建，日志必须 `index=4`）。

## 修复：显示列表的文本指针（B0.2，2026-11-14）

`uiPaintCopyText()` 原先把所有字符串追加到一块 arena，放不下就 `realloc`；而每条已记录的命令存的是
指向 arena 的指针。arena 一旦搬家，先记录的命令就指向已释放内存——标签搜索弹窗的 placeholder、
“Ctrl+Shift+A” 和前几行标题会画成随机 CJK + `Ã`，滚动也不跟着变，因为坏的是命令里的指针，不是行。
现在文本按固定块分配（块永不 realloc），一条命令的文本指针在整帧内有效。

验证：`--ui-shot` 165/165；40 个标签的会话下用 `AGB_TEST_TABSEARCH_SHOT` 抓弹窗 surface，文本正常。

## 修复：标签搜索列表不跟随标签变化（2026-11-14）

弹窗原先只在 `toggleTabSearchPopup()` 里填一次快照，之后新建/关闭/改标题都不会更新，行里的
slot 索引可能指向已经不存在的标签。现在由 `syncChrome()`（本来就把 tab 模型快照成 UI 数据的唯一
位置）调用 `syncTabSearch()` 拉取，并且只在 tabs/title/url/recently-closed 的哈希变化时重建，
加载进度或重绘风暴不会反复重排列表。

验证：`tools/tabsearch-live-check.ps1`（弹出时 3 个标签，1.2s 后再开一个 → `open (tabs=3)` 跟到
`refresh items=4`）；`tabsearch-check.ps1` PASS。

## 已完成：B1 切片 6 — window controls（2026-11-14）

新增 `src/ui_windowctrl.h/.c`：三个标题栏按钮（min / max / close）连同几何和绘制一起搬过去。

- `UiWindowCtrl { UiButton min, max, close; }`，`UI_CMD_*` 从 `ui_chrome.h` 挪到新的
  `src/ui_command.h`（组件不能 include chrome，又要拿到按钮 id）。
- `uiWindowCtrlInit` 负责 init + `window_control`/`danger` 标记；
  `uiWindowCtrlLayout(ctrl, theme, width, strip_h)` 摆到右缘；
  `uiWindowCtrlPaint` 一次画三个；`uiWindowCtrlWidth()` 给 tab strip 的
  `right_reserved` 用，不再在 `uiChromeLayout` 里内联算 `control_w`。
- 输入（`uiButtonMouse` 派发命令）、`tickButton` 的 dirty、命中仍留在 `ui_chrome.c`：
  这一片只搬几何/存储/绘制，下一片连同 dirty 一起收口。

验证：`--ui-shot` `checks=166 fails=0`，chrome 帧 PNG 与拆分前 **SHA-256 相同**
（`95B8E12B…E70657C`），`--ui-cmdlist` 逐字节相同；
`tab-close-slide-check.ps1`、`window-frame-check.ps1` 均 PASS。

## 已完成：B1 切片 7 — 命中归位（2026-11-14）

`uiChromeHitTest()` 不再内联一堆 `buttonAt` 判断，改成按顺序组合各组件自己的命中：

- `uiWindowCtrlHit` / `uiToolbarHit`（五个按钮 + address pill）/ `uiFindBarHit`（`visible` 进门闸，
  隐藏时旧几何不参与命中）/ `uiStatusBarHit`（零矩形自然不可命中）。
- `uiTabStripHit` 本来就是组件的（带 model index 出参），保持不变。
- 判定顺序与拆分前一致：窗口键 → 标签条 → 工具栏 → find bar → 状态气泡；`buttonAt` 那种
  "visible + rect contains" 现在只用共享的 `uiButtonHit`。

验证：`--ui-shot` `checks=166 fails=0`（`hit-back` / `hit-menu` / `hit-address` / `hit-tab*` /
`hit-find-prev` / `hit-win-*` 都是走新的组合路径），chrome 帧 PNG 与基线 **SHA-256 相同**，
`--ui-cmdlist` 逐字节相同；`tab-close-slide-check.ps1` PASS。

## 已完成：B1 切片 8 — window controls 的输入与 dirty 收口（2026-11-14）

`ui_chrome.c` 里最后三处内联的窗口按钮代码搬进组件：

- `uiWindowCtrlMouse()`：三个按钮走 `uiButtonMouse`，完成的点击以 `*command` 返回
  `UI_CMD_MINIMIZE/MAXIMIZE/CLOSE_WINDOW`，chrome 只负责 `emitCommand`。
- `uiWindowCtrlTick(ctrl, now, &dirty)`：推进三个 hover 淡入，把需要重绘的矩形并进
  `*dirty`（含“淡入刚落地那一帧”也要重绘的语义），chrome 只做一次 `chromeMarkDirty`。
- `uiWindowCtrlSync / SyncHover / Snap / Leave`：enabled + 最大化/还原图标、指针状态同步、
  无动画时的 snap、以及指针离开 chrome 时的 leave（红色关闭键不再卡住）。
- 顺手把 `rectUnion` 提成公共的 `uiRectUnion()`（`ui_theme.h/.c`），组件和 chrome 共用。

验证：`--ui-shot` `checks=166 fails=0`（含 `hit-win-*`、`pixel-address-hover`、`hover-fade-*`
和窗口按钮的点击事件断言），chrome 帧 PNG 与基线 **SHA-256 相同**，`--ui-cmdlist` 逐字节相同；
`tab-close-slide-check.ps1` PASS。

## 已完成：B1 切片 9 — 焦点环（2026-11-14）

- `partRect()` 不再自己 switch 所有组件的私有矩形：各组件提供
  `uiTabStripPartRect`（含“标签槽 + 分隔线间隙”的加宽规则）、`uiToolbarPartRect`（含
  GO 用整条 pill 作为单位）、`uiFindBarPartRect`、`uiStatusBarPartRect`、
  `uiWindowCtrlPartRect`，chrome 只按 `UiPart` 分组转发。
- 画环的几何（2 DIP 内缩、圆角、2 px 描边）从 `ui_chrome.c` 收进 `ui_ring.c` 的
  `uiRingPaint(painter, theme, rect, dx, dy)`：ring 现在 = 数据 + 走位 + 画。
  哪些 part 在哪个窗口画（find 按钮只在 overlay 窗口、find field 用原生 EDIT 自己的环）仍是
  chrome 的组合知识，留在 `paintKeyboardFocus`。
- `chrome->dirty` 也改用公共 `uiRectUnion()`，删除 chrome 里的 static `rectUnion`。

验证：`--ui-shot` `checks=166 fails=0`（`dark-focus-ring`、`focus-ring-separate`、
`focus-ring-left` / `focus-ring-top` 像素断言），chrome 帧 PNG 与基线 **SHA-256 相同**，
`--ui-cmdlist` 逐字节相同。

B1 到此收口：接下来是 B2 `UiTextEdit`（offscreen 可编辑模式，替换原生 EDIT）。

## 已完成：B2 第一步 — 文本模型与绘制（2026-11-14）

新增 `src/ui_textedit.h/.c`：单行、offscreen、UTF-8 的文本字段。

- 状态：`char text[4096]`（UTF-8）+ `len`、`caret`、`anchor`（选择锚点）、`scroll_x`。
  **所有 caret 偏移都是字节偏移且永远落在码点边界上**，移动/删除按码点走，
  CJK 不会被切成半个字节。
- 编辑：`SetText`、`Insert`（替换选区）、`Backspace` / `Delete`（有选区删选区，否则删相邻码点）。
- 移动：`Move(dir, word, extend)`、`Home` / `End`（`extend` 保留锚点，普通方向键先折叠选区）。
- 鼠标：`IndexAtX` 用 `uiMeasureText` 量前缀宽度并取最近边界，`Click` / `Drag` 直接映射；
  滚动只在绘制时按 caret 位置调整（caret 跑出框才滚，左侧不留空）。
- 绘制：选区（field 与 accent 混合的浅色）→ 文本（或 placeholder）→ caret 竖线，
  统一 clip 在 box 内；不依赖原生 caret/HWND。

验证（`--ui-shot`，新增 12 条）：`textedit-caret-end`、`textedit-backspace-codepoint`
（删一个中文字符是 3 字节）、`textedit-backspace-caret`、`textedit-move-codepoint`
（左右按码点）、`textedit-insert`、`textedit-select-all`、`textedit-replace-selection`、
`textedit-click-left/right`、`textedit-scrolls-to-caret`、`textedit-paint-commands`、
`textedit-init-empty`。全量 `checks=178 fails=0`，chrome 帧 PNG 与 `--ui-cmdlist` 未受影响。

### B2 后续切片（计划）

- **B2.2 地址栏**：`UiToolbar` 的地址文本改由 `UiTextEdit` 绘制（`native_address = 0` 路径先把
  文本/选区/光标画对），键与鼠标先由 chrome 转发；原生 EDIT 用 `AGB_SHELL_NATIVE_EDIT=1`
  保留为回退开关，等 B2.3 之后再删。
- **B2.3 输入**：IME 合成串（`WM_IME_COMPOSITION`）画在字段内、候选窗定位用 caret 屏幕坐标；
  剪贴板 Ctrl+A/C/V/X、双击选词、拖选滚动。
- **B2.4 查找框**：同一组件替换 `g_findEdit`，删掉最后一处 `WM_CTLCOLOREDIT` 依赖。

验收标准：地址栏/查找框的文字、光标、选择、滚动、合成串全部由 UI 层绘制；Tab 环、Home/End、
剪贴板、拖选可用；`--ui-shot` 与 probe 都能断言；无原生 EDIT 时头less 仍能跑通现有脚本。

## 已完成：B2 第二步 — 词删除与 IME 合成串（2026-11-14）

- `uiTextEditDeleteWord(edit, dir)`：Ctrl+Backspace / Ctrl+Delete，有选区先删选区，否则按
  "跳过空格 + 跳过词" 的规则删一侧；CJK 汉字按非空格处理，整段算一个词。
- `uiTextEditSetComposition(edit, utf8)`：IME 正在拼的串。它不是 `text` 的一部分，绘制在 caret
  之后并带下划线，`caret` 仍停在插入点；提交时外壳先 `Insert()` 再清掉合成串。
  `SetText()` 会同时清空合成串（换页/换标签时不会残留）。
- 绘制/滚动把合成串宽度算进去，所以打字到框边时是"文字+合成串"一起滚，不会把合成串顶出框。
- 新增断言：`textedit-delete-word`、`textedit-delete-word-forward`、`textedit-composition`、
  `textedit-composition-paints`（clip + 文本 + 合成串 + 下划线 + caret + clip reset = 6 条命令，
  锁住绘制顺序）、`textedit-composition-clears`。`--ui-shot` 全量 `checks=182 fails=0`，
  chrome 帧 PNG 不变。

接下来才是接线：B2.3 让地址栏用这个模型 + 由 shell 转发按键/鼠标（原生 EDIT 先保留回退开关）。

## 已完成：B2 第三步 — 按键映射（2026-11-14）

`uiTextEditKey(edit, vk, codepoint, ctrl, shift)` 把 Win32 键映射到模型，返回
`UiTextEditAction`（NONE / CHANGED / CARET / SUBMIT / CANCEL / COPY / CUT / PASTE），
外壳照着它决定“重绘、导航、还是恢复自己的值”：

| 键 | 行为 |
|---|---|
| Backspace / Delete | 删一个码点；带 Ctrl 删一个词（`uiTextEditDeleteWord`） |
| ← / → | 按码点移动；Ctrl 按词；Shift 保留锚点（extend） |
| Home / End | 行首/行尾；Shift 保留锚点 |
| Enter | `SUBMIT`（Shift+Enter 不提交） |
| Esc | `CANCEL` |
| Ctrl+A | 全选 |
| Ctrl+C / X / V | `COPY` / `CUT` / `PASTE`——**只报告，不碰剪贴板**（剪贴板归外壳） |
| 可打印码点 | 编成 UTF-8 后 `Insert()`；控制字符（<0x20、0x7F）和没有命令含义的 vk 忽略 |

码点编码拒绝代理区（单个 UTF-16 半字符不会写出半个 UTF-8 序列）。

验证（新增 10 条）：`textedit-key-left`、`-shift-left`、`-backspace-selection`、`-ctrl-left`、
`-home`、`-ctrl-a`、`-char`（输入 U+4E2D 得到 3 字节的中）、`-enter`、`-escape`、`-clipboard`。
`--ui-shot` 全量 `checks=192 fails=0`，chrome 帧 PNG 不变。

下一步 B2.4：把这个模型接到地址栏（开关 `AGB_SHELL_UI_EDIT=1`，原生 EDIT 先保留）。

## 离线模式（offline backend，2026-11-15；已由 NullEngineOps 取代，保留作历史记录）

> 2026-11-15 之后：这个 backend 已重写为 **NullEngineOps**（`src/null_view.c`，独立
> 45 项函数表，名称 `null`，旧的 `engine=offline` / `AGB_SHELL_OFFLINE` 仍映射过来）。
> `MiniShellOfflineView` 窗口与 `mbv_create_offline` 已删除，null 引擎没有窗口，
> 页面是外壳背板里的一层，并且会把自己收到的视图 API 调用画在表面上。
> 下面这段描述的是当时的状态，不再是现状。

页面后端由 `src/view_backend.h/.c` 决定，**外壳不再直接问引擎**：

- `VIEW_BACKEND_ENGINE`（默认）：适配层的真实引擎控件（`mb_view.c`，窗口模式）。
- `VIEW_BACKEND_OFFLINE`：不创建任何引擎。每个标签是一个普通子窗口
  （`MiniShellOfflineView`），`wv` 为空，所有引擎入口在 `view == NULL / wv == NULL`
  时直接返回；标签、chrome、焦点、地址/查找字段、键鼠路径完全照常运行。
- 选择来源与优先级：`viewBackendSelect()`（来自保存的偏好）> `AGB_SHELL_OFFLINE` >
  旧名 `AGB_SHELL_NO_ENGINE` > engine。只在创建第一个视图前生效。

```powershell
$env:AGB_SHELL_HIDDEN='1'; $env:AGB_SHELL_OFFLINE='1'
build-msvc\Release\minishell.exe --userdata <临时目录> file:///<任意页面>
pwsh -File tools\offline-mode-check.ps1     # env / 保存 offline / 保存 engine 三个 case
```

**解耦点**：`view_backend.c` 不 include `mb.h`、不认识 miniblink；适配层只问
`viewBackendIsOffline()`。以后接其它引擎（或真正的离屏渲染器，见
`docs/arch-mb-offscreen.md`：`mbCreateWebView` 不建窗口、`mbOnPaintBitUpdated` 收帧）
时，在这个模块里加 backend id 与创建路径即可；下一步是把 `AgaveWebView` 的 45 个函数
收进一张 vtable，让每个 backend 只实现一张表。目前仍是"一个 `MbView` 结构 + 跳过引擎句柄"。

为什么需要它：把 `UiTextEdit` 接到地址栏时，真实控件在隐藏壳里的 focus 交接会把进程卡死
（见 `issues/ui-edit-focus-deadlock.md`）。离线模式把引擎从等式里拿掉，UI 侧可以先跑通。
注意这个模式**不能浏览**：页面不会加载，`agave_webview_*` 的加载类调用都是空实现。

## 设置：页面后端（2026-11-15）

`engine=engine|offline` 存进 profile 的 `prefs.txt`，启动时由 `viewBackendSelect()` 生效
（保存的 `offline` 优先；默认值 `engine` 时 `AGB_SHELL_OFFLINE` 开发者开关仍然生效）。

- 设置页 **Page engine** 一节（下拉：Built-in engine / Offline (no pages)），写明
  “Applies after restart”；选完只写偏好，不改当前标签的控件。
- 应用菜单 **Engine** 子菜单（当前值显示在右侧），用来在离线模式下切回去——
  离线模式没有页面，设置页打不开。
- 切换只影响下一次启动：正在运行的标签保留各自的视图。

验证：`tools/settings-check.ps1` 断言页面显示 `engine`、点选 `offline` 后页面值与宿主日志
都更新；`tools/offline-mode-check.ps1` 覆盖 env / 保存的 offline / 保存的 engine 三种启动。

## 已完成：B2.4 — 地址栏 offscreen 编辑（离线模式下验证，2026-11-14）

`AGB_SHELL_UI_EDIT=1` 时地址栏改由 `UiTextEdit` 驱动：

- 原生 EDIT 隐藏（保留为文本 holder，永不聚焦），`uiChromeSetNative(NULL)` 让工具栏用
  `address_edit` 画 pill（文本/选区/光标）。
- 点击 pill、`Ctrl+L`、Tab 环走到 address 都进 `focusAddressField()`：释放页面焦点、
  shell 窗口持有键盘、字段填入当前 URL 并全选。
- 消息循环把 `WM_CHAR` / `WM_KEYDOWN` 转给 `uiTextEditKey`：可打印字符、退格/删除、
  左右/Home/End（Ctrl/Shift 修饰）、Enter 提交、Esc 取消、Tab 离开；提交走
  `navigateActive(text, 0, "enter")`。
- 页面焦点恢复用 `PostMessage(SHELL_RESTORE_PAGE_FOCUS)` 延后一次消息，避免在字段提交的
  调用栈里直接 `SetFocus` 控件。
- 合成串与剪贴板：`WM_CHAR`/`WM_KEYDOWN` 里的 Ctrl+C/X/V 直接落到 shell 的
  `clipboardWriteText` / `clipboardReadText`（CF_UNICODETEXT），剪切复用
  `uiTextEditDelete()`；鼠标在 pill 内按下按 `uiToolbar.edit` 的文本框换算成 caret 位置，
  拖动扩选，`Shift+点击` 保留锚点，点在 pill 外则关闭字段并继续正常点击处理。
- 还没做：IME 合成串（`uiTextEditSetComposition` 已有模型与绘制，缺外壳的 WM_IME_* 转发）。

- IME：字段激活时 shell 窗口持有键盘，`WM_IME_STARTCOMPOSITION/COMPOSITION/ENDCOMPOSITION`
  在消息循环里转到 `addressFieldIme()`：`GCS_COMPSTR` 用 `uiTextEditSetComposition()` 画下划线
  合成串，`GCS_RESULTSTR` 提交时才 `Insert()`；候选窗用 `ImmSetCompositionWindow(CFS_POINT)`
  锚在 caret 的屏幕位置（`uiTextEditCaretX()` = 量到的前缀宽 - 滚动偏移）。
  无 IME 的 headless 用 `AGB_TEST_UI_EDIT_COMPOSE=<ascii>` 走同一条
  `addressFieldComposition()` 路径。
- 还没做：双指手势/触控选择、地址栏自动补全（历史/书签）。

验证：`tools/address-uiedit-check.ps1`（离线模式 + 隐藏壳）三个 case：输入 URL 替换选中内容并
`navigate (enter)`；先点 pill 右端再输入 `Z`，提交文本为 `<原 URL>Z`；合成串 `abc` 提交后
提交文本为 `abc`。`--ui-shot` 192/192 不受影响。

真引擎下仍然会在激活后卡死，原因与后续见 `issues/ui-edit-focus-deadlock.md`，
所以这个模式默认关闭、只在离线模式下验证过。

## 阻塞：B2.4 地址栏接线（2026-11-14）

把 `UiTextEdit` 接到地址栏（`AGB_SHELL_UI_EDIT=1`：隐藏原生 EDIT、shell 窗口持有焦点、
WM_CHAR/WM_KEYDOWN 转发给 `uiTextEditKey`）已经实现并跑到"按键注入 → submit → 导航"，
但隐藏壳里会在 focus/重绘之后**卡死**（进程存活、无崩溃报告）。日志停在
`ui-edit: shell focused` 或 `address ui-edit submit` 之后，300ms 和 3s 两种注入延时都一样。

按"挖不动就登记"的规则，接线已回退，问题登记在 `issues/ui-edit-focus-deadlock.md`
（含复现命令、已排掉的方向、怀疑点）。保留的干净接口：

- `UiToolbarPaint.address_edit`：非空时 pill 用 `uiTextEditPaint` 画（选区 + 光标）；
- `UiChrome.address_field`：由宿主设置；为空时行为与以前完全一致。

模型/绘制/按键映射（B2.1–B2.3）不受影响，`--ui-shot` 仍全绿。

## 已完成：B2.5 — 查找框切到同一组件（离线模式下验证，2026-11-14/15）

`AGB_SHELL_UI_EDIT=1` 时查找框和地址栏共用 `UiTextEdit`：

- 原生查找 EDIT 隐藏（`uiChromeSetNative(..., find=NULL)`），`UiFindBarPaint.field_edit`
  非空时查找 pill 用 `uiTextEditPaint` 画（文本/选区/光标）。
- `focusFindField()` / `closeFindField()`：Ctrl+F 或打开查找条时 shell 持键盘、字段填入
  上次查询并全选；关闭时清空合成串、恢复页面焦点（沿用地址栏的延后恢复）。
- 键：可打印字符 → 边打边搜（`findQueryChanged`），Enter / Shift+Enter → `doFind(±1)`，
  Esc → 关闭查找条，Tab → 离开字段。
- 鼠标：点 pill 内按 `bar->edit` 换算 caret。
- IME：`WM_IME_*` 转给 `findFieldIme()`，合成串画在字段里，提交才写入并触发搜索，
  候选窗锚在 caret（`uiTextEditCaretX` + `ImmSetCompositionWindow`）。
- 查找读文本统一走 `readFindQuery()`：ui-edit 模式读字段，否则读原生 EDIT。

验证：`tools/address-uiedit-check.ps1` 新增 find case（`AGB_SHELL_FIND=1` +
`AGB_TEST_FIND_TEXT=alpha`）：日志依次出现边打边搜，最后 `find text='alpha' forward=1`；
其余三个 case 与 `--ui-shot` 194/194、`offline-mode-check`、`tabsearch-live-check` 均通过。

## 视图后端：framebuffer（2026-11-15，迁移进行中）

目标形态只有一种：**引擎不创建控件窗口**，帧以像素交给宿主（`docs/arch-mb-offscreen.md`）。
`mb_view.c` 已经改成这条路，并且是默认：

- 创建：`mbCreateWebView()` + 一个 message-only 窗口（类 `MiniShellViewHost`）接引擎投递的回调
  （B7 P2b 之前它是可见子窗口）；`mbSetAutoDrawToHwnd(FALSE)`，引擎只回调不直接上屏。
- 绘制：`mbOnPaintUpdated` 里 `BitBlt` 到每个 view 自己的 DIB（`fbDc`）并 invalidate 父窗口那一块；
  外壳 `paintShell` 的 `paintPageLayer` 把 DIB 合成进背板。首次布局按文档 §6 在加载前
  `mbSetZoomFactor(1.0f)` 并做一次真实 `mbResize`。
- 尺寸：`agave_webview_set_rect` 同时 `mbResize`（引擎内部）和 `viewFramebufferResize`（view DIB）。
- 输入：外壳窗口收到 `WM_MOUSE*` / `WM_KEY*` / `WM_CHAR` / `WM_MOUSEWHEEL` / `WM_IME_*` 后经
  `agave_webview_input_mouse/_key/_ime`（ABI 3）交给 view；view 内部按原来的 `mbFire*` 翻译，
  点击页面时 `mbSetFocus`、右键菜单（`viewMaybeContextMenu`）也在这条路径里。页面按下时外壳
  `SetCapture`，拖选移出窗口仍继续。
- 解耦：`view_backend.h` 决定 backend（`engine` / `null` / 外部 DLL）；其它引擎只换 backend 实现，
  外壳与 `AgaveWebView` 接口不变（45 个入口已收进 vtable，见下）。
- 唯一实现：旧的“引擎控件窗口”路径（`AGB_SHELL_VIEW`、`mbCreateWebWindowEx`、
  `mbGetHostHWND`、`originalProc`）已于 2026-11-15 删除；`MiniShellViewHost` 类现在是
  **message-only** 窗口（B7 P2b，2026-11-16），客户区里没有任何子窗口。

验证：

- 隐藏壳 + 本地页面：日志 `view mode: framebuffer`、`framebuffer: first frame 1369x892`；
  `AGB_TEST_FB_DUMP=<png>` 把宿主 DIB 存成 PNG，图里就是页面内容（实测）。
- `--probe --shot`（`tools/screenshot.ps1`）在 framebuffer 下正常出图。
- `newtab-check` / `settings-check` / `tabsearch-live-check` / `window-frame-check` /
  `--ui-shot` 194/194 全过。

尚未验证（如实记录）：

- 真实鼠标/键盘：headless 没有桌面输入，`mbFire*` 翻译只做了代码审查，需要可见窗口人工确认。
- 右键菜单与引擎的上下文状态、`mbGetCaretRect` 的 caret 圆圈、`mbGetCursorInfoType`（离屏下恒 -1，
  光标形状需要宿主自己判断）。
- IME 端到端（`mbFireWindowsMessage` 转发 `WM_IME_*`）、硬件加速 `mbOnAcceleratedPaint`。
- 持续帧率/视频（文档 §8 的口径：先压测再谈生产）。

## 视图函数表（vtable，2026-11-15）

`agave_webview_*` 不再直接是引擎实现，而是**表分发**：

- `src/view_ops.h`：`AgaveViewOps`，45 个函数指针，与公开 API 一一对应；
  `agaveEngineViewOps`（framebuffer 引擎）/ `agaveOfflineViewOps`（无引擎占位）。
- `src/view_dispatch.c`：每个 `agave_webview_x()` 只写一行 `return ops()->x(...)`。
- `src/view_impl.h` / `mb_view.c`：实现改名为 `mbv_*`；`viewCreate(..., offline)` 由
  `mbv_create`（按 backend 决定）和 `mbv_create_offline`（强制无引擎）共用。
- 选择：`agaveViewOps()` 读 `view_backend.h`。

接第二个引擎时：新增一个 `xxx_impl.c` + 一张表 + 在 `agaveViewOps()` 里按 backend 返回，
外壳与 `agent_webview.h` 调用点不动（下一步可把表换成注册制）。

## 已完成：S4b — 上下文菜单去模态（2026-11-15）

当初列出的"先不做"条件（`uiMenuHostRun` 是同步 API、四个调用点几百行 switch、
headless 不覆盖真实菜单点选）现在都解决了：应用菜单在 S3c 已换成
`uiMenuHostShow`；标签 / 页面 / 元素标记三处右键菜单改由 `tabMenuDone` /
`pageMenuDone` / `inspectMenuDone` 在壳的消息处理里执行原有 switch，`UiMenu`
与上下文放进静态结构；`uiMenuHostRun`（嵌套 `GetMessage` 循环）已删除。
"再次右键在指针处重开"靠 `uiMenuHostReopenPoint()` 拿到弹窗记下的屏幕点后重放。

无头验证：`tools/context-menu-check.ps1` 用 `AGB_TEST_TAB_MENU` /
`AGB_TEST_PAGE_MENU` / `AGB_TEST_INSPECT_MENU` 从消息循环开菜单、
`AGB_TEST_MENU_PICK=<id>` 走真实的选择路径（不动鼠标），断言
"open → after open → choice" 的顺序和结果（复制标签 / 新标签打开链接 / 退出标记）。
实测 2.6 s。

## 已完成：三个搜索框统一到 UiTextEdit（2026-11-15）

地址栏和查找框一直是 `UiTextEdit`，标签搜索的过滤框却还是自己的 `char query[128]`
（只能末尾追加和退格，没有选区/拖选/光标移动/剪贴板/IME 合成）。现在它也是
`UiTextEdit`：

- 过滤框的绘制走 `uiTextEditPaint`（新增 `caret_visible` 参数，闪烁仍由弹窗的
  `caret_on` 定时器控制）；
- 键：`WM_KEYDOWN` 的编辑键（Backspace/Delete/Left/Right/Ctrl+A/C/X/V）先过
  `uiTextEditKey`，Up/Down/Prior/Next 仍归列表；`Home/End` 在字段里移光标、
  在列表项上跳到首/尾；
- 剪贴板：弹窗自己读写 `CF_UNICODETEXT`（与地址栏相同的语义）；
- IME：`uiTabSearchIme()` 由壳在 `shellProcInner` 把 `WM_IME_*` 转进来，合成串画在
  字段里，候选窗按字段 caret 定位（弹窗不取焦点，上下文用 owner 窗口）；
- 无头验证：`tabsearch-check` 新增 case 3（`AGB_TEST_TABSEARCH_KEYS`/`_BACK`/`_COMPOSE`）。

## 已完成：B7 P2b — 页面成层（2026-11-16）

三片，各自提交：

1. **P2b.1 输入入口（`bc8a7a2`）**：`AgaveViewOps` 尾部加 `input_mouse` / `input_key` /
   `input_ime`，`AGW_ABI_VERSION` 3；`mbv_input_*` 与 `mbvViewProc` 共用 `viewCapturedInput`
   和 `viewMaybeContextMenu`，两条路径不会漂移。NullEngineOps 把事件记在它的面板上。当时没有
   调用方，运行时行为不变。
2. **P2b.2 外壳接线（`e9007ea`）**：content 矩形内的指针事件变成页面坐标交给 view，键和 IME 在
   页面拥有键盘时转发；`AGB_TEST_PAGE_INPUT` 强制走新路径，`AGB_TEST_PAGE_CLICK` /
   `AGB_TEST_PAGE_KEYS` 从消息循环往壳窗口 Post 一次真实点击和 `WM_CHAR`，页面把监听器看到的
   结果经 `host:report:pageinput` 报回来——`tools/page-input-check.ps1` 因此能证明事件到达了
   文档，而不只是适配层。
3. **P2b.3 删窗口（`6090dd7`）**：`MiniShellViewHost` 变成 message-only 窗口，
   `agave_webview_hwnd()` 返回 NULL，`paint_to` 从 view 自己的 DIB 拷贝，`set_rect` 只
   `mbResize` + 重建 DIB；backdrop 删除（没有洞要填）；`on_focus` 改由 set/kill focus 的投递
   路径发（没有 WM_SETFOCUS 了）。外壳：`paintPageLayer` 无条件合成、页面按下时 `SetCapture`、
   inspect 与右键菜单坐标改用 `chrome->content`、probe 的合成输入经
   `probeWndProc` 转发。新增 `AGB_TEST_SHELL_DUMP`（合成后的壳背板）。

验证：

- `tools/page-layer-check.ps1`：红色页面，PNG 中心 = 页面像素（255,0,0），工具栏区 = chrome
  像素（未被页面盖住）。
- `tools/page-input-check.ps1`：`forward=5 landed=2`（move/down/up + 两个字符；click 与
  keypress 到达页面）。
- `window-frame-check` 改成断言“没有任何子窗口”，`null-engine-check` 改成“engine 也 0 个页面
  窗口”；全套 28 个脚本 `-Jobs 6` 40 s 全绿，`--ui-shot` exit 0。
- probe 的 `--click 200,100` → `probeExit(document.title)` 实测输出 `CLICKED`（合成点击真的
  进了页面）。

仍是人工验证：真实鼠标拖选/滚动条/双击、光标形状（`mbGetCursorInfoType` 离屏恒 -1，
`issues/INDEX.md` 已登记）、真 IME 候选窗、可见窗口下的观感。P3（查找条/状态气泡/元素标记
入窗）和 P4（popup 走 surface 栈）未开始。

## 已完成：B7 P3 — overlay 入层（2026-11-16，`18375fe`）

三个 overlay 窗口全部删除，改成壳背板里的绘制层：

- `paintOverlays()` 在页面层之后画：find 卡片（`uiChromePaintFindOverlay`）→ 状态气泡
  （`uiChromePaintStatusOverlay`）→ inspect 标记（`uiInspectPaint`）。两个 chrome 覆盖层函数
  新增 `dx`/`dy`：层内传 0，`--ui-shot` 的离屏小卡片仍传 `-rect.x/-rect.y`，像素断言不变。
- 删除 `MiniShellFindBar` 子窗口（含它的双缓冲、`SetWindowRgn`、自己的鼠标路径与
  `WM_SETCURSOR`）、layered 状态气泡（`createStatusOverlay`/`statusBarRender`）、
  layered inspect 标记（`ui_inspect.c` 从 420 行降到 227 行）。
- `layoutAll()` 不再摆子窗口，改为整窗 invalidate（布局不是每帧路径）。
- 状态变化改成“invalidate 它占的矩形”：`invalidateFindOverlay()` / `invalidateStatusOverlay()`。

验证：新增 `tools/find-layer-check.ps1` —— 纯绿页面 + `AGB_TEST_SHELL_DUMP`，
查找条关闭时 content 区非页面像素 0 个，打开时 5295 个（卡片确实在背板上）；
`test-all` 29/29（`-Jobs 6` 42.7 s）、`--ui-shot` exit 0。

**P4 改道（2026-11-16 用户决策）**：不再往 `main.c` 里加“popup 返回 HTTRANSPARENT、壳窗口
转发”的补丁。菜单/标签搜索的输入统一属于平台边界问题，改由
`docs/task-platform-boundary.md` 的 P4 片按 `UiPointerEvent` 重做。

## 恢复指引
- surface 模型（菜单/标签搜索/对话框）的设计和待确认的行为变化见
  `docs/design-surface-manager.md`；实现前先读它。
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

- ~~`ui_theme.h` 仍暴露 `HBRUSH` / `HFONT` / `COLORREF`~~：2026-11-15 随原生 EDIT 一起删除。
- `uiTextW` 仍用 `wchar_t`：`ui_widgets.c` 的“首字母”应改成码点输入，属后面的 P0 项。
- `uiIcon` / `uiShadow` 仍是**高层命令**（执行器里有图标几何）。第二后端要么复刻这 18 个图标，
  要么把它们改写成 path/arc 命令——等真接第二个后端时再决定。
- 文本度量（`uiMeasureText`）还在 `ui_theme.c` 里直接调 GDI+；字体 atlas 要等 B2/B8 一起搬。
- 显示列表目前每帧重建；脏矩形 diff（用前后两帧命令表算并集）还没接上。
- `transform` / `opacity` 命令**还没加**（B0.2 只落了 `clip`）。加的时候要在执行器里做
  push/pop 栈，命令表里多两个 op 即可，组件签名不变。
