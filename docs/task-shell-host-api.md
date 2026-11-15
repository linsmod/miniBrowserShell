# 任务：Shell 主机服务 API（task-shell-host-api）

> 自包含执行文档。设计见 `docs/design-shell-host-api.md`（冻结于 2026-11-15）。
> 会话中断后从这里恢复：读第 2 节现状、第 4 节步骤、第 5 节进度。

## 1. 目标

壳把"数据 + 壳界面动作"做成一张扁平的 C 表 `ShellHost` 交给视图；视图（含
`nullengine`）按需调用。内部页的渲染、要不要 JS、画不画，全部由视图决定；壳只提供
数据与可选默认资源。

四条硬约束（已确认）：

1. 扁平 ABI，不分组；
2. 视图全权决定内部页的呈现（可以不画）；
3. 无模态循环：壳自绘 overlay/surface，结果走完成回调；
4. 数据按 origin 限制（内部页可读，普通网页不可读）。

## 2. 现状（要改的东西）

| 现在 | 位置 | 问题 |
|---|---|---|
| settings 存 `prefs.txt` | `main.c` `prefsLoad/prefsSave` | 少量键值，够用，保留 |
| history 存 `history.dat`（整文件重写） | `main.c` `loadHistory/saveHistory` | 崩一次丢全表 |
| bookmarks 存 `bookmarks.dat` | `main.c` `loadBookmarks/saveBookmarks` | 同上 |
| session 存 `session.txt` | `main.c` | 同上 |
| downloads 是引擎 job 表 | `mb_view.c` `g_downloads` | 数据错位在适配层，留到 S2 一起搬 |
| 内部页 HTML | `mb_view.c` `kSettingsHtml` / `loadDownloadsPage` / `loadNewTabPage` | 绑定 miniblink，留到 S2 |
| 页面↔壳协议 | `main.c` `__agb_*` 字符串 | 无版本/错误码，S3 之后替换 |

## 3. 目标结构

```
browsershell/
  src/shell_api.h        扁平 ShellHost 表 + 常量 + 错误码（新）
  src/shell_api.c        实现：settings/history/bookmarks/session，res() 占位
  src/shell_store.h/.c   SQLite 存储（profile/shell.db）+ 老文件迁移（新）
  3rdparty/sqlite/       sqlite3.c / sqlite3.h（公有领域，来自 agave touchweb）
```

- `shell_store` 只管"集合"：history、bookmarks、session。settings 继续 `prefs.txt`。
- `shell_api` 是唯一对外面；壳自己的代码也能直接调它（单一实现）。
- `agave_webview_set_host(view, host)`：ABI 第 46 项，engine 与 null 都只是保存指针
  （`nullengine` 的 DLL 也要实现）。

## 4. 步骤

### S1（本任务第一步）

1. 引入 SQLite amalgamation 到 `browsershell/3rdparty/sqlite/`，加进 `SHELL_SOURCES`；
   只编 `sqlite3.c`（`SQLITE_THREADSAFE=1`、`SQLITE_OMIT_LOAD_EXTENSION`）。
2. `src/shell_store.h/.c`：
   - `shellStoreOpen(profile_dir)`：打开 `shell.db`，建表
     `history(id INTEGER PRIMARY KEY, url TEXT UNIQUE, title TEXT, at INTEGER)`、
     `bookmarks(url TEXT PRIMARY KEY, title TEXT, at INTEGER)`、
     `session(id INTEGER PRIMARY KEY, url TEXT, title TEXT, pos INTEGER)`；
   - 首次打开且表为空时，从旧的 `history.dat` / `bookmarks.dat` / `session.txt`
     导入一次（成功导入后写 `store_imported=1` 到 prefs，避免重复）；
   - API：`shellStoreHistoryQuery(json/limit/q)`、`shellStoreHistoryAdd/Has/Clear`、
     `shellStoreBookmarkList/Add/Remove`、`shellStoreSessionSave/Load`。
