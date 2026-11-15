# 设计：Shell 向视图提供的主机服务 API（立项，2026-11-15 修订）

> **设计记录，冻结在 2026-11-15 的提议上，不是现状。**
> 现状见 `browsershell/src/main.c`（`__agb_*` 字符串协议）、
> `browsershell/src/mb_view.c`（内部页 HTML + `minishell://` scheme handler）、
> `docs/design-backend-abi.md`（视图侧 ABI）。

## 0. 修订说明（重要）

第一版把这件事写成了"给网页提供 JS 接口"。现按实际边界修正：

- **视图不一定有页面**，也不一定有 JS 引擎。默认后端就可能是 `nullengine`
  （无窗口、无文档、无网络），它照样要能参与设置页、下载、菜单这些流程。
- 所以**主体是 C 接口**：一张由壳实现、交给视图调用的主机服务表。
- **渲染方式、要不要 JS，是视图自己的事**：视图可以用 HTML + JS 引擎，也可以自己画
  原生界面，也可以什么都不画。壳只提供**数据**和**壳自身的界面动作**。
- 因此不存在"内置引擎"这个特权：`engine` / `agaveengine` / `nullengine` 以及将来任何
  后端，拿到的都是同一张表，没有谁是特例。

## 1. 为什么要立这个项

壳与视图的分工在**代码位置**上清楚，在**接口**上混乱：

- **数据在壳里**：settings、history、bookmarks、downloads、session、tabs、theme、zoom。
- **内部页的 HTML 却在某一个适配层里**：`mb_view.c` 的 `minishell://settings` /
  `newtab` / `downloads` 由 miniblink 的 scheme handler 现场生成，页面再用
  `agavePostMessage("__agb_settings_set__…")` 反过来问壳要数据。
- **界面在壳里**：菜单、标签搜索弹窗、查找条、状态气泡、对话框、窗口按钮。
- **协议是临时字符串**：`__agb_settings_get__`、`__agb_newtab_get__`、
  `__agb_findcount__`、`__agb_exit__` …… 没有版本、没有错误码、没有线程约定，
  且只有"有页面、有 JS"的视图能用。

一句话：**视图不知道自己该问谁要数据，也不知道能让壳做哪些界面动作**，而壳把这些知识
写进了"某一个视图的适配层"。这个项把它变成显式、可版本化、与渲染方式无关的接口。

## 2. 边界（评估结论）

| 归属 | 内容 | 现状载体 |
|---|---|---|
| 视图 | 渲染方式（HTML/原生/空白）、输入/IME、JS 运行时、网络、cookie/缓存 | `AgaveViewOps`（`agave_webview.h`） |
| 壳 | 设置、历史、书签、下载、会话/标签、主题、缩放、剪贴板 | `main.c` 的 `g_prefs` / `g_history` / `g_closed` / 下载 job 表 |
| 壳 | 菜单、标签搜索、查找条、状态气泡、对话框、窗口按钮 | `ui_menu*` / `ui_tabsearch` / `ui_findbar` / `ui_statusbar` |
| 壳 | 内部页的**内容与数据**（HTML 只是默认形态之一） | 内容错位在 `mb_view.c` |

约束：

- **视图可以完全无页面**：所有主机方法必须在"没有文档、没有 JS 引擎"的视图上也能调用
  （`nullengine` 就是验收用例）。
- **壳不要求视图渲染任何东西**：壳的菜单/设置/下载界面不依赖某个视图的存在。
- **渲染决策属于视图**：壳给数据、给可选内容，不规定怎么画。

## 3. 接口形态

### 3.1 主接口：C 主机服务表

壳在视图创建后（或创建时）交给视图一张表；视图在自己的 UI 线程调用，壳实现。
线程约定与现有回调一致：**全部在 UI 线程**；视图若在自己的引擎线程上，必须 `post` 过来。

```c
#define SHELL_HOST_VERSION 1u

typedef struct ShellMenuItem {
    const char* label;      /* UTF-8 */
    const char* shortcut;   /* 可空 */
    int         id;         /* 0 = 分隔符 */
    unsigned    flags;      /* 禁用 / 勾选 */
    int         submenu;    /* 子菜单索引，-1 = 无 */
} ShellMenuItem;

typedef struct ShellHost {
    unsigned size;          /* sizeof(ShellHost)，用于字段级别的向后兼容 */
    unsigned version;
    void*    user;

    /* --- 数据（JSON 进、JSON 出，与渲染方式无关） ------------------------- */
    /* key: "settings" | "history?q=…" | "downloads" | "bookmarks" | "session"
     *      | "tabs" | "page?name=settings"（可选的默认内容）
     * 返回写出的字节数；0 = 无此数据；<0 = 错误。 */
    int (*data_get)(void* user, const char* key, char* out, int cap);
    /* 写回（按 key 定义的合并语义）。返回 0 成功。 */
    int (*data_set)(void* user, const char* key, const char* json);
    /* 动作：history.clear / downloads.cancel / downloads.reveal / session.restore … */
    int (*data_do)(void* user, const char* action, const char* json);

    /* --- 壳的界面动作 ---------------------------------------------------- */
    /* kind: 0 应用菜单、1 右键菜单、2 下拉。返回选中 id / 0 取消 / <0 错误。 */
    int (*ui_menu)(void* user, int kind, const ShellMenuItem* items, int count,
                   int x, int y);
    /* panel: 0 查找条、1 下载、2 设置…（壳定义）；visible 0/1。 */
    int (*ui_panel)(void* user, int panel, int visible);
    /* 状态气泡 / toast；ms=0 用默认时长。 */
    int (*ui_popup)(void* user, int kind, const char* text, int ms);
    /* 对话框：0 alert、1 confirm、2 prompt；返回 1 接受。 */
    int (*ui_dialog)(void* user, int kind, const char* text, const char* initial,
                     char* result, int cap);

    /* --- 标签 / 导航 ----------------------------------------------------- */
    /* action: 0 新标签、1 关闭、2 激活、3 当前标签导航；index<0 = 当前。 */
    int (*tabs)(void* user, int action, int index, const char* url);

    /* --- 杂项 ------------------------------------------------------------ */
    int  (*clipboard)(void* user, int action /*0 get 1 set*/, char* text, int cap);
    void (*status)(void* user, const char* text);
    void (*log)(void* user, int level, const char* text);
} ShellHost;
```

