# 任务：lite 壳（task-shell-lite）

> 自包含执行文档。会话中断或上下文丢失后，从这里恢复。
> 相关：`docs/task-platform-boundary.md`（机制来源）、`src/main.c`（旧壳，**本任务不改**）。

## 目标与范围

在**不动** `src/main.c`（14.6k 行、含 probe/--ui-shot/AGB_TEST 钩子）的前提下，基于已经抽出的
机制**新写一个精简壳** `minishell2.exe`，验证这些机制可以被重新组合；旧壳继续作为
`minishell.exe` 产出并承载现有 30 个 headless 测试（另加 `lite-unit` 这一条模型单测）。

已确认的范围（2026-11-16，用户选择 A + 并行双目标 + 只做纯模型单元测试）：

- 一个窗口；标签条 / 工具栏（含自绘地址栏）/ 状态条（`UiChrome`）；页面层；
- 导航（地址栏回车、Back/Forward/Reload/Stop）、多标签（新建/激活/关闭/循环切换）；
- popup 三件：菜单（页面右键 / 工具栏菜单）、对话框（About）、标签搜索（Ctrl+Shift+A）；
- **不做**：会话恢复、历史/书签、下载页、find/inspect、设置、快捷键全表、单实例 handoff、
  崩溃页、favicon、标签关闭动画、运行中 DPI 切换、IME（地址栏之外的机制留给后续）；
- **不接**：probe、`--ui-shot`、`AGB_TEST_*` 钩子。新壳**没有** UI 级或端到端测试。

## 结构

| 文件 | 职责 |
|---|---|
| `src/app_tabs.c/.h` | 纯模型：槽位、active、URL/title、view 指针；右端追加规则；`--unit` 的测试对象 |
| `src/app_main.c` | 壳本身：WinMain、`ShellPlatformOps` 表、chrome 布局/绘制、地址栏、导航、快捷键、popup 编排、消息循环 |
| `CMakeLists.txt` | 新增静态库 `shellcore`（平台 + ui/ + view/engine 适配 + store + host 服务），`minishell`（旧壳）与 `minishell2`（lite）都链接它 |
| `tools/lite-unit.ps1` | 跑 `minishell2.exe --unit`（纯模型断言，无窗口、无引擎） |

复用的机制：`platform_win32`（窗口/消息翻译/popup 载体/定时器/剪贴板/键表）、
`ui_*`（chrome、标签条、工具栏、菜单/对话框/标签搜索内容、painter、textedit）、
`view_backend`/`view_ops`/`mb_view`（引擎适配）、`shell_ops`（DPI/主题/profile）、`agb_log`。

## 命令

```powershell
cd browsershell
Get-Process minishell,minishell2 -ErrorAction SilentlyContinue | Stop-Process -Force
cmake --build build-msvc --config Release
pwsh -File tools\lite-unit.ps1            # 纯模型单元测试，应为 PASS

# 隐藏启动（不把窗口放到桌面；null 引擎，不依赖网络）：
$env:AGB_SHELL_HIDDEN='1'; $env:AGB_SHELL_NULL='1'; $env:AGB_LOG_FILE="$env:TEMP\lite.log"
Start-Process .\build-msvc\Release\minishell2.exe -ArgumentList 'https://example.com/'
# 期待日志：backend dll … nullengine / lite: hidden run / null engine: create view WxH（不是 1x1）
#          / lite: view created / lite: navigate / lite: ready；进程 3 秒后仍存活
```

## 已验证（2026-11-16）

- `cmake --build build-msvc --config Release`：`minishell.exe` 与 `minishell2.exe` 都产出；
- `--unit`：`PASS (app_tabs)`，退出码 0；
- 隐藏启动（null 引擎）：视图创建为 `1078x684`（125% 屏的 1100x800 客户区减去 chrome），
  导航一次、`lite: ready`，3 秒仍存活，无崩溃报告；
- 旧壳全套 `tools/test-all.ps1 -Jobs 6`：**31/31 绿**（30 个旧壳脚本 + `lite-unit`；
  CMake 拆出 `shellcore` 后旧壳行为不变）。

## 已知缺口（有意留的）

- 地址栏点击只做“全选”，没有 caret 定位/拖选；IME 未接（`UiTextEdit` 已有能力）。
- 运行中改 DPI/换显示器不重算主题；标签条关闭动画未接（只是立即移除）。
- 页面右键菜单只有 Back/Forward/Reload/New tab/Search tabs/About。
- 没有单实例 handoff：同时启动两个 `minishell2.exe` 会得到两个窗口。
- 没有 probe/`--ui-shot`/测试钩子；`tools/lite-unit.ps1` 是它唯一的自动验证。

## 下一步（未开始）

1. 补 IME 与地址栏 caret（平台已提供 `platformImeEvent`）。
2. 把会话/历史/书签/下载从 `main.c` 按区域移植（每区域配纯模型单测，不做 UI 测试）。
3. 运行中 DPI、favicon、标签关闭动画按需补。
4. 若 lite 壳达到使用门槛，再讨论是否让它接管 `minishell.exe`（当前明确不做）。
