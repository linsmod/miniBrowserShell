# 设计：后端 ABI 与"接一个真引擎"的缺口（2026-11-15 实测）

> 这是一份**实验记录 + 接口建议**，不是现状描述。现状见
> `browsershell/src/agave_webview.h`（`AgaveViewOps`）与 `view_ops.c`（加载器）。
> 实验对象：`E:\mybrowsers\agave`（agave 引擎），产物 `agaveengine.dll`。

## 1. 实验做了什么

在 agave 自己的构建目录（`build-zig-native`，CMake + ninja + zig-cc）里加了一个
target `agaveengine`，源码 `examples/shell_backend/agave_engine.c`：它实现外壳的
`AgaveViewOps`，每个入口转发到 agave 的 36 个 `agave_webview_*` 公共函数，导出
`agave_view_ops()`。编译完把 `agaveengine.dll`（以及运行期依赖 `libagave.dll`、
`antjsb.dll`）拷到 `browsershell/build-msvc/Release/`，用
`AGB_SHELL_BACKEND_DLL=<那个 dll>` + `AGB_SHELL_NULL=1` 启动外壳。

## 2. 实测结果

能工作的（经由 DLL，外壳代码零改动）：

- 加载与 ABI：`LoadLibrary` → `agave_view_ops()` → 45 项表；`create` 建出 agave 的
  子窗口控件（`hwnd()` 非空，于是外壳走"子窗口呈现"那条路径）。
- `set_rect` / `set_visible` / `navigate` / `stop` / `reload` / `set_zoom` /
  `set_device_scale` / `set_user_agent` / `set_download_dir` / `search` /
  `post_message` / `set_probe_modifiers` / `can_back` / `can_forward`。
- 回调：`on_url` / `on_title` / `on_progress`（probe 打印
  `progress finished`，`main url=` 正确）。
- **页面渲染**：`paint_to` 出的是真实页面（`AGB_TEST_NULL_DUMP_MS` 延迟抓帧）。
  早先"只有 renderer brand"是**抓帧时机**问题——启动钩子在导航前就抓了。
- **`eval` + 页面→宿主消息**：修完下面两条后，页面 `agavePostMessage(...)` 能到宿主，
  `--probe --eval "probeExit(7)"` 真的退出 7。

实测中修掉的两个**适配器**问题（不是引擎问题）：

1. **返回值约定不同**：agave 的 `agave_webview_eval` / `editor_command` 返回
   `AgwCommandStatus`，`AGW_CMD_OK == 0`；宿主 ABI 约定"非 0 = 已排队"。适配器原来
   直传，宿主把成功当失败，脚本永远不执行。现在映射 `status == AGW_CMD_OK`。
2. **页面侧桥接缺失**：引擎只暴露原生 `__agbPostMessage` / `__agbDialog` /
   `__agbCloseWindow`，**没有** `agavePostMessage`；agave 自己的 shell 靠注入
   `build-zig-native/prelude.js` 补上。我们的 prelude 写在 `mb_view.c` 里（用 miniblink
   的 `mbQuery`），只对内置引擎有效 → agave 下页面脚本抛
   `ReferenceError: 'agavePostMessage' is not defined`。现在 agaveengine 在加载完成时
   注入幂等桥接（`agavePostMessage` → `__agbPostMessage`，并补 `alert`）。

**仍然缺的（结构性问题，不是配置）**：

- `minishell://` 内部页（settings / newtab / downloads）由 `mb_view.c` 的 miniblink
  scheme handler 提供；agave 下 `[nav] cannot implement code=406002`。内部页要么做成
  后端无关的 `load_html` 数据源，要么后端各自实现该 scheme。
- `fetch`（favicon）、`context_command`、`has_document`、`kill_focus`、
  `reload_hard`、`set_input_capture`、`set_resize_edge`、`set_profile_dir`、
  `shutdown` 仍需伪造（见下表）。
- 引擎不提供 `on_favicon` / `on_focus` 回调。
- 输入/IME/光标仍然走引擎自己的子窗口，未被宿主接管（P2b 未做）。

## 3. 不能工作的 / 需要伪造的