3. `src/shell_api.h`：`ShellHost` 扁平表（get/set/del/query/action/res/menu/dialog/
   panel/popup/tabs/clipboard/status/log）+ `SHELL_SETTING_PAGE_*` 常量 +
   `SHELL_ERR_*`（含 `SHELL_ERR_UNSUPPORTED`）。
4. `src/shell_api.c`：
   - `get/set/del`：`settings.*` 叶子（theme/search/zoom/startup/anim_speed/downloads.dir），
     容器键只读；
   - `query`：`history?limit=50&q=`、`bookmarks`、`session`；
   - `action`：`history.clear`、`bookmarks.clear`、`session.save`；
   - `res`：S1 返回 0（页面在 S2 搬过来）；
   - 其余（menu/dialog/panel/popup/tabs/clipboard/status/log）：`status`/`log`/
     `clipboard`/`tabs` 直接接现有函数，`menu`/`dialog` 返回 `SHELL_ERR_UNSUPPORTED`
     （S3 做非模态 surface）。
5. ABI：`AgaveViewOps` 增加 `set_host`（第 46 项），`agave_webview_set_host` 分发；
   `mb_view.c` 保存指针，`null_view.c` 保存指针（DLL 重新构建）。
6. 壳：`createTab` 建视图后 `agave_webview_set_host(view, shellHostTable())`。
7. 测试：
   - `AGB_TEST_SHELL_API=1` 启动钩子：依次调用 get/set/query/action 并写日志，
     脚本 `tools/shell-api-check.ps1` 断言结果与 SQLite 落库；
   - 回归：`settings-check`、`startup-check`、`newtab-check`、`tabsearch-related`、
     `--ui-shot`；
   - 迁移：预置旧 `history.dat`/`bookmarks.dat` 的 profile，断言导入后查询到数据。

### S2

把 `mb_view.c` 的三块页面 HTML 搬到 `shell_api.c` 的资源表（`res("minishell://…")`），
内置引擎改为 `res()` + `load_html`；downloads 的 job 表从 `mb_view.c` 迁到壳。

### S3

非模态 surface 菜单/对话框（复用 `ui_surface` + `ui_menu`），`menu/dialog` 走完成回调；
`tabs`/`panel`/`popup`/`clipboard` 全接上。

### S4

删 `__agb_*` 兼容层与 `minishell://` scheme handler。

## 5. 进度

