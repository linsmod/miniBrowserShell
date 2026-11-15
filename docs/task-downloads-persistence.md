# 任务：下载记录入库 + ShellHost 半实现表项（task-downloads-persistence）

> 自包含执行文档。设计背景见 `docs/design-shell-host-api.md` §3.3
> （"history / downloads / bookmarks / session 都在 SQLite"）。
> 中断后从这里恢复：读第 2 节现状、第 3 节方案、第 6 节进度。

## 1. 目标

1. `downloads` 和 history / bookmarks / session 一样落在 `<profile>/shell.db`，
   重启后列表仍在（`query("downloads")`、`minishell://downloads.html`、
   `downloads.cancel` / `downloads.reveal` 都用稳定的数据库 id）。
2. 补三个"表里挂着、实际没实现"的 ShellHost 表项：
   - `panel(SHELL_PANEL_DOWNLOADS, 1)` 打开下载页（现在恒返回 `SHELL_ERR_UNSUPPORTED`）；
   - `popup(kind, text, ms)` 用上 `kind`（信息/警告/错误配色）和 `ms`（自动隐藏）；
   - `menu` 的 `ShellMenuItem.submenu`（现在被完全忽略）。
3. 回归挂在 `tools/shell-api-check.ps1`，全部 headless。

## 2. 现状（2026-11-15 核对）

| 东西 | 位置 | 现状 |
|---|---|---|
| 下载列表 | `src/shell_downloads.c` | `static ShellDownload s_jobs[200]`，指数组下标 0 最新；**主键是引擎的 `d->id`**（进程内自增，重启从 1 开始） |
| 写入时机 | `src/mb_view.c:1868` | `MC_DL_STARTED → shellDownloadsAdd`、`PROGRESS → Progress`、其余 → `Finish` |
| 查询 | `src/main.c:15463` | `query("downloads")` → `shellDownloadsJson`（内存） |
| 取消/定位 | `src/main.c:15514` | 用 JSON 里的 `id` 匹配内存行的引擎 id，再用当前活动标签的 view 调 `agave_webview_cancel_download` |
| 页面 | `src/shell_downloads.c:203` | `minishell://downloads.html` 每次现生成，读同一份内存 |
| store | `src/shell_store.h` | 只有 history / bookmarks / session 三张表 |
| `panel` | `src/shell_api.c:180` | `case 1: shellStatePanel("downloads", …)`，但 `shellStatePanel` 只认 `find` → 返回 `UNSUPPORTED` |
| `popup` | `src/shell_api.c:191` | `ms`/`kind` 被丢弃，只写 `tab->status` |
| `menu.submenu` | `src/shell_api.c:87` | 只平铺 `items[]`，`submenu` 字段没有一处读 |

## 3. 方案

### 3.1 表

```sql
CREATE TABLE IF NOT EXISTS downloads(
  id        INTEGER PRIMARY KEY,          -- 对外稳定 id（JSON 的 "id"）
  engine_id INTEGER NOT NULL DEFAULT 0,   -- 本次会话内，用于 cancel
  url       TEXT NOT NULL DEFAULT '',
  path      TEXT NOT NULL DEFAULT '',
  state     INTEGER NOT NULL DEFAULT 0,   -- MC_DL_*，另外 5 = 中断
  received  INTEGER NOT NULL DEFAULT 0,
  total     INTEGER NOT NULL DEFAULT 0,
  err       INTEGER NOT NULL DEFAULT 0,
  at        INTEGER NOT NULL DEFAULT 0);
```

- 引擎 id 不能当主键（重启从 1 重新开始，会撞旧行）。对外只用 `id`。
- 新壳内状态 `SHELL_DL_INTERRUPTED = 5`：启动时把所有 `state = 0`（Downloading）
  的行改成它——重启后没有 job 可续传，显示"Interrupted"才是真话。
- 上限 200 行（和现在的 `SHELL_DL_MAX` 一致），插入后按 id 删除更旧的。

### 3.2 写入节流

引擎的 `MC_DL_PROGRESS` 很密。`Progress` 只在下列任一条件成立时写库：

- 距上次写库 ≥ 500 ms；
- `received` 增长 ≥ 1 MB；
- `total` 从 0 变成已知值；
- 状态字段变化。

`Add` 一定写（拿到 dbId），`Finish` 一定写。

### 3.3 启动载入

`shellDownloadsInit()` 在 `shellStoreOpen()` 之后调用一次：
按 id 倒序读回最多 200 行（内存顺序仍是 index 0 最新），
执行 `UPDATE downloads SET state = 5 WHERE state = 0`，日志
`downloads: N loaded from the store (M interrupted)`。

重启后的旧行没有 view：`downloads.cancel` 对它们返回 `SHELL_ERR_UNSUPPORTED`
（不是 BAD_KEY——记录是真的，只是没法取消）。

### 3.4 对外 JSON

`query("downloads")` 的每项新增 `"id"`（数据库 id），保留
`url / path / state / received / total`。页面的取消按钮以后用这个 id。

### 3.5 ShellHost 三个表项

- `panel`：新增常量 `SHELL_PANEL_FIND 0` / `SHELL_PANEL_DOWNLOADS 1`。
  `visible = 1` 在活动标签打开 `minishell://downloads`；`visible = 0` 是空操作
  （下载页不是可开关的浮层，文档里写明）。