| op | 处理 | 原因 |
|---|---|---|
| `fetch` | 返回 0 | 引擎没有请求 API → favicon 链路直接断 |
| `context_command` | 返回 0 | 上下文菜单回调没有命令 id，无法执行 |
| `has_document` | 用 `on_progress(finished)` 记账 | 引擎无查询接口 |
| `kill_focus` | `SetFocus(NULL)` | 引擎无对应入口 |
| `reload_hard` | 退化成 `reload` | 无绕缓存变体 |
| `set_input_capture` | 空实现（只记状态） | 引擎自己持有窗口输入 |
| `set_resize_edge` | 空实现 | 引擎自己做命中测试 |
| `set_profile_dir` | 空实现 | 引擎 API 没有 profile 根 |
| `shutdown` | 空实现 | 引擎没有进程级 teardown |

引擎提供不了的回调：`on_favicon`、`on_focus`（agave 的回调表里没有这两项）。

语义层面的问题（跑起来才暴露的）：

1. **`agave_webview_eval` 对每个脚本都返回 0**（prelude 604 字节、53、81 字节各一次），
   即使 `progress finished` 且 URL 正确。于是 probe 的 `--eval`、以及外壳所有
   "页面脚本"路径在这条后端上都不通。我们的 ABI 没有"为什么没执行"的返回值，
   只能靠异步 `on_command_dropped`，而这里引擎也没发。
2. **隐藏宿主时不渲染页面**：`paint_to` 拿到的是占位帧。内置 framebuffer 后端在隐藏
   状态下照样出帧，所以"隐藏也能画"是外壳现有的测试前提，但接口里没有任何一处
   声明"这个后端在什么条件下渲染"。
3. **呈现模型靠 `hwnd()` 猜**：返回非空 = 子窗口模式，返回 NULL = 图层模式。两个后端
   的行为差异（输入、光标、IME、重绘时机）完全由这一个指针隐式决定。
4. **没有重绘/脏区回调**：外壳只能轮询 `has_frame` / `request_frame`。真实的引擎
   （包括我们自己的 mb_view）内部都有脏矩形，这是最该暴露的信号。
5. **没有光标回调**：无窗口后端无法告诉外壳"现在是手型还是 I 型"。
6. **没有 IME / caret 契约**：页面没有 HWND 时，外壳无法把 IME 候选窗定位到页面光标。
7. **ABI 没有版本协商**：DLL 导出一个裸表；加一个 op 就会静默错位。适配器还必须
   自己重声明 `AgaveViewOps` / `AgaveWebViewCallback`——agave 的同名头文件与外壳的
   冲突，两边不能同时 include。

## 3. 建议（按优先级）

### 3.0 已落地：基本信息接口

2026-11-15 之后，后端 DLL 可以导出

```c
#define AGW_ABI_VERSION 1u
typedef struct AgaveBackendInfo {
    unsigned    size;         /* 生产者侧的 sizeof */
    unsigned    abi_version;
    const char* id;           /* "null" / "agaveengine" / ... */
    const char* name;         /* 菜单显示名 */
    const char* version;
    unsigned    capabilities; /* AGW_CAP_* */
    /* 可选（size 覆盖到才有）：运行时依赖是否就位。base_dir 是主机加载这个 DLL 的
     * 目录（UTF-8），依赖就在它旁边——不是进程 cwd。返回 1 就绪；0 时把原因写进
     * err。主机加载后立即调用，失败就说明原因并退回内置引擎。 */
    int (*check_deps)(const char* base_dir, char* err, int err_size);
} AgaveBackendInfo;
const AgaveBackendInfo* agave_backend_info(void);
```

外壳启动时扫描 exe 目录（`backend_scan.c`，`LoadLibraryEx(DONT_RESOLVE_DLL_REFERENCES)`
只读导出表，不跑 DllMain），枚举出所有导出 `agave_view_ops()` 的 DLL；选中后加载时
读取 info、跑 `check_deps`、打日志，菜单/偏好按 `id` 或文件名选择。
`nullengine.dll`（无依赖）与 `agaveengine.dll`（需要 `antjsb.dll` 在它旁边）都已实现。

注意：**加载期依赖**（DLL 导入表）在 `check_deps` 之前就决定成败——
`agaveengine.dll` 依赖 `libagave.dll`，缺了会直接 `LoadLibrary` 失败（error 126），
主机日志写 `cannot load ... (error 126)` 再退回；`check_deps` 管的是"能加载但跑不起来"
的那类依赖（`antjsb.dll` 这类运行期才加载的）。