| 项 | 状态 |
|---|---|
| 任务文档 | 完成（2026-11-15） |
| S1 SQLite + 存储 + 迁移 | 完成（2026-11-15）：`3rdparty/sqlite/sqlite3.c`（3.7.6.1，公有领域，来自 agave touchweb）+ `src/shell_store.c`；history/bookmarks/session 落 `profile/shell.db`（WAL），首次启动导入旧的 `history.txt` / `bookmarks.txt` / `session.txt`；settings 仍在 `prefs.txt` |
| S1 ShellHost 表 + set_host | 完成（2026-11-15）：`src/shell_host.h`（扁平表）+ `src/shell_api.c`（`get/set/del/query/action` 接 settings/store，`status/log/tabs/clipboard/panel(find)` 接现有函数；`menu/dialog` 返回 `SHELL_ERR_UNSUPPORTED` 等 S3）。ABI 升到 2，`AgaveViewOps` 增加第 46 项 `set_host`；两个后端都保存指针 |
| S1 测试 | 完成（2026-11-15）：`tools/shell-api-check.ps1`；`--ui-shot` 215/215，各功能脚本全绿 |
| **S2a 页面内容归壳** | 完成（2026-11-15）：`src/shell_pages.c` 持有 `minishell://settings.html` 与 `newtab.html`（含 RCDATA 202 水印），`res()` 提供；`mb_view.c` 删除 `kSettingsHtml`/`kNewTabHead`/`kNewTabTail`/`readOwnResource`，改为 `loadInternalPage()` → `host->res()` + `load_html`；probe 路径也 `set_host` |
| **S2b downloads 数据归壳** | 完成（2026-11-15）：`src/shell_downloads.c` 持有列表（按引擎 id 索引，视图句柄只用于取消），`query("downloads")`、`action("downloads.cancel"/"downloads.reveal")`、`res("minishell://downloads.html")` 全部由壳提供；`mb_view.c` 的下载回调改为 `shellDownloadsAdd/Progress/Finish`，`loadDownloadsPage()` 变成 `loadInternalPage()`，原生的页面生成与 `htmlEscapeAppend` 已删除 |
| **S3a 非模态菜单** | 完成（2026-11-15）：`uiMenuHostShow()` 显示即返回（1 成功），选择/关闭后向 owner 发 `UI_MENU_MSG_DONE`，由 `uiMenuHostDeliver()` 在壳的栈上跑完成回调；`host->menu` 用它实现（把 `ShellMenuItem[]` 转成 `UiMenu`）；`AGB_TEST_SHELL_MENU=1` 断言"show 返回 → after show → cancel → done"的顺序，证明没有嵌套循环 |
| **S3b 非模态对话框** | 完成（2026-11-15）：`src/ui_dialog.c`——layered popup（alert/confirm/prompt，输入复用 `UiTextEdit`），`uiDialogShow()` 显示即返回，关闭后向 owner 发 `UI_DIALOG_MSG_DONE` → `uiDialogDeliver()`；`host->dialog` 接上，`done(ctx, text)` 里 **NULL = 取消**、`""` = 接受但无输入、其他 = 输入值。`AGB_TEST_SHELL_DIALOG=1` 覆盖 show/after/cancel/done 顺序与取消语义 |
| **S3c 应用菜单非模态** | 完成（2026-11-15）：`showMainMenu` 改用 `uiMenuHostShow`，菜单与标签改静态存储，选择后的分发移进 `mainMenuChosen()`，由 `mainMenuDone()` 在壳的栈上执行；`AGB_TEST_APP_MENU=1` 断言 "app menu open → after app menu → choice=0" 的顺序。**顺带修了一个真崩溃**：`windowForHwnd()` 把任何窗口的 `GWLP_USERDATA` 当成 `ShellWindow*`，菜单/对话框弹窗的自有指针被当成壳窗口写进 `g_cur`，下一条鼠标消息解引用崩溃；现在只接受 `g_windows[]` 范围内的指针 |
| **S3d 剩余** | 完成（2026-11-15）：`panel` 补上 downloads、`popup` 用上 kind/ms、`menu` 支持 `submenu`（见 `docs/task-downloads-persistence.md`）；标签 / 页面 / 元素标记三处右键菜单改为非模态（`tabMenuDone` / `pageMenuDone` / `inspectMenuDone`），`uiMenuHostRun` 已删除。无头验证：`tools/context-menu-check.ps1`（`AGB_TEST_TAB_MENU` / `AGB_TEST_PAGE_MENU` / `AGB_TEST_INSPECT_MENU` + `AGB_TEST_MENU_PICK`，断言 open → after open → choice 顺序与动作结果） |
| **下载记录入库** | 完成（2026-11-15）：`downloads` 表落 `profile/shell.db`（稳定 id、进度节流、启动载入、重启后 Downloading → Interrupted）；`shell-api-check` 新增"完成→重启仍在"与"中断"两个 case。见 `docs/task-downloads-persistence.md` |
| **B8 ABI 守卫** | 完成（2026-11-15）：用户报的崩溃（`agave_webview_set_host` 读 `0xffffffffffffffff`，第一个标签就崩）根因是旧 `agaveengine.dll` 还是 ABI 1（45 项表），主机调用第 46 项 `set_host` 越界。`view_ops.c` 现在 `abi_version < AGW_ABI_VERSION` 直接拒绝并回退内置引擎（没有 `agave_backend_info` 的 DLL 表长未知 → 关掉主机服务但仍可用）；`agave_webview_set_host` 用 `agaveViewSupportsHost()` 再判一次，且按**解析后的表**判断，DLL 加载失败回退内置引擎时内部页照常工作。`tools/backend-abi-check.ps1` 现场编译一张 45 项、声明 abi=1 的假 DLL 做回归 |
| **B9 agave 内部页** | 完成（2026-11-15，agave 仓库）：按设计 §3.4，`minishell://` 由**视图**解析——适配器 `ae_navigate` 现在把 `minishell://newtab/settings/downloads` 映射到 `host->res("….html")`，取到内容后 `load_html`（base 用原始 URL），未知内部页给 not found 页面；适配器只镜像 `ShellHost` 到 `res` 为止的前缀，并用 `size` 字段判断能否读。`tools/agave-internal-page-check.ps1` 断言 `internal page … len=` + 页面脚本真的跑了（`__agb_newtab_get__`）+ 表面不是占位帧。**遗留**：`minishell://settings` 在 libagave 里必崩（`issues/agave-settings-page-av.md`，agave 自己的 host 也能复现，与外壳无关） |
| **S4 第一切片** | 完成（2026-11-16）：页面→壳的**通用动作路由** `host:action:<name>|<json>`（`onPageMessage` 尾部，接到 `shellStateAction`，日志 `host action: … -> rc`）；`minishell://downloads` 每行有了 Cancel / Show 按钮（内联 `agbDownloadAction`，走该路由），HTML 由 `shellDownloadsHtml` 生成。**仍剩**：settings/newtab 的 `__agb_*` 字符串（下一刀）、favicon/find/inspect 的页面上报（适配器产生，最后收） |
| **S4 第二切片** | 完成（2026-11-16）：settings 与 newtab 改走通用路由 `host:get/set:<id>:<target>`（回包 `host:<id>:<ok>:<json>`），壳侧 `settingsSendAll` 换成一次 JSON（`settingsJson/settingsReply`），旧的 `__agb_settings__*`、`__agb_newtab_*` 字符串与探针里的同名分支删除；页面共用一套 `hostCall/hostDispatch` helper，主题推送改为 `host:event:theme:<x>`，设置动作走 `host:action:<id>:settings.<action>`。**仍剩**：favicon / findcount / inspect / tab_end 的页面上报（由适配器注入脚本产生，最后收） |
| **S4 第三切片 / 结项** | 完成（2026-11-16）：页面上报也统一为 `host:report:<name>\|<payload>`——`favicon`（只读，按发问的标签回答）、`find`（`3/12`）、`inspect`（原有矩形/标签/选择器载荷）、`tab-end`（`shift` / `end`）。生产者（prelude、find 脚本、`assets/inspect.js`、favicon eval）与两个消费者（壳、probe）同步改；`__agb_settings_*` / `__agb_newtab_*` / `__agb_favicon__` / `__agb_findcount__` / `__agb_inspect__` / `__agb_tab_end__` 全部删除。**不在范围内**：崩溃页的 `__agb_crash_copy__` 与 probe 的 `__agb_exit__/loaded/dcl/evaldone/sanity`——它们是诊断/测试通道，不是页面数据协议 |
| S4 | ~~未开始：删 `__agb_*` 兼容层与 scheme handler~~（`minishell://` scheme handler 已在 S2 删除；页面协议在三个切片里收口） |

### S1/S2 的偏差（记录在案）

- ~~downloads 列表只在内存里（和改造前一样），重启后清空~~：已改为落
  `profile/shell.db`（`docs/task-downloads-persistence.md`，2026-11-15）；
- `downloads.cancel` 走记录自己持有的 view（不再借用当前活动标签），因此任意窗口的 job 都能取消；
  重启前遗留的行没有 view，返回 `SHELL_ERR_UNSUPPORTED`；
- SQLite 是 3.7.6.1（没有 `ON CONFLICT ... DO UPDATE`，历史写入用 `INSERT OR REPLACE`）；
- `?rev=` 按约定没做；
- `menu/dialog` 仍是 `SHELL_ERR_UNSUPPORTED`（S3）。

## 6. 验收（S1）

- `nullengine` 与内置引擎都能通过 `ShellHost` 读到 settings/history/bookmarks/session；
- 老 profile 的历史/书签/会话在首次启动后仍然可见（迁移一次，不重复导入）；
- `tools/shell-api-check.ps1` 通过；现有 headless 脚本全绿；
- `git status` 干净，exe 重编后 `shell_version.h` 与提交一致。
