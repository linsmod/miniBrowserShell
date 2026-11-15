# 设计：输入路由收归 UI 层（B3）

> **这是设计记录，冻结在 2026-11-15 的代码事实之上，不是现状。**
> 现状见 `docs/arch-*`（暂无输入专篇，事实按本文“现状”一节引用文件行号）。
> 相关：`docs/design-surface-manager.md`（surface 栈）、
> `docs/todo-framebuffer-migration.md`（T7 B3/B7）、
> `docs/task-ui-compositor.md`（B3/B4/B7 阶段表）。

## 1. 现状（2026-11-15 核对）

鼠标和键盘现在分在**六个窗口**上，路由由 Windows 的 z-order 决定，没有一处统一入口：

| 入口 | 谁接收 | 文件 |
|---|---|---|
| 外壳窗口（chrome、标签条、工具栏、caption） | `MainShellWndProc` 的 `WM_MOUSE*` → `uiChromeMouse()` | `src/main.c:7403` 起 |
| 页面（framebuffer 宿主子窗口 `MiniShellViewHost`） | `mbvViewProc` → `viewFireMouse()` → `mbFire*Event` | `src/mb_view.c:2044` |
| 查找条（子窗口 `MiniShellFindBar`） | 自己的窗口过程，位置由 `chrome->findbar.rect` 手工同步 | `src/main.c:13479` |
| 标签搜索（layered popup） | 自己的窗口过程 + `SetCapture` | `src/ui_tabsearch.c:1192` |
| 应用菜单（layered popup） | `ui_menu_host.c` 自己的窗口过程 + `SetCapture` | `src/ui_menu_host.c:411`、`:428` |
| 状态气泡 / 元素标记（layered tool window） | 只画不收输入 | `src/main.c`、`src/ui_inspect.c:312` |

键盘不走窗口：消息循环统一读 `WM_KEYDOWN`/`WM_CHAR`，顺序是
地址栏字段 → 查找字段 → 标签搜索 popup → chrome ring → 快捷键表（B5）。
surface 栈（`src/ui_surface.h`）已经记录“谁在最上面、Esc 关谁、模态挡谁”，
但它目前只服务于键盘和焦点恢复，不参与鼠标命中。

焦点是手工转运的：`g_focusOwner`（`FOCUS_PAGE`/`FOCUS_ADDRESS`/`FOCUS_CHROME`）+
`focusPage()` / `releasePageFocus()` / `agave_webview_set_focus()`，每个新入口都要记得配对。

## 2. 问题

1. **overlay 不能画在页面上**：查找条是独立子窗口，位置要跟着布局手工同步；将来
   下拉、通知、页面内悬浮控制都得再加一个窗口和一套 `SetCapture`。
2. **每类窗口自己翻译事件**：页面在 `mb_view.c` 翻成 `mbFire*`，chrome 在 `main.c`
   翻成 `UiMouseEvent`，overlay 各自翻。坐标、按钮、双击、滚轮语义出现三份。
3. **命中顺序不可控**：z-order 决定一切。模态 surface 理论上该挡住页面鼠标，
   现在只挡键盘（`uiSurfaceBlocksAccels` / popup 自己 `SetCapture`）。
4. **焦点状态双份**：`g_focusOwner` 与 `UiFocusManager` 的 token 各自记账，
   真引擎“按键不送达”的老问题（`issues/ui-edit-focus-deadlock.md`）就出在这块边界上。

## 3. 目标模型

一个窗口，一个事件入口，一条命中链：

```
Win32 消息（一个 HWND）
  └─ uiInputFromMessage()      平台层规格化：client 坐标、按钮、mods、wheel、IME 原样带过
       └─ UiInputEvent
            ├─ 键盘：uiSurfaceBlocksAccels() → 快捷键表(B5) → surface ring → 字段控件 → 页面
            └─ 鼠标：uiInputTargetAt()
                  1. surface 栈顶的 popup/modal 命中 → 给它（模态直接吞掉）
                  2. chrome hit-test（uiChromeHitTest）命中 → chrome 组件
                  3. 否则页面：坐标减页面 rect，翻译成 mbFire*
```

