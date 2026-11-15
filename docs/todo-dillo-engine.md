# 计划：dillo 引擎后端（`dilloengine.dll`）

状态：**未开工**（2026-11-15 立项，用户决定暂缓）。本文件是恢复工作时的自包含入口。

目标：让 MiniShell 能跑在 **dillo**（Layout/Widget 渲染核心）上——后端是一个实现
`AgaveViewOps`（`browsershell/src/agave_webview.h`，ABI 2）的 DLL，和 `agaveengine.dll`
平级，由 `AGB_SHELL_BACKEND=dilloengine` 或 `prefs.txt` 的 `engine=` 选择。

## 1. 仓库与环境（2026-11-15 核对）

| 项 | 值 |
|---|---|
| 官方仓库 | `https://git.dillo-browser.org/dillo`（自建 cgit；`784bedf8` 2026-10-11） |
| 镜像 | `https://codeberg.org/dillo/dillo`、`https://git.sr.ht/~dillo/dillo`（与官方同 commit） |
| 已停更 | `https://github.com/dillo-browser/dillo`（首页 "NO LONGER UPDATED"，迁移公告 2025-11-30；现停在 `6856c501`） |
| 新 clone（本计划用） | `E:\mybrowsers\dillo-master`（`784bedf8`，干净） |
| 旧的三个副本 | `E:\mybrowsers\dillo`（已更新到 `784bedf8`，加了 remote `official`；`stash@{0}` 里只有 README 删除 + 模式噪音，可丢）<br>`E:\mybrowsers\dillo-browser`（+1 本地提交：CMake 构建系统，尚未合并）<br>`E:\mybrowsers\dillo_elink`（+15 WIP 提交 + 大量未跟踪 elinks 源码，**不要动**） |

本地工具链：`C:\msys64\mingw64\g++.exe`（DLL 用它，带 C++ 运行时），VS 2022 也在。

## 2. 可行性验证（已实测，不是推测）

- **`dw/` 渲染核心不依赖 FLTK**：44 个 `.cc` 里 core 那批（`layout` / `textblock` /
  `widget` / `table` / `style` / `oof*` …）没有任何 `<FL/…>` 或 `fltk::`；FLTK 只在
  `dw/fltk*.cc`（`libDw-fltk.a`，见 `dw/Makefile.am` 的三库切分）。
- **mingw 能直接编 core**（只缺 configure 生成的 `config.h`）：

  ```powershell
  cd E:\mybrowsers\dillo-master
  # 最小 config.h：DILLO_VERSION / PACKAGE / HAVE_STDINT_H … 写到任意目录
  & C:\msys64\mingw64\bin\g++.exe -c dw\textblock.cc -o $env:TEMP\tb.o `
      -I. -Idw -Ilout '-I<config.h 所在目录>'     # exit=0
  ```

  注意 PowerShell 里 `-I$var` 不一定能正确展开，写引号里的字面路径最稳。
- **`src/html.cc` 的 app 依赖比想象小**：4471 行，但直接用到 `BrowserWindow` 的只有
  5 个成员（`num_page_bugs` / `page_bugs` / `ui` / `zoom`），`Cache` 只出现在注释里。
  所以 shim 主要是：`bw.h`（BrowserWindow 壳）、`prefs.h`、`uicmd.hh`、`history.h`、
  `menu.hh`、`capi.h`。
- dillo 的 HTML/CSS 解析是 `src/html.cc` + `src/styleengine.cc` + `src/cssparser.cc`
  （`+ src/table.cc` / `src/form.cc` 等 dw 扩展），没有第二条路可复用。

## 3. 架构与代码落位

```
dlib(C) + lout + dw/core              ← 布局/控件树，纯 C++，无 FLTK
        ↑
dilloengine/dillo_gdi_view.{cc,hh}    ← 我们实现 dw::core::View / Platform / Font / Imgbuf
                                        GDI 画进 32 位 DIB（外壳的 framebuffer）
        ↑
src/html.cc + styleengine + cssparser ← dillo 自己的 HTML/CSS
        ↑