### 3.1 ABI 版本：现在会拒绝旧表（2026-11-15 落地）

`abi_version` 已经参与决策，不再只是记录：

- 主机加载 DLL 后先读 `agave_backend_info()`；`abi_version < AGW_ABI_VERSION`（现在是 2）
  就**拒绝**这个 DLL，日志写 `was built for abi 1, rebuild it for abi 2`，然后退回内置引擎。
  这条检查是被真实崩溃逼出来的：ABI 1 的表只有 45 项，主机调用第 46 项 `set_host` 时
  读到了表后面的内存（`ACCESS_VIOLATION` in `agave_webview_set_host`，第一个标签就崩）。
- DLL 完全没有 `agave_backend_info()` 时表长未知，主机把主机服务关掉（`set_host` 不调用），
  但仍然可以使用这个后端。
- `agave_webview_set_host()` 自己也再判一次能力（`agaveViewSupportsHost()`），
  谁把守卫改坏了也不会走到表尾之外。
- 回归：`tools/backend-abi-check.ps1` 现场编译 `tools/backend-abi/old_abi.c`
  （一张 45 项、声明 `abi_version=1` 的表）并用 `AGB_SHELL_BACKEND_DLL` 指给外壳，
  断言"读出版本 → 说明原因 → 退回内置引擎 → 标签仍然建得出来 → 没有崩溃报告"。

比"拒绝"更彻底的做法是两边协商表长：

```c
const AgaveViewOps* agave_view_ops(unsigned host_abi, unsigned* struct_size);
```

主机传自己的版本和期望的 `sizeof(AgaveViewOps)`；DLL 返回表并回填它认识的尺寸，两边都按
`min(size)` 读，老 DLL + 新主机不会错位。这需要改导出签名（所有后端一起改），
当前用"拒绝 + 回退"保证不崩，协商留到有第二个后端要跨版本时再做。

### 3.2 补两个最贵的回调

```c
/* 页面画了一块：x,y,cx,cy 是脏矩形（设备像素）。这是唯一能替代轮询的信号。 */
void (*on_frame)(AgaveWebView* view, int x, int y, int cx, int cy, void* user);
/* 指针形状：0=箭头 1=手型 2=I 型 3=十字 4=等待 …… 主机据此 SetCursor。 */
void (*on_cursor)(AgaveWebView* view, int cursor, void* user);
```

`on_favicon` / `on_focus` 已经是外壳需要的（内置后端有），引擎侧补上即可。

### 3.3 把"呈现方式"和"能力"变成声明而不是推断

```c
typedef enum { AGW_PRESENT_CHILD_WINDOW = 0, AGW_PRESENT_SURFACE = 1 } AgwPresent;
int (*presentation)(AgaveWebView* view);       /* 外壳据此选绘制/输入路径 */
unsigned (*capabilities)(void);                /* bitmask：eval / fetch / ime / damage ... */
```

这样"这个后端支持 eval 吗""能不能在隐藏时出帧"变成可查询的事实，而不是靠试。

### 3.4 页面级输入/IME 的最小契约

```c
int (*caret_rect)(AgaveWebView* view, int* x, int* y, int* w, int* h); /* IME 定位 */
void (*set_ime_composition)(AgaveWebView* view, int on);               /* 组合态 */
```

### 3.5 `eval` 的失败要可见

`on_command_dropped(kind="eval", reason=...)` 已经存在；引擎应当在拒绝时发它，
而不是让 `eval` 静默返回 0。外壳的 probe 就是靠这个判断"脚本跑了没有"。

## 4. 结论

- 45 项 op 对"窗口控件型"引擎是**够用**的：DLL 边界、加载、导航、回调、取帧都通了，
  外壳一行没改。（现在是 46 项：多了 `set_host`，见 `docs/design-shell-host-api.md`。）
- 对"无窗口/要自己合成"的引擎，缺的是**信号**（脏区、光标、IME 定位、能力声明），
  而不是命令项。ABI 版本守卫已经做了（3.1）：旧表会被拒绝并退回内置引擎，不再越界。
- 下一步优先做 3.2（`on_frame`/`on_cursor`），它直接决定 P2b（页面作为图层）能不能落地；
  3.1 里真正的"表长协商"要等有第二个跨版本的后端时再做，现在靠拒绝 + 回退保证不崩。
