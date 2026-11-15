# 设计：Shell 向视图提供的主机服务 API（立项，2026-11-15 修订 2）

> **设计记录，冻结在 2026-11-15 的提议上，不是现状。**
> 现状见 `browsershell/src/main.c`（`__agb_*` 字符串协议）、
> `browsershell/src/mb_view.c`（内部页 HTML + `minishell://` scheme handler）、
> `browsershell/src/ui_surface.*`（surface 栈）、`docs/design-backend-abi.md`（视图侧 ABI）。

## 0. 定下来的四件事

1. **不分组**：一张扁平的函数表，就是普通 ABI（`size`/`version` + 函数指针），
   不按 data / ui 分节。
2. **内部页怎么画由视图决定**：壳只给两个常量（URL 与数据键）和可选默认 HTML；
   视图可以用 HTML + JS，也可以自己画原生界面，也可以什么都不画。
3. **没有模态循环**：菜单/对话框由壳自绘在 overlay/surface 上，立即返回，
   选择结果通过回调送回；壳绝不在视图的调用栈里跑模态循环。
4. **数据按 origin 限制**：只有壳自己发起的内部页（或视图声明的可信来源）能读
   history / session 等；普通网页即使有 JS 投影也读不到。

## 1. 为什么要立这个项

壳与视图的分工在**代码位置**上清楚，在**接口**上混乱：

- **数据在壳里**：settings、history、bookmarks、downloads、session、tabs、theme、zoom。
- **内部页的 HTML 却在某一个适配层里**：`mb_view.c` 的 `minishell://settings` /
  `newtab` / `downloads` 由 miniblink 的 scheme handler 现场生成，页面再用
  `agavePostMessage("__agb_settings_set__…")` 反过来问壳要数据。
- **界面在壳里**：菜单、标签搜索弹窗、查找条、状态气泡、对话框、窗口按钮。
- **协议是临时字符串**：没有版本、没有错误码、没有线程约定，且只有"有页面、有 JS"的
  视图能用。

约束（上一轮确认）：

- 视图**不一定有页面**，也不一定有 JS 引擎；默认后端就可能是 `nullengine`。
- **渲染方式、要不要 JS 是视图自己的事**；壳只提供数据与壳自身的 UI 动作。
- 没有"内置引擎"特权：任何后端拿到的都是同一张表。

## 2. 边界

| 归属 | 内容 |
|---|---|
| 视图 | 渲染方式（HTML/原生/空白）、输入/IME、JS 运行时、网络、cookie/缓存 |
| 壳 | 数据：settings、history、bookmarks、downloads、session/tabs、theme、zoom、剪贴板 |
| 壳 | 界面：菜单、标签搜索、查找条、状态气泡、对话框、窗口按钮（**全部自绘 surface**） |

## 3. 接口

### 3.1 扁平 C 表

```c
#define SHELL_HOST_VERSION 1u

/* 异步结果：壳在 UI 线程调用，绝不在 get/set/menu 的调用栈里重入。 */
typedef void (*ShellIntDone)(void* ctx, int value);
typedef void (*ShellTextDone)(void* ctx, const char* text);

typedef struct ShellMenuItem {
    const char* label;      /* UTF-8 */
    const char* shortcut;   /* 可空 */
    int         id;         /* 0 = 分隔符 */
    unsigned    flags;      /* 禁用 / 勾选 */
    int         submenu;    /* 子菜单索引，-1 = 无 */
} ShellMenuItem;

typedef struct ShellHost {
    unsigned size;          /* sizeof(ShellHost)，字段级向后兼容 */
    unsigned version;
    void*    user;

    /* --- 数据：叶子粒度，避免整块覆盖丢数据 -------------------------------- */
    /* key 是路径，例如 "settings.theme"、"settings.pages"、"downloads.dir"。
     * 返回写出的字节数；0 = 无此键；<0 = 错误。
     * 容器键（"settings"）只允许 get/query，不允许 set。 */
    int (*get)(void* user, const char* key, char* out, int cap);
    /* 写一个叶子。json 是值本身。返回 0 成功；SHELL_ERR_STALE 表示 rev 过期。 */
    int (*set)(void* user, const char* key, const char* json);
    int (*del)(void* user, const char* key);
    /* 只读查询（集合类）："history?limit=50&q=foo"、"tabs"、"downloads"。
     * 结果写 JSON 数组；返回字节数。 */
    int (*query)(void* user, const char* q, char* out, int cap);
    /* 动作：history.clear / downloads.cancel / downloads.reveal /
     * session.restore / settings.reset … */
    int (*action)(void* user, const char* name, const char* json);

    /* --- 壳的界面：全部异步，无模态循环 ----------------------------------- */
    int (*menu)(void* user, const ShellMenuItem* items, int count, int x, int y,
                ShellIntDone done, void* ctx);   /* done(id)，0 = 取消 */
    int (*dialog)(void* user, int kind, const char* text, const char* initial,
                  ShellTextDone done, void* ctx); /* kind 0 alert 1 confirm 2 prompt */
    int (*panel)(void* user, int panel, int visible);
    int (*popup)(void* user, int kind, const char* text, int ms);

    /* --- 导航 / 杂项 ------------------------------------------------------ */
    int  (*tabs)(void* user, int action, int index, const char* url);
    int  (*clipboard)(void* user, int action, char* text, int cap);
    void (*status)(void* user, const char* text);
    void (*log)(void* user, int level, const char* text);
} ShellHost;

#define SHELL_ERR_BAD_KEY    (-1)
#define SHELL_ERR_READ_ONLY  (-2)   /* 容器键或只读键 */
#define SHELL_ERR_STALE      (-3)   /* rev 不匹配（见 3.2） */
#define SHELL_ERR_DENIED     (-4)   /* origin 不允许 */
```

