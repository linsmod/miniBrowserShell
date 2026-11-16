# 工具索引（tools/INDEX.md）

MiniShell 的可执行脚本都在 `browsershell/tools/`（构建目录 `browsershell/build-msvc`）。
这里是按用途的索引；每条细节（参数、断言）也写在 `browsershell/AGENTS.md` 的工具表里。

## 探针与截图

| 脚本 | 用途 |
|---|---|
| `browsershell/tools/probe.ps1` | headless 探针：`-Url -Eval -EvalFile -Inject -Wait -Settle -Timeout [-PassThru]`，退出码是权威判据 |
| `browsershell/tools/screenshot.ps1` | headless 截图（控件自己的 mirror buffer，窗口不显示）：`-Url -Out [-Rect]` |
| `browsershell/tools/offscreen-probe.ps1` | 只依赖 `mb132_x64.dll` 的非控件（离屏）能力探针，见 `docs/arch-mb-offscreen.md` |
| `browsershell/tools/inspect-check.ps1` | F12 元素标记页面的回归 |
| `browsershell/tools/inspect_hang.ps1` | 卡死时挂 cdb 抓全线程栈（只读） |

## lite 壳（minishell2.exe）

| 脚本 | 用途 |
|---|---|
| `browsershell/tools/lite-unit.ps1` | 跑 `minishell2.exe --unit`：`app_tabs` 纯模型单元测试，无窗口、无引擎；lite 壳唯一的自动验证 |

## 功能回归（headless）

| 脚本 | 用途 |
|---|---|
| `browsershell/tools/settings-check.ps1` | 设置页双向协议（主题/搜索/缩放/启动/引擎/版本链接） |
| `browsershell/tools/settings-restore-check.ps1` | 恢复会话时后台 settings 页也能拿到值 |
| `browsershell/tools/newtab-check.ps1` | 新标签页：搜索归属参数、logo、深浅色背景 |
| `browsershell/tools/newtab-open-check.ps1` | `--new-tab` / Ctrl+T 打开新标签不崩 |
| `browsershell/tools/newtab-slot-check.ps1` | 新标签落在标签条最右侧 |
| `browsershell/tools/startup-check.ps1` | On startup（新标签页/继续会话/指定页面）+ 旧键迁移 |
| `browsershell/tools/tabsearch-check.ps1` | 标签搜索弹窗：加载中不被关闭、键盘激活、按钮复位、过滤框（`UiTextEdit`：键入/退格/IME 提交） |
| `browsershell/tools/tabsearch-live-check.ps1` | 打开着的标签搜索列表跟随新建/关闭标签 |
| `browsershell/tools/tab-close-slide-check.ps1` | 关闭标签时的宽度冻结与滑动 |
| `browsershell/tools/last-tab-close-check.ps1` | 关掉最后一个标签会关闭窗口 |
| `browsershell/tools/window-frame-check.ps1` | 页面内缩 1–2 px，窗口 resize 边缘命中 |
| `browsershell/tools/address-uiedit-check.ps1` | 地址栏/查找框的 UiTextEdit（键入、点击 caret、IME、查找） |
| `browsershell/tools/shortcut-check.ps1` | 快捷键表（`src/ui_shortcut.h`）：`ctrl+T` / `ctrl+shift+A` / `ctrl+A` / `ctrl+shift+T` 的精确掩码派发 |
| `browsershell/tools/shell-api-check.ps1` | 视图侧主机服务表 + SQLite 存储（迁移、只读容器键、查询、重启持久化、下载记录入库/中断、panel/popup/子菜单、页面 `host:action` 动作路由） |
| `browsershell/tools/test-all.ps1` | 全套 headless 回归（30 个脚本并行跑，默认 4 并发）：`-Jobs` / `-Only a,b` / `-TimeoutSec` / `-List`；退出码 0 表示全过。实测 `-Jobs 6` 40.1 s（2026-11-16，P3a 之后） |
| `browsershell/tools/context-menu-check.ps1` | 三处上下文菜单非模态：`AGB_TEST_TAB_MENU` / `AGB_TEST_PAGE_MENU` / `AGB_TEST_INSPECT_MENU` 开菜单 + `AGB_TEST_MENU_PICK` 选行，断言 open → after → choice 顺序与动作（复制标签 / 新标签打开链接 / 退出标记） |
| `browsershell/tools/backend-abi-check.ps1` | 后端 ABI 守卫：现场编译 `tools/backend-abi/old_abi.c`（45 项、声明 abi=1）作为 DLL，断言被拒绝、说明原因、回退内置引擎、标签仍能建、无崩溃报告 |
| `browsershell/tools/agave-internal-page-check.ps1` | 外部后端（`agaveengine.dll`）显示内部页：`newtab`/`downloads` 走 `host->res()` + `load_html`，断言页面脚本执行过、表面不是占位帧；DLL 不在时 SKIP |
| `browsershell/tools/null-engine-check.ps1` | 视图后端：env / 保存的 null / 旧的 offline 名 / 保存的 engine + NullEngineOps 的 DLL 加载与表面渲染 |
| `browsershell/tools/favicon-check.ps1` | favicon 解码、缓存、下载中关标签 |
| `browsershell/tools/zoom-check.ps1` | 页面缩放的着色高度与 dpr |
| `browsershell/tools/scale-check.ps1` | 系统缩放跟随 |
| `browsershell/tools/crash-report-check.ps1` | 崩溃报告内容与脱敏 |
| `browsershell/tools/navguard-check.ps1` | 导航守卫销毁在途控件不崩 |
| `browsershell/tools/layered-dib-check.ps1` | `UpdateLayeredWindow` 的 DIB 规则 |
| `browsershell/tools/repro-destroy-inflight.ps1` | 只依赖 DLL 的“在途销毁”最小复现 |
| `browsershell/tools/dlserver.ps1` | 下载/新窗口用的本地 HTTP 服务 |
| `browsershell/tools/hangserver.ps1` | 只 accept 不响应的 TCP 服务（加载永不提交） |

## 代码分析与搬迁

| 脚本 | 用途 |
|---|---|
| `browsershell/tools/funcmap.py` | 单个 C 文件的函数清单：定义/声明、static、起止行、签名、一级调用依赖、`in_target` 标记；`--extern-out` 另出外部符号（win32/other）；`--emit-out` 把选中的函数逐字拼成草稿。用法见 `docs/task-platform-boundary.md` 的「拆分方法」 |
| `browsershell/tools/platform-split.ps1` | 平台边界各片的 seed/stay 表 + 调用 `funcmap.py`，产出 `temp/funcmap/` 下的 CSV 与 `platform_win32.draft.c`。要复核就对片开始前的版本跑：`-Source temp\funcmap\main-pre-pX.c` |
| `browsershell/tools/boundary-check.ps1` | 平台边界棘轮（静态，约 2 s）：`src/ui_*` 不得超出允许的 `WM_`/`VK_`/`MK_`/`GetKeyState`/`CreateWindow`/`SetCapture`/`SetFocus` 数量，`src/main.c` 说 `WM_*` 的行数只能减。上限写在脚本里，每片搬完就下调 |

## 构建辅助

| 脚本 | 用途 |
|---|---|
| `browsershell/tools/gen-shell-version.ps1` | 构建前生成 `shell_version.h`（tag 或 6 位 commit，脏树加 `-dirty`） |
| `browsershell/tools/gen_import_lib.ps1` | 换了 `mb132_x64.dll` 后重新生成导入库 |

## 测试耗时

见 `docs/test-timing.md`（2026-11-15：13 个常用脚本合计约 107 s）。