绑定方式先做最小改动：`agave_webview_set_host(view, const ShellHost*)`（可空，卸载）。
以后需要"创建即绑定"再加 `create_ex`。

### 3.2 JS 投影：可选，属于视图

如果某个视图选择"用 HTML + JS 引擎渲染"，它可以自己把这套方法投影成页面 API，
例如 `agave.shell.data.get('settings')`。**壳不依赖它**：没有 JS 的视图调用 C 表即可。

约定（仅当视图选择投影时）：

```json
{"v":1,"id":42,"method":"data.get","params":{"key":"settings"}}
{"v":1,"id":42,"result":{...}}     或     {"v":1,"id":42,"error":{"code":"bad_key"}}
```

现有的 `__agb_*` 字符串协议在过渡期继续解析，之后删除。

### 3.3 内部页：内容与数据分开，且不是必需的

- **数据**永远通过 `data_get/set/do`；
- **默认内容**可选：`data_get("page?name=settings")` 返回一段 HTML，视图想用就用，
  想自己画原生界面就不用；
- 导航到 `minishell://…` 由壳拦截：要么把默认 HTML 交给视图（`load_html`），
  要么通知视图"这是内部页 X，你自己处理"（`tabs` 之外再加一个 `internal_page` 通知？
  ——第 5 节待确认）。

## 4. 分阶段

| 阶段 | 内容 | 依赖 | 验收 |
|---|---|---|---|
| **S1** | `ShellHost` C 表 + `agave_webview_set_host`；先接 `data_get/set`（settings、downloads、history）与 `ui_dialog`、`ui_menu` | 无 | `nullengine` 与 `engine` 都能调用同一批方法拿到设置/历史；`--ui-shot`、`settings-check` 仍绿 |
| **S2** | 内部页数据服务化：`page?name=…` 返回 HTML；壳拦截 `minishell://` 并 `load_html`；`mb_view.c` 不再有页面 HTML | S1 | 两个后端都能显示 settings/newtab/downloads；`mb_view.c` 无页面内容 |
| **S3** | 其余动作：`tabs`、`ui_panel`、`ui_popup`、`clipboard`、`data_do` | S2 | 视图能开关查找条、开新标签、写剪贴板 |
| **S4** | 删除 `__agb_*` 兼容层；视图侧按需自行提供 JS 投影 | S3 | 内部页在两个后端行为一致；脚本全绿 |

顺序刻意把"C 表"放最前：它不依赖任何页面/JS，`nullengine` 就能验收。

## 5. 需要你确认的范围

- **章节归属**：数据类（settings/history/bookmarks/downloads/session/tabs）与界面类
  （菜单/面板/弹窗/对话框/标签/剪贴板/状态）是否就这两组，还有没有第三组
  （例如通知权限、文件选择、拖放、打印）？
- **内部页**：壳拦截 `minishell://` 之后，是**总是**交给视图默认 HTML，还是允许视图
  声明"我自己处理内部页"（例如 agave 用原生设置界面）？我倾向后者：给一个
  `internal_page(url)` 通知 + `page?name=` 数据，视图二选一。
- **同步 vs 异步**：`ui_menu` 会跑模态循环（和 `uiMenuHostRun` 一致），其余全部同步返回。
  菜单期间禁止回调引擎，除非视图 `post` 回去。接受吗？
- **权限**：数据方法只对"壳自己发起的内部页"或"视图声明可信"开放；普通网页即使有 JS
  投影也读不到 history。这个默认可以吗？

## 6. 风险

1. **一张表两个消费者**（引擎代码 + 可选的 JS 投影）容易不同步；若视图自己投影，则由
   视图负责，壳只保证 C 表稳定。
2. **同步菜单重入**：必须写清"菜单期间不得回调视图"，否则引擎状态可能被半途改变。
3. **ABI 版本**：`size`/`version` 与 `AgaveViewOps` 同样的兼容规则。
4. **默认后端是 nullengine**：所有方法必须能在"没有文档"的视图上用，测试就用它验收。

## 7. 结论

- 该独立立项；S1 是纯新增接口（不改现有行为），风险最低，且 `nullengine` 就能验收。
- 渲染方式、JS 引擎、是否画界面全部留给视图；壳只提供数据与壳自身的 UI 动作。
- 需要你先确认第 5 节的四个问题，再开 S1。