绑定：`agave_webview_set_host(view, const ShellHost*)`；`NULL` 即卸载。

### 3.2 写入不丢数据：叶子键 + `rev`

"整块覆盖"是上一版的问题。规则：

- **`set` 只接受叶子键**（`settings.theme`、`settings.pages`、`downloads.dir`）；
  传容器键返回 `SHELL_ERR_READ_ONLY`。
- **`get` 结果带版本号**：`{"rev":7,"value":...}`；`set` 可选校验：
  `host->set(user, "settings.theme?rev=7", "\"dark\"")`，不匹配返回
  `SHELL_ERR_STALE`。这样两个视图同时改设置不会互相覆盖。
- 集合类（history/downloads）不提供整表写；只给 `query` + `action`
  （`history.clear`、`downloads.cancel`）。

### 3.3 存储层：SQLite 是壳的实现细节，不进 ABI

"要不要用 SQLite"——**要，但只在壳内部**：

- 设置是少量键值，`settings.txt` 就够；但**历史、下载、书签是集合**，现在的
  `history.dat` 是整文件重写，进程崩一次就丢，和"整块覆盖"是同一个病。
- 把这几个集合搬到壳内部的 SQLite（`profile/shell.db`），表结构自由，**API 不变**
  （仍然是 `get/set/query/action`）。将来要迁移/清理也只在壳里动。
- 不把 SQL 暴露给视图：ABI 里没有 SQL，只有键与查询串。视图不需要知道存储是什么。

### 3.4 内部页：壳给常量与数据，视图决定渲染

```c
#define SHELL_SETTING_PAGE_URL       "minishell://settings"
#define SHELL_SETTING_PAGE_DATA_KEY  "settings"        /* get 读、set 写叶子 */
#define SHELL_SETTING_PAGE_HTML_KEY  "settings.html"   /* 可选：默认 HTML */
```

- 视图收到 `minishell://settings` 导航时，壳**不**替它决定：壳拦截该 URL 后调用
  `host->log`/一个通知（`tabs` 不适用，见第 5 节待确认），视图可以选择：
  1. `get(SHELL_SETTING_PAGE_HTML_KEY)` 拿默认 HTML 自己渲染；
  2. 用 `get("settings.*")` 自己画原生界面；
  3. 什么都不画（`nullengine` 的默认行为）。
- 页面（如果视图有 JS）也走同一套 `get/set`；JS 投影由视图自己提供。

## 4. 分阶段

| 阶段 | 内容 | 依赖 | 验收 |
|---|---|---|---|
| **S1** | 扁平 `ShellHost` + `agave_webview_set_host`；实现 `get/set/del/query/action`（settings、history、downloads、session、tabs 的叶子键与查询）；壳内部改用 SQLite 存集合 | 无 | `nullengine` 与 `engine` 都能读到设置/历史；`settings-check` / `startup-check` 绿 |
| **S2** | 内部页常量 + 壳拦截 `minishell://`（默认 HTML 作为 `settings.html` 等数据键）；`mb_view.c` 删除页面 HTML | S1 | 两个后端都能显示 settings/newtab/downloads；`mb_view.c` 无页面内容 |
| **S3** | 非模态 surface：菜单/对话框改成壳自绘 overlay，`menu/dialog` 走完成回调；`tabs`/`panel`/`popup`/`clipboard` | S2 | 菜单不再有 `uiMenuHostRun` 模态循环；`--ui-shot`、菜单相关脚本绿 |
| **S4** | 删除 `__agb_*` 兼容层与 scheme handler | S3 | 内部页在两后端一致；脚本全绿 |

## 5. 仍需确认

1. **内部页通知**：壳拦截 `minishell://` 后，需要一个"这个 URL 是内部页，你自己处理"的
   通知。放在 `ShellHost` 里加一个 `internal_page(url)` 回调，还是走视图回调表
   （`AgaveWebViewCallback`）加一项？我倾向后者（它属于视图↔壳的方向，不属于壳服务）。
2. **`rev` 校验**：`set` 的 `?rev=` 是可选的；不做也能工作，但并发写会覆盖。要不要在 S1
   就上？
3. **SQLite 依赖**：壳目前没有 SQLite。可以编译一个精简版（或复用 agave 仓库里的
   3rdparty？）——这会引入约 1MB 依赖，需要你同意。
4. **`SHELL_SETTING_PAGE_HTML_KEY`** 要不要保留：保留 = 视图能直接渲染默认页；
   不保留 = 内部页只能原生绘制。

## 6. 结论

- 扁平 ABI、无分组、无模态循环、按 origin 限制——按这四条走。
- S1 先做 C 表 + 叶子键 + SQLite 集合存储；`nullengine` 是验收后端。
- 需要你先确认第 5 节四条，再开 S1。
