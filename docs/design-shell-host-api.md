# 设计：Shell 向视图提供的主机服务 API（立项，2026-11-15 修订 2）

> **设计记录，冻结在 2026-11-15 的提议上，不是现状。**
> 现状见 `browsershell/src/main.c`（`__agb_*` 字符串协议）、
> `browsershell/src/mb_view.c`（内部页 HTML + `minishell://` scheme handler）、
> `browsershell/src/ui_surface.*`（surface 栈）、`docs/design-backend-abi.md`（视图侧 ABI）。

## 0. 定下来的五件事

1. **不分组**：一张扁平的函数表，就是普通 ABI（`size`/`version` + 函数指针）。
2. **内部页完全交给视图**：壳不通知、不干预；视图可以处理，也可以什么都不画。
3. **没有模态循环**：菜单/对话框由壳自绘在 overlay/surface 上，立即返回，结果走回调。
4. **数据按 origin 限制**：只有壳自己发起的内部页（或视图声明的可信来源）能读
   history / session 等。
5. **存储用 SQLite**（同意）：只在壳内部，ABI 里没有 SQL。

## 1. 为什么要立这个项

壳与视图的分工在**代码位置**上清楚，在**接口**上混乱：

- **数据在壳里**：settings、history、bookmarks、downloads、session、tabs、theme、zoom。
- **内部页的 HTML 却在某一个适配层里**：`mb_view.c` 的 `minishell://settings` /
  `newtab` / `downloads` 由 miniblink 的 scheme handler 现场生成，页面再用
  `agavePostMessage("__agb_settings_set__…")` 反过来问壳要数据。
- **界面在壳里**：菜单、标签搜索弹窗、查找条、状态气泡、对话框、窗口按钮。
- **协议是临时字符串**：没有版本、没有错误码、没有线程约定，且只有"有页面、有 JS"的
  视图能用。

约束（已确认）：

- 视图**不一定有页面**，也不一定有 JS 引擎；默认后端就可能是 `nullengine`。
- **渲染方式、要不要 JS、画不画内部页，全是视图自己的事**；壳不替它决定，也不检查。
- 没有"内置引擎"特权：任何后端拿到的都是同一张表。

## 2. 边界

| 归属 | 内容 |
|---|---|
| 视图 | 渲染方式、内部页画不画、输入/IME、JS 运行时、网络、cookie/缓存 |
| 壳 | 数据：settings、history、bookmarks、downloads、session/tabs、theme、zoom、剪贴板 |
| 壳 | 界面：菜单、标签搜索、查找条、状态气泡、对话框、窗口按钮（**全部自绘 surface**） |
| 壳 | 资源：内部页的默认 HTML（以 URL 为键，`res` 取用） |

## 3. 接口

### 3.1 扁平 C 表

```c
#define SHELL_HOST_VERSION 1u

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
    unsigned size;
    unsigned version;
    void*    user;

    /* 数据：叶子粒度（"settings.theme"、"downloads.dir"），容器键只读 */
    int (*get)(void* user, const char* key, char* out, int cap);   /* 字节数 / 0 / <0 */
    int (*set)(void* user, const char* key, const char* json);     /* 0 成功 */
    int (*del)(void* user, const char* key);
    int (*query)(void* user, const char* q, char* out, int cap);   /* "history?limit=50" */
    int (*action)(void* user, const char* name, const char* json);

    /* 资源：壳内置的默认内容。url 例如 "minishell://settings.html"。
     * 返回 blob 的完整长度；写出 min(cap, len) 字节。cap=0 时只问长度。
     * 视图想用就用，不想用就不必调用。 */
    int (*res)(void* user, const char* url, void* out, int cap);

    /* 壳的界面：全部异步，无模态循环 */
    int (*menu)(void* user, const ShellMenuItem* items, int count, int x, int y,
                ShellIntDone done, void* ctx);
    int (*dialog)(void* user, int kind, const char* text, const char* initial,
                  ShellTextDone done, void* ctx);
    int (*panel)(void* user, int panel, int visible);
    int (*popup)(void* user, int kind, const char* text, int ms);

    /* 导航 / 杂项 */
    int  (*tabs)(void* user, int action, int index, const char* url);
    int  (*clipboard)(void* user, int action, char* text, int cap);
    void (*status)(void* user, const char* text);
    void (*log)(void* user, int level, const char* text);
} ShellHost;

#define SHELL_ERR_BAD_KEY    (-1)
#define SHELL_ERR_READ_ONLY  (-2)
#define SHELL_ERR_DENIED     (-4)
```

