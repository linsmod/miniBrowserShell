# 设计：surface 管理器（菜单 / 标签搜索 / 对话框）

> **不是现状。** 这是决策记录，冻结于 2026-11-14。当前实现见
> `docs/task-ui-compositor.md`（进度）和 `browsershell/src/ui_*`。
> 本文只描述要做什么、为什么、以及每一步会改变哪些可观察行为。

## 1. 问题

现在有四个“能拿走键盘/鼠标的东西”，每个都是自己的一套：

| 东西 | 实现 | 拿走键盘的方式 | 关闭方式 |
|---|---|---|---|
| 主窗口 chrome + 页面 | 一个 HWND | `g_focusOwner`（4 值）+ 两个 ring | — |
| 查找栏 | 覆盖层 HWND + 原生 EDIT | 原生 EDIT 焦点 + find ring | Esc / 关闭按钮 |
| 应用菜单 | `ui_menu_host.c`，layered HWND + **嵌套 `GetMessage` 循环** | `SetCapture` + `SetFocus(hwnd)` | 点外 / Esc / 选项 |
| 标签搜索 | `ui_tabsearch.c`，layered NOACTIVATE HWND | 桌面焦点不给它，靠主循环转发按键 | 点外 / `WM_ACTIVATE` / Esc |

后果（都是已经踩过的）：

- `main.c` 用 `g_focusOwner` 记“键盘在谁那”，菜单用 `previous_focus` 存 HWND，
  find 用 `focus_field`，tab search 完全不进这套 —— 四份状态要手工对齐。
- `main.c` 里有一条“忽略合成的 `WA_INACTIVE`”的特判，`ui_menu_host.c` 里有
  “焦点丢失不等于关闭”的特判 —— 都是“用窗口消息推断逻辑状态”的后果。
- 菜单是嵌套消息循环：它运行期间主循环不走，`WM_COMMAND` 的栈帧一直挂着。
- Esc 的优先级是散在 `main.c` 的 if 链里的（关菜单 → 关查找栏 → 停止加载）。

## 2. 模型

### 2.1 surface

```c
typedef enum {
    UI_SURFACE_CHROME = 0,   /* 工具栏 + 标签条，主 surface */
    UI_SURFACE_FIND,         /* 查找栏：不抢激活，与主 surface 并存 */
    UI_SURFACE_MENU,         /* 应用菜单：抢鼠标，Esc/点外关闭 */
    UI_SURFACE_TABSEARCH,    /* 标签搜索：抢键盘+鼠标 */
    UI_SURFACE_COUNT
} UiSurfaceId;

typedef enum {
    UI_SURFACE_KIND_MAIN = 0,
    UI_SURFACE_KIND_PANEL,   /* 不抢激活（find） */
    UI_SURFACE_KIND_POPUP,   /* 抢键盘/鼠标，点外关闭（menu / tabsearch） */
    UI_SURFACE_KIND_MODAL,   /* 阻塞下层（对话框） */
    UI_SURFACE_KIND_HUD      /* 永不参与焦点（状态气泡、inspect 标记） */
} UiSurfaceKind;
```

每个 surface 拥有：`kind`、`ring`（`ui_ring.h`）、`last`（焦点记忆，已有 `ui_focus.c`）、
`restore`（打开时的返回 token）。

### 2.2 激活栈

- 栈底永远是 `CHROME`。
- `PANEL` 不入栈（find 与 chrome 并存，靠 `uiFocusActive` 选择），保持现状。
- `POPUP` / `MODAL` 入栈：打开 = push，关闭 = pop 并**恢复**。
- 只有栈顶 surface 接收键盘；`MODAL` 同时挡住下层的鼠标。

```c
typedef struct { int surface; int part; } UiRestoreToken;

int  uiSurfaceOpen(UiSurfaceManager*, int surface, UiRestoreToken* out_restore);
void uiSurfaceClose(UiSurfaceManager*, int surface);
int  uiSurfaceTop(const UiSurfaceManager*);
int  uiSurfaceBlocksMouse(const UiSurfaceManager*, int surface);
```

`restore` 存的是 `{surface, part}`，不是 HWND：控件重建、布局变化都不影响。
菜单关闭后回到打开它的那个按钮，标签搜索关闭后回到打开它的 search 按钮。

### 2.3 键盘路由

```
key
 ├─ 1. 栈顶 POPUP/MODAL 先看：它声明的键（Esc、方向、Enter），以及它是否挡 Tab
 ├─ 2. 应用加速器表（Ctrl+T/W/L/F…）—— POPUP 默认不挡（见 §4）
 ├─ 3. 栈顶 surface 的 ring（Tab / Shift+Tab）
 ├─ 4. 焦点控件 / 页面
 └─ 5. 未处理 → 冒泡到下一层 surface；到 CHROME 仍未处理 → 页面/系统
```

