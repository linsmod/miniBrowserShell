# 工作流：把另一个引擎接成后端 DLL

适用于"让外壳跑在另一个引擎上，或验证后端 ABI 够不够用"的实验。
外壳只认 `AgaveViewOps`（`browsershell/src/agave_webview.h`），后端是 exe 旁的一个
DLL，导出 `agave_view_ops()`。

## 1. 引擎仓库与产物

| 引擎 | 仓库 | 构建目录 / 目标 | 产物 | 运行期依赖 |
|---|---|---|---|---|
| 内置（miniblink132） | 本仓库 | `browsershell/build-msvc`，`minishell` | 编进 exe | `mb132_x64.dll` |
| null 引擎（参考实现） | 本仓库 | 同上，`nullengine` | `nullengine.dll` | 无 |
| agave（实验） | `E:\mybrowsers\agave` | `build-zig-native`，目标 `agaveengine` | `agaveengine.dll` | `libagave.dll`、`antjsb.dll`（同目录） |

agave 侧的适配器源码在它自己的仓库里：`examples/shell_backend/agave_engine.c`
（`CMakeLists.txt` 的 `OPT_SHELL` 段，target `agaveengine`）。**本仓库不保存副本、
也不做跨仓库构建脚本**——那边构建完把 DLL 拷过来即可。

## 2. 构建 agave 后端并拷贝

```powershell
cd E:\mybrowsers\agave
cmake --build build-zig-native --target agaveengine

Copy-Item build-zig-native\agaveengine.dll `
          H:\迅雷下载\miniblink132_261110\browsershell\build-msvc\Release\
Copy-Item build-zig-native\libagave.dll `
          H:\迅雷下载\miniblink132_261110\browsershell\build-msvc\Release\
Copy-Item build-zig-native\antjsb.dll `
          H:\迅雷下载\miniblink132_261110\browsershell\build-msvc\Release\
```

（用 agave 自己的 CMake/ninja/zig-cc；不要另找 vcvars 之类。）

## 3. 运行

外壳**自动扫描**自己所在目录（`backend_scan.c`）：凡是导出 `agave_view_ops()` 的
DLL 都算后端，日志会列出来：

```
backend: ...\agaveengine.dll id=agaveengine ...
backend: ...\nullengine.dll id=nullengine ...
view backend: nullengine (backend dll)
backend dll: ...\nullengine.dll id=null name=Null engine (no pages) version=1.0 abi=1 caps=0x6C
```

选择方式（优先级从高到低）：

| 来源 | 写法 |
|---|---|
| 保存的偏好 | `prefs.txt` 里 `engine=<id 或 DLL 文件名>`；应用菜单 "Engine" 子菜单也写这个 |
| 环境变量 | `AGB_SHELL_BACKEND=<id>`，或 `AGB_SHELL_BACKEND_DLL=<绝对路径>` |
| null 引擎 | `AGB_SHELL_NULL=1`（旧名 `AGB_SHELL_OFFLINE`） |

```powershell
cd H:\迅雷下载\miniblink132_261110\browsershell
$env:AGB_SHELL_BACKEND = 'agaveengine'      # 或 nullengine
.\build-msvc\Release\minishell.exe
Remove-Item Env:AGB_SHELL_BACKEND
```

`AGB_SHELL_BACKEND_DLL` 仍可指向任意位置的 DLL（实验开关）；
缺 DLL 时外壳会写 `backend dll: cannot load ...` 并退回内置引擎。

后端可选导出 `agave_backend_info()`（`AgaveBackendInfo`：id/name/version/abi/caps，以及可选的
`check_deps(base_dir, err, n)`），外壳在加载时读取并打日志；没有它也不影响使用，名字退回文件名。

**ABI 版本必须一致，否则这个 DLL 会被拒绝**：加载日志里的 `abi=` 是 DLL 声明的
`AGW_ABI_VERSION`，当前主机是 `2`（46 项，末项 `set_host`）。用旧头文件编出来的 DLL
（比如 45 项、`abi=1`）会让主机读表尾内存，历史上就是在第一个标签崩在
`agave_webview_set_host`。现在的处理是：

```
backend dll: <path> id=... abi=1 caps=0x...
backend dll: <path> was built for abi 1, rebuild it for abi 2
backend dll: falling back to the built-in engine
```

改 `agave_webview.h` 的表项就要同时升 `AGW_ABI_VERSION`，并把所有后端（`nullengine.dll`、
agave 的 `agaveengine.dll`）按新头文件重编、重新拷到 `build-msvc\Release`。回归：
`tools/backend-abi-check.ps1`（现场编译一张 45 项的假 DLL）。

`check_deps` 的 `base_dir` 是**加载这个 DLL 的目录**（不是进程 cwd），依赖应当就在它旁边。
`agaveengine.dll` 用它检查 `antjsb.dll`；`nullengine.dll` 没有依赖。缺失时日志是：

```
backend dll: <path> cannot run: missing antjsb.dll in <dir>
backend dll: falling back to the built-in engine
```

（`libagave.dll` 这种导入表依赖在 `LoadLibrary` 阶段就失败，日志是 `cannot load ... (error 126)`。）

## 4. 验收要点

- 加载行出现，且没有 `falling back to the built-in engine`。
- 加载行的 `abi=` 与 `browsershell/src/agave_webview.h` 的 `AGW_ABI_VERSION` 相同
  （现在是 2）；不相同说明 DLL 是旧头文件编的，重编后再拷。
- 标签能创建（`tab create index=...`），窗口不白、不崩。

## 4.1 内部页（`minishell://`）是视图的责任

