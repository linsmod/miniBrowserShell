# 设计：Shell 向引擎提供的主机服务 API（立项）

> **设计记录，冻结在 2026-11-15 的事实与提议上，不是现状。**
> 现状见 `browsershell/src/mb_view.c`（内部页 HTML + `minishell://` scheme handler）、
> `browsershell/src/main.c`（`__agb_*` 字符串协议）、`docs/design-backend-abi.md`（引擎侧 ABI）。

## 1. 为什么要立这个项

现在"引擎"和"外壳"的分工在**代码位置**上是清楚的，在**接口**上是混乱的：

- **数据在壳里**：settings、history、bookmarks、downloads、session、tabs、theme、zoom。
- **内部页的 HTML 在引擎适配层里**：`mb_view.c` 的 `minishell://settings` / `newtab` /
  `downloads` 由 miniblink 的 scheme handler 现场生成，页面里的控件再通过
  `agavePostMessage("__agb_settings_set__…")` 反过来问壳要数据。
- **界面在壳里**：菜单、标签搜索弹窗、查找条、状态气泡、对话框全是壳画的。
- **协议是临时字符串**：`__agb_settings_get__`、`__agb_newtab_get__`、
  `__agb_findcount__`、`__agb_exit__` …… 每加一个功能就多一个前缀，没有版本、没有错误码、
  没有线程约定，只有内置引擎能用（换 agave 立刻暴露：`minishell://` 直接
  `cannot implement`，页面脚本连 `agavePostMessage` 都没有）。

一句话：**引擎不知道自己该问谁要数据，也不知道能让壳做哪些界面动作**；壳把这些知识
写在了"某一个引擎的适配层"里。这个项要把这层变成显式、可版本化、引擎无关的接口。

## 2. 边界（评估结论）

| 归属 | 内容 | 现状载体 |
|---|---|---|
| 引擎 | 页面渲染、输入/IME、JS 运行时、网络、cookie/缓存 | `AgaveViewOps`（`agave_webview.h`） |
| 壳 | 设置、历史、书签、下载、会话/标签、主题、缩放、剪贴板 | `main.c` 的 `g_prefs` / `g_history` / `g_closed` / `g_downloads`（后者在 mb_view） |
| 壳 | 菜单、标签搜索、查找条、状态气泡、对话框、窗口按钮 | `ui_menu*` / `ui_tabsearch` / `ui_findbar` / `ui_statusbar` |
| 壳 | 内部页（settings / newtab / downloads）的**内容与数据** | 内容错位在 `mb_view.c` |
| 争议 | 内部页的**呈现方式**（HTML vs 原生绘制） | 应由引擎决定，壳只给内容/数据 |

结论：需要新增一个**反向**接口——以前是壳调引擎（`AgaveViewOps`），现在要允许
引擎（或内部页）调壳。它必须满足：

- 引擎无关：任何后端（内置 miniblink、agave、null）拿到同一份能力；
- 版本化：`size` + `version`，老引擎 + 新壳不能错位；
- 两种调用面：**引擎代码**（C，直接函数指针）与**页面脚本**（JS，异步）；
- 两者共享同一套方法名/参数/错误码，避免"壳里一套、页面里一套"。

## 3. 提议的接口形态

### 3.1 一份方法表，两个投影

```
              +---------------------------+
  engine C ---|  ShellHost (函数指针表)     |---+
              +---------------------------+   |
                                              v
                                   shell_api.c  方法分发（方法名/参数/错误码）
                                              ^
              +---------------------------+   |
 page JS  ---|  agave.shell.*  (postMessage)|---+
              +---------------------------+
```

`ShellHost` 是给引擎代码的 C 表；`agave.shell.*` 是同一批方法在页面里的异步投影
（用现有的 `agavePostMessage` 通道，改成版本化 JSON 信封）。页面永远拿不到 C 指针，
引擎也永远不解析页面字符串。

### 3.2 C 侧（草案）