Esc 是唯一**从内向外冒泡**的键：`uiSurfaceKeyBubble(key)` 从栈顶往下走，
谁处理谁停。于是“Esc 关菜单 → 关查找栏 → 停止加载”变成数据顺序，不是 if 链。

### 2.4 鼠标路由与关闭策略

```c
typedef struct {
    unsigned dismiss;   /* CLICK_OUTSIDE | ESC | ACTIVATE_LOSS | EXPLICIT */
    int      swallow_first_click;  /* 点外关闭时吞掉这次点击 */
} UiPopupPolicy;
```

- 点外关闭：由管理器做命中测试，**不再用 `SetCapture` + 自己的命中逻辑**。
- `swallow_first_click`：默认 1（Chrome 行为：点外面只关菜单，不激活下面的控件）。
- `ACTIVATE_LOSS`：只在“前台窗口不再属于本进程的任何一个 surface”时触发，
  不再从 `WM_ACTIVATE` 猜。

### 2.5 与窗口的关系

surface 是逻辑的；是否需要自己的 HWND 由后端决定：

- Win32/GDI+：`POPUP` 继续用 layered popup 窗口（layered child 不可用）。
- 合成后端：全部画在同一帧里，没有窗口。

`ui_menu_host.c` 的嵌套循环随之消失：菜单变成“打开 → 由主循环转发按键 → 关闭”。
这是本设计里**唯一**必须一起改的窗口级行为。

## 3. 迁移顺序

| 步 | 内容 | 行为变化 |
|---|---|---|
| S1 | `uiSurfaceManager` + 激活栈 + restore token（纯逻辑，单测） | 无 |
| S2 | find 变成 `PANEL` surface（ring 已就绪） | 无 |
| S3 | tab search 变成 `POPUP` surface：接住 Esc/方向/Enter，关闭改走管理器 | 关闭路径变清晰；`WA_INACTIVE` 特判删除 |
| S4 | menu 变成 `POPUP` surface：去嵌套循环 | **见 §4** |
| S5 | `g_focusOwner` 删除，`main.c` 只看 `uiSurfaceTop()` + `uiFocusCurrent()` | 激活语义统一 |

## 4. 需要确认的行为变化（S3/S4）

1. **菜单打开时应用快捷键可用**。现在嵌套循环里 `Ctrl+W` 到不了 `main.c` 的快捷键块；
   改完后会关标签（Chrome 的行为）。若要保持“菜单里按键全归菜单”，把
   `blocks_accels` 置 1 即可，是数据不是代码。
2. **Esc 的优先级固定为：菜单 > 标签搜索 > 查找栏 > 停止加载**。现在是菜单（嵌套循环天然优先）
   → 查找栏（`main.c` 的 if 链）→ 页面，标签搜索在最前被特殊处理。
3. **点外关闭吞掉第一次点击**（默认开）。现状 tab search 是捕获鼠标后自己判断，
   点击不会穿透；菜单也是。行为一致，但实现方式变了。
4. **`Alt+Tab` 出去再回来**：现在 tab search 靠 `WA_ACTIVATE`/`WA_INACTIVATE` 关闭；
   改完后只在“前台窗口不属于本进程”时关闭，鼠标在别的窗口上时**不**关。
   这与 Chrome 一致（切走再回来，标签搜索还在）。

以上 4 条都会改可观察行为，实施前需要确认。

## 5. 测试

全部 headless，沿用现有 `--ui-shot` 的 `uiCheck` 风格：

- 激活栈：open A / open B / close B → 顶是 A，焦点回到 A 的记忆 stop。
- restore token：从菜单按钮打开菜单，关闭后 `uiFocusCurrent()` 是该按钮。
- Esc 冒泡：栈顶不处理时下一层处理；都没处理才报“未处理”。
- 点外：`swallow_first_click` 下，关闭后下层控件不触发命令。
- 快捷键：POPUP 打开时 `Ctrl+W` 按配置生效/不生效。

## 6. 未决

- `UiSurfaceId` 现在固定 5 个；真做多对话框时是否需要动态 id（菜单里有子菜单）。
- 菜单的父子（menubar → 子菜单）在 ring 层怎么表达：一个 surface 的多个 panel，
  还是多个 surface 用 `UiSurfaceLink` 串联。倾向后者，等 S4 时定。
- 无障碍（UIA）不在本设计范围。