壳**不拦** `minishell://`（`docs/design-shell-host-api.md` §3.4）：视图自己调
`host->res("minishell://newtab.html")` 取默认内容再渲染。适配器没做这一步时，
`minishell://newtab` 会被原样交给引擎，引擎没有这个 scheme → 视图停在空文档占位帧
（agave 是 "AGAVE LOCAL RENDERER"），看起来像渲染坏了。

`agave_engine.c` 的 `ae_navigate_internal()` 已经按这个契约实现：
`newtab` / `settings` / `downloads` → `res()` → `load_html`，未知内部页给 not found。
适配器为此镜像了 `ShellHost` 到 `res` 为止的前缀（用表头的 `size` 判断能不能读）。

验隐藏运行（`tools/agave-internal-page-check.ps1` 是同一套断言）：

```
[agave] internal page minishell://newtab len=4768 (host->res minishell://newtab.html)
[agave] message: __agb_newtab_get__        <- 页面脚本真的跑了，桥装上了
```

页面把 HTML 写出来，用于排查引擎侧问题：

```powershell
$env:AGAVE_DUMP_INTERNAL = "$env:TEMP\settings.html"
```

**已知引擎问题**：`minishell://settings` 在 libagave 里必崩
（`libagave.dll+0x207a`，`read 0xffffffffffffffff`），用 agave 自己的
`agave_view_host.exe` 加载同一 HTML 同样 3/3 崩，删掉 `<style>` 就不崩。
与外壳无关，见 `issues/agave-settings-page-av.md`。
- 页面是否真的渲染要看后端：给 agave 跑 `AGB_TEST_NULL_DUMP=<png>` 可以把当前视图
  的 `paint_to` 结果存成图（这个钩子对任何后端都生效）。

## 5. 已知结论与缺口

2026-11-15 的实测（agave `agaveengine.dll`）：DLL 边界、加载、`navigate`、URL/标题/
进度回调、`paint_to` 都通；`eval` 恒返回 0、隐藏宿主时只出占位帧、9 项 op 只能伪造、
2 个回调（`on_favicon`/`on_focus`）引擎没有。完整的缺口与改进建议见
`docs/design-backend-abi.md`。

**第二个待接的引擎：dillo**（未开工）。dillo 的渲染核心 `dw/` 不依赖 FLTK、可用 mingw
直接编，HTML/CSS 走它自己的 `src/html.cc`，适配器需要自己实现 `dw::core::View`
（GDI → DIB）。仓库怎么放、里程碑与验收、无 JS/无 flexbox 的限制写在
`docs/todo-dillo-engine.md`，接的时候照本文件的流程走即可（唯一差别是它没有 autotools
产物，改用 `dilloengine/CMakeLists.txt` 只编 core 子集）。

## 6. 清理

实验产物（`agaveengine.dll` / `libagave.dll` / `antjsb.dll`）只存在于
`build-msvc/Release`，受 `.gitignore` 覆盖；换回内置引擎只需清掉
`AGB_SHELL_BACKEND_DLL` 和 `AGB_SHELL_NULL`。