```c
#define SHELL_HOST_VERSION 1u

typedef struct ShellMenuItem {
    const char* label;      /* UTF-8 */
    const char* shortcut;   /* 可空 */
    int         id;         /* 0 = 分隔符 */
    unsigned    flags;      /* 禁用 / 勾选 / 子菜单起点 */
    int         submenu;    /* 子菜单索引，-1 = 无 */
} ShellMenuItem;

typedef struct ShellHost {
    unsigned size;          /* sizeof(ShellHost) */
    unsigned version;
    void*    user;

    /* --- 数据 ------------------------------------------------------------ */
    /* 读一个数据块（JSON）。key: "settings" | "history?q=..." | "downloads"
     * | "bookmarks" | "session" | "tabs"。返回写出长度，0 = 没有，<0 = 错误。 */
    int (*data_get)(void* user, const char* key, char* out, int cap);
    /* 写回（JSON 合并语义按 key 定义）。返回 0 成功。 */
    int (*data_set)(void* user, const char* key, const char* json);
    /* 动作型数据：history.clear / downloads.cancel / downloads.open … */
    int (*data_do)(void* user, const char* action, const char* json);

    /* --- 界面 ------------------------------------------------------------ */
    /* 弹菜单。kind: 0 应用菜单、1 右键菜单、2 下拉；返回选中 id / 0 取消 / <0 错误。
     * 同步：在当前调用栈内跑模态循环（和 uiMenuHostRun 一致）。 */
    int (*ui_menu)(void* user, int kind, const ShellMenuItem* items, int count,
                   int x, int y);
    /* 面板开关：0 查找条、1 下载、2 设置侧栏…；visible 0/1。 */
    int (*ui_panel)(void* user, int panel, int visible);
    /* 轻量提示：状态气泡 / toast；ms=0 用默认时长。 */
    int (*ui_popup)(void* user, int kind, const char* text, int ms);
    /* 对话框：0 alert 1 confirm 2 prompt；返回 1 接受。 */
    int (*ui_dialog)(void* user, int kind, const char* text, const char* initial,
                     char* result, int cap);

    /* --- 标签/导航 ------------------------------------------------------- */
    /* action: 0 新标签、1 关闭、2 激活、3 导航当前标签；index<0 = 当前。 */
    int (*tabs)(void* user, int action, int index, const char* url);

    /* --- 杂项 ------------------------------------------------------------ */
    int (*clipboard)(void* user, int action /*0 get 1 set*/, char* text, int cap);
    void (*status)(void* user, const char* text);
    void (*log)(void* user, int level, const char* text);
} ShellHost;
```

创建视图时通过 `agave_webview_create_ex(parent, …, const ShellHost*)` 或
`agave_webview_set_host(view, const ShellHost*)` 绑定（后者更小，先做后者）。
**线程**：全部在 UI 线程调用；引擎在自己的线程上必须 `post` 过来（与现有回调一致）。

### 3.3 JS 侧（草案）

```js
const s = await agave.shell.data.get('settings');        // { theme, search, zoom, ... }
await agave.shell.data.set('settings', { theme: 'dark' });
const picked = await agave.shell.ui.menu([                // 返回 id 或 0
  { label: 'Copy', id: 1 }, { separator: true }, { label: 'Inspect', id: 2 },
], { x: 10, y: 20 });
await agave.shell.ui.panel('find', true);
agave.shell.tabs.open('https://example.com');
```

信封（替代今天的 `__agb_*` 前缀）：

```json
{"v":1,"id":42,"method":"data.get","params":{"key":"settings"}}
{"v":1,"id":42,"result":{...}}                     /* 或 */
{"v":1,"id":42,"error":{"code":"bad_key","message":"..."}}
```

旧的 `__agb_*` 字符串在 S2 继续被解析（作为兼容层），S4 之后删。

### 3.4 内部页与数据分离

内部页不再由某个引擎的 scheme handler 生成：

- 壳提供 `shellPage(id)` → `{ url, title, html }`（`src/shell_pages.c`），
  导航到 `minishell://…` 时壳**自己**截获，调后端的 `load_html(html, url)`；