- `popup`：`kind` 0 = 信息（`theme->text`）、1 = 警告（`theme->accent`）、
  2 = 错误（`theme->danger`）；`ms > 0` 到点自动清掉这条气泡（只在文本仍是
  它自己时清，避免把后来的悬停链接提示误删）。`Tab` 增加 `statusKind`，
  `UiChromeModel` 增加 `status_kind`，`uiStatusBarPaint` 按它选颜色；
  默认 0 → 颜色不变，`--ui-shot` 像素不回归。
- `menu`：`submenu` = 同一数组里第一个子项的索引；子项列表以
  `submenu == SHELL_MENU_SUB_END (-2)` 的哨兵项结束（该哨兵不显示）。
  递归深度受 `UI_MENU_MAX_LEVELS` 限制，超出返回 `SHELL_ERR_BAD_KEY`。
  子菜单父行由 `ui_menu.c` 自己画右侧箭头（`item->submenu != NULL`）。

## 4. 文件清单

| 文件 | 改动 |
|---|---|
| `src/shell_store.h/.c` | downloads 表、增改查、裁剪、启动中断标记 |
| `src/shell_downloads.h/.c` | `dbId`、载入、节流、`shellDownloadsFind`、JSON 加 id、Interrupted 文案 |
| `src/shell_host.h` | `SHELL_PANEL_*`、`SHELL_DL_*` 说明、`SHELL_MENU_SUB_END`、popup 文档 |
| `src/shell_api.c` | `panel(1)`、`popup` kind/ms、`menu` 子菜单构建 |
| `src/main.c` | `shellDownloadsInit()`、`AGB_TEST_DOWNLOADS_DIR`、action 按 dbId、`statusKind` 贯通、popup 定时器 |
| `src/ui_widgets.h` | `UiChromeModel.status_kind` |
| `src/ui_statusbar.c` | 按 kind 选文字颜色 |
| `tools/dlserver.ps1` | 增加 `/slow`（慢速下载，用来测"中断"状态） |
| `tools/shell-api-check.ps1` | 下载 case：完成 → 重启仍在；中断 → 重启变 Interrupted；panel/popup/menu 断言 |

## 5. 测试

```powershell
cd browsershell
Get-Process minishell -ErrorAction SilentlyContinue | Stop-Process -Force
cmake --build build-msvc --config Release
pwsh -File tools\shell-api-check.ps1
pwsh -File tools\settings-check.ps1
pwsh -File tools\newtab-check.ps1
.\build-msvc\Release\minishell.exe --ui-shot %TEMP%\ui.png
```

验收：

- 下载完成的记录重启后仍在，`state` 仍是 Done（2），路径是临时目录里的文件；
- 下载中断的记录重启后 `state = 5`（Interrupted）；
- `panel(1, 1)` 日志出现 `panel downloads` 且活动标签导航到 `minishell://downloads`；
- `popup(2, "x", 300)` 的完成日志出现，且到点后气泡被清掉；
- 带子菜单的 `menu` 能显示（`test: menu show -> 0`，日志 `submenus=1`）；
- `--ui-shot` 全绿（像素零差异：默认 kind = 0）。

## 6. 进度

| 项 | 状态 |
|---|---|
| 任务文档 | 完成（2026-11-15） |
| store 表 + API | 完成（2026-11-15）：`shell_store.c` 建 `downloads` 表（`id/engine_id/url/path/state/received/total/err/at`），`Add/Update/At/Count/MarkInterrupted/Trim`；插入后按 id 保留最新 200 行 |
| downloads 入库 + 节流 + 载入 | 完成（2026-11-15）：内存行带 `dbId`，`shellDownloadsInit()` 在 `shellStoreOpen()` 后载入（启动日志 `downloads: N loaded from the store (M interrupted)`）；进度写库按 500 ms / 1 MB / total 首次可知 节流；重启遗留的 `state=0` 改成 `SHELL_DL_INTERRUPTED (5)`；JSON 增加稳定 `"id"`，`cancel/reveal` 按它查行（不再借用活动标签的 view） |
| panel / popup / menu.submenu | 完成（2026-11-15）：`SHELL_PANEL_DOWNLOADS` 导航到 `minishell://downloads`；`popup` 的 kind 0/1/2 → text/accent/danger，`ms>0` 用 `STATUS_HIDE_TIMER` 到点清（只清自己那条消息）；`menu` 按 `submenu` + `SHELL_MENU_SUB_END` 递归构建子菜单 |
| 测试与回归 | 完成（2026-11-15）：`shell-api-check` 新增下载"完成→重启仍在"（state 2）与"中断"（state 5）两个 case，以及 panel/popup/子菜单断言；`--ui-shot` 215/215；`settings-check`/`newtab-check`/`startup-check`/`shortcut-check`/`null-engine-check`/`tabsearch-live-check`/`window-frame-check`/`address-uiedit-check` 全绿 |

### 已知限制 / 偏差

- 重启前遗留的记录没有 view：`downloads.cancel` 对它们返回 `SHELL_ERR_UNSUPPORTED`（记录可看，job 已不在）；
- `queue`/续传没有做：中断的记录只是状态，不会自动重下；
- 下载页现在有 Cancel / Show 按钮（走 `host:action:` 路由）；页面上的操作完成后 500 ms 自动 reload，取消成功的行会变成 Cancelled；
- 子菜单的结束依赖 `SHELL_MENU_SUB_END` 哨兵：调用方忘了写，后面的行会被当成最后一个子菜单的兄弟；
  更干净的做法是给 `ShellMenuItem` 加 `child_count`（ABI 3），等真有第二个消费者时再做；
- 下载页仍由 `shell_downloads.c` 生成静态 HTML；每行的 Cancel / Show 按钮走通用的
  `host:action:<name>|<json>` 路由，页面不再需要整表接口。