绑定：`agave_webview_set_host(view, const ShellHost*)`；`NULL` 即卸载。
（`SHELL_ERR_STALE` 先不实现：`?rev=` 校验留到以后，见第 5 节。）

### 3.2 写入不丢数据：叶子键

- `set` 只接受叶子键（`settings.theme`、`settings.pages`、`downloads.dir`）；
  传容器键返回 `SHELL_ERR_READ_ONLY`。
- 集合（history/downloads）不提供整表写；只有 `query` + `action`。
- 版本号（`rev`）暂时不做：接口里没有，以后要加就是 `get` 结果里多一个字段，
  不破坏现有调用方。

### 3.3 存储：壳内部 SQLite

- 壳内部使用 SQLite 存**集合**：history、downloads、bookmarks、session。
  设置仍是 `prefs.txt`（少量、可手改）。
- 数据库 `profile/shell.db`；表结构自由，**ABI 不变**（只有 `get/set/query/action`）。
- 依赖：把 SQLite amalgamation 引入本仓库（来源：`E:\mybrowsers\agave\examples\touchweb\src\sqlite\`
  的 `sqlite3.c` 4.4MB + `sqlite3.h`，公有领域），放在 `browsershell/3rdparty/sqlite/`，
  编进 exe。只编译 `sqlite3.c`，不引 `shell.c`/扩展。

### 3.4 内部页：壳给资源，视图决定

```c
#define SHELL_SETTING_PAGE_URL       "minishell://settings"
#define SHELL_SETTING_PAGE_DATA_KEY  "settings"
#define SHELL_SETTING_PAGE_HTML_URL  "minishell://settings.html"   /* host->res() */
```

- 视图导航到 `minishell://settings` 时，壳**不拦截、不通知**。视图的处理方式自选：
  1. `host->res(user, SHELL_SETTING_PAGE_HTML_URL, buf, cap)` 取默认 HTML 自己渲染；
  2. 用 `get("settings.*")` 自己画原生界面；
  3. 什么都不画（`nullengine` 默认）——壳不管。
- 页面（如果有 JS）也走同一套 `get/set`；JS 投影由视图自己提供。

## 4. 分阶段

| 阶段 | 内容 | 依赖 | 验收 |
|---|---|---|---|
| **S1** | 扁平 `ShellHost` + `agave_webview_set_host`；`get/set/del/query/action`；壳内部 SQLite（history/downloads/bookmarks/session）；`res()` 先服务 `minishell://settings.html` / `newtab.html` / `downloads.html` | SQLite amalgamation | `nullengine` 与 `engine` 都能读到设置/历史；`settings-check` / `startup-check` 绿 |
| **S2** | 壳拦截 `minishell://` 改为**不做**：把默认 HTML 从 `mb_view.c` 搬到 `res()` 资源表；内置引擎改为用 `res()` + `load_html` | S1 | 两个后端都能显示 settings/newtab/downloads；`mb_view.c` 无页面 HTML |
| **S3** | 非模态 surface：菜单/对话框改成壳自绘 overlay，`menu/dialog` 走完成回调；`tabs`/`panel`/`popup`/`clipboard` | S2 | 菜单没有模态循环；`--ui-shot`、菜单脚本绿 |
| **S4** | 删除 `__agb_*` 兼容层与 scheme handler | S3 | 内部页在两后端一致；脚本全绿 |

## 5. 仍待确认 / 暂缓

1. `?rev=` 校验：按你的意见**先不做**，接口不出现；以后加字段即可。
2. SQLite 的 amalgamation 会作为第三方源码入库（4.4MB）。如果不想入库，可改成构建时
   从 agave 仓库复制——但那会跨仓库依赖，我倾向入库。
3. `panel` 的编号（查找条/下载/设置）由壳定义；视图只传编号，不需要枚举对齐。

## 6. 结论

- 扁平 ABI、视图全权决定内部页渲染、无模态循环、origin 限制、SQLite 内部存储——按此实施。
- S1 即可用 `nullengine` 验收：它没有页面，只调 `get/set/query` 和 `res()`。