dilloengine/shim/                     ← BrowserWindow / Prefs / uicmd / history / menu / capi 空实现
        ↑
dilloengine/dillo_engine.c            ← agave_view_ops()（46 项，镜像浏览器外壳头文件）
```

- 全部代码进 **dillo 仓库**的 `dilloengine/` 子目录（自带 `CMakeLists.txt`，不经 autotools）；
  外壳仓库只记录构建/拷贝方式，不存副本——与 `workflows/wf-attach-engine-backend.md` 的约定一致。
- 产物：`dilloengine.dll`（+ mingw 运行库，静态链接 `-static-libstdc++ -static-libgcc`，避免额外 DLL），
  拷到 `browsershell\build-msvc\Release\`。
- 外壳侧**一行不用改**：`view_ops.c` 会按 `agave_view_ops()` 自动扫描到它。

## 4. 里程碑（每步有验收，按序做）

| 步骤 | 内容 | 验收 | 预估 |
|---|---|---|---|
| **M0** | dlib+lout+dw core 用 mingw 编静态库；写 `dillo_gdi_view`（字体/线/矩形/裁剪 → DIB）；`dilloengine/tools/dw_shot.exe` 手搭控件树出 PNG | PNG 里标题/段落/链接排版正确，滚动偏移正确 | 1–2h |
| **M1** | 接 `src/html.cc` + `styleengine` + `cssparser` + `table`/`form`，补齐 `shim/`；批量渲染 `test/html/*.html` | 真实 HTML（含 CSS）能出图且不崩 | 1–2 天 |
| **M2** | 图片（dillo 的 PNG/JPEG/GIF 解码，或 WIC 兜底）、CSS 细节；`--shot <url> <png>` 回归入口 | 含图片的页面出图 | ~1 天 |
| **M3** | `dilloengine.dll`：`AgaveViewOps` 全表（create/destroy/navigate/load_html/paint_to/set_rect/zoom/输入/滚动/回调/`set_host`）；`minishell://` 走 `host->res()`；http(s) 由适配器自己用 WinHTTP 抓后 `load_html` | `AGB_SHELL_BACKEND=dilloengine` 隐藏跑：`internal page … len=`、`ABG_TEST_NULL_DUMP` 出的表面不是占位帧、`tab create` 正常；新增 `tools/dillo-engine-check.ps1` | ~1 天 |

## 5. 已定 / 待定

- 已定：适配器代码归 dillo 仓库；DLL 放 exe 旁；内部页按 `docs/design-shell-host-api.md` §3.4
  由视图调 `host->res()` 自己渲染；http(s) 由适配器用 WinHTTP 抓（绕开 dillo 的 POSIX IO 与 dpi 子进程）。
- 待定（开工前问）：
  1. 范围是 M0–M3 全做，还是先 M0+M1（能渲染网页、先不接外壳）；
  2. 网络用 WinHTTP 这一条是否接受（另一条是移植 dillo 的 `src/IO`，工作量大得多）。

## 6. 必须接受的限制（dillo 本身决定）

- **无 JS**：dillo 核心没有 JS 引擎（`dillo_elink` 那个 QuickJS 实验是另一条线，不并进来）。
  因此 `minishell://settings` / `newtab` 能出文字但**脚本不跑**（主题、搜索框提交失效）；
  依赖 JS 的网页只能看静态内容。
- **无 flexbox**：dillo 的 CSS 支持停在 2008 年那套，我们的内部页布局会明显变形。
- 字体度量来自 GDI（`GetTextExtentPoint32`），与 dillo 在 FLTK 下的字宽有差异，换行点可能不同。

## 7. 相关

- `docs/design-backend-abi.md`：后端 ABI 与缺口（ABI 2 = 46 项，末项 `set_host`）
- `workflows/wf-attach-engine-backend.md`：接一个真引擎的构建/拷贝/选择方式（以 agave 为样例）
- `tools/backend-abi-check.ps1`、`tools/agave-internal-page-check.ps1`：现有两个后端回归脚本，可照抄成 dillo 版