- 页面里的控件只通过 `agave.shell.*` 读写数据，不再知道数据从哪来；
- 引擎可以不渲染 HTML（例如自己做原生设置界面），只要调用同一批方法。

## 4. 分阶段（每阶段可独立验收）

| 阶段 | 内容 | 依赖 | 验收 |
|---|---|---|---|
| **S1** | 内部页 HTML 从 `mb_view.c` 搬到 `shell_pages.c`；壳在导航 `minishell://*` 时改用 `load_html`；`settings-check` / `newtab-check` 仍绿；agave 后端能打开内部页 | 无 | 两个后端都能显示 settings/newtab/downloads；`mb_view.c` 不再有页面 HTML |
| **S2** | 新增 `src/shell_api.h/.c`：方法表 + JSON 信封；把现有 `__agb_*` 全部路由进来（行为不变）；`agave.shell.*` JS 投影 | S1 | `--probe --eval "agave.shell.data.get('settings')"` 拿到 JSON；旧前缀仍工作 |
| **S3** | `ShellHost` C 表 + `agave_webview_set_host`；先接 `ui_menu` / `ui_dialog` / `tabs`（引擎向壳要界面） | S2 | 一个测试后端能在页面里调用 `ui.menu` 拿到选择；`--ui-shot` 不受影响 |
| **S4** | 数据服务化：settings/history/downloads 由 `shell_api` 暴露；内部页改成纯客户端；删除 `mb_view.c` 的 scheme handler 与 `__agb_*` 兼容层 | S3 | 内部页在两个后端一致；`settings-check`/`newtab-check`/`downloads` 全绿 |

## 5. 需要你确认的范围（我可能漏了）

下面这些是不是也要进这套 API？我按"壳拥有、引擎可能要用"列：

- **history**：查询（分页/搜索）、清空、删除单条；
- **bookmarks**：链接右键"加书签"、书签菜单；
- **downloads**：列表、取消、打开所在目录（壳已有 job 表，但现在在 mb_view 里）；
- **session/tabs**：恢复、列出、切换、关闭、复制 URL；
- **find**：`ui.panel('find')` + 让壳执行查找（页内命中计数由引擎给）；
- **通知**：权限类提示（geolocation/通知请求）——需要壳弹"允许/拒绝"；
- **文件选择/下载保存**：引擎触发 `ui.dialog('save')`，壳返回路径；
- **拖放**：页面拖出链接/图片到桌面（壳实现）；
- **主题/字体/缩放**：页面读、壳写，变更时推送；
- **剪贴板**：读写（已有 `clipboard` 位）；
- **右键菜单的"引擎命令"**：壳弹菜单，选中项回传给引擎执行（`context_command` 的反向）。

## 6. 风险与取舍

1. **两套投影必须同源**：任何方法都要在 C 表和 JS 投影里同时出现，否则会出现
   "页面能做的事引擎不能做"。用一张 `shell_api_methods.def` 生成两侧。
2. **同步菜单会重入**：`ui_menu` 在引擎调用栈里跑模态循环，必须规定"菜单期间不得回调引擎"，
   或只允许 `post` 到引擎线程。
3. **ABI 版本**：`ShellHost.size/version` 与 `AgaveViewOps` 一样，缺字段按 size 判断。
4. **权限**：数据 API 只应对内部页开放（普通网页不应能读 history）。用 URL origin 判定，
   协议里带 `origin`，壳侧校验。
5. **不要把渲染决策塞进壳**：壳给内容和数据，HTML/原生由引擎选；`shellPage()` 返回 HTML
   是默认实现，不是唯一实现。

## 7. 结论

- 这个项该独立立项：它同时解决"内部页绑死 miniblink"和"引擎无法请求壳界面"两个问题，
  且是 agave 后端能不能真正跑起来的前提。
- 推荐按 S1→S4 走，先做 S1（纯搬迁、风险最低、立刻让 agave 打开内部页），再做 S2
  （协议统一），S3/S4 视需要。
- 需要你先确认第 5 节的范围清单，以及是否接受"先 `agave_webview_set_host` 注入，
  以后再谈 `create_ex`"的绑定方式。