规则：

- **命中顺序是数据**：surface 栈 + chrome 组件矩形，不再是窗口 z-order。
- **平台层只做两件事**：把 Win32 消息变成 `UiInputEvent`，把页面事件送进引擎。
  翻译集中在 `ui_input.c`，`mb_view.c` 不再自己判断按钮/坐标。
- **焦点只有一处**：`UiFocusManager` 的 token。`g_focusOwner` 删除。
- **overlay 是同窗口图层**：不再有 `MiniShellFindBar`、tab search/menu 的
  `SetCapture`，菜单/标签搜索变成 chrome 之上的绘制层。

## 4. 拆成两步，因为中间夹着 B7

| 切片 | 内容 | 依赖 | 能验证什么 |
|---|---|---|---|
| **B3a** | 纯逻辑 `src/ui_input.h/.c`：`UiInputEvent` 规格化 + `uiInputTargetAt()`（surface 栈 + chrome 矩形 + 页面矩形，模态挡页面） | 无。现在就能做 | `--ui-shot` 里断言命中顺序与坐标换算；不动任何运行时行为 |
| **B3b** | 页面宿主窗口不再自己 fire：事件经路由后由 shell 决定给谁；查找条 / 标签搜索 / 菜单改为同窗口图层，删 4 个 overlay HWND 与 `SetCapture`；`g_focusOwner` 退役 | **B7**（单窗口合成，页面纹理作为一层） | `--ui-shot` 命中 + `address-uiedit-check` + `tabsearch-check` + 人工点菜单 |

B3a 是一个**无人调用也不改变行为**的模块，价值在于把命中顺序固定成可断言的函数，
等 B3b 接线时不用重新讨论语义。它的风险很低，但也确实要等 B7 才有运行时收益。

## 5. 选项

- **A（推荐）先做 B3a，B3b 并入 B7**：今天写下命中规则并在 `--ui-shot` 里锁住；
  B7 落地时把 `mbvViewProc` 的鼠标分支换成“查路由结果”，一次只改一条路径。
- **B 直接做 B7，B3 一起上**：省掉“无人调用的模块”，但 B7 本身是大改（页面纹理层 +
  显示列表合成），一次动输入与合成两件事，回归面更大。
- **C 现在就把所有 overlay 搬进单窗口**：能立刻拿到“overlay 画在页面上”的能力，
  但等于提前做 B7 的一半，且要动 5 个窗口的创建/销毁/捕获逻辑，风险最高。

## 6. 验收（B3a）

- 新增 `src/ui_input.h/.c`，不含 HWND/HDC；`ui_input.c` 只 include 标准头与 `ui_chrome.h`。
- `uiInputTargetAt()` 至少这四个断言在 `--ui-shot` 里通过：
  工具栏内的点 → chrome 的 `UI_PART_ADDRESS`；内容区内的点 → 页面；
  有模态 surface 打开时内容区的点 → 被吞；页面矩形外的点 → 不落到页面。
- `uiInputFromMouseMessage()` 对 `WM_MOUSEWHEEL`（屏幕坐标）与双击的换算有断言。
- 现有脚本全绿，像素零差异。
- 运行时行为零变化：本切片不接线。

## 7. 若改道

- 如果先做 B7：B7 设计文档必须先给出“页面纹理层 + chrome 显示列表 + overlay 层”的
  合成顺序，输入命中直接用这里的 `uiInputTargetAt()` 语义，避免两套规则。
- 如果放弃 B3 的“单窗口”目标（保留多 HWND overlay）：把本文标为 `ARCHIVED` 并说明原因，
  同时在 `docs/todo-framebuffer-migration.md` 把 B3 改成“不做，多窗口方案保留”。
