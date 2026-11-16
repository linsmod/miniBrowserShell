# 测试耗时（docs/test-timing.md）

最后核对：2026-11-15 · 串行执行 · Windows 11（125% 缩放）· `build-msvc\Release\minishell.exe`
（`5812de` 之后的一批提交，含快捷键表）· 数值是脚本端 `Stopwatch` 的墙钟时间，
含 PowerShell 启动与进程冷启动。

| 脚本 | 实测 | 说明 |
|---|---|---|
| `tools/settings-check.ps1` | 3.0 s | probe 一页，最快的一组 |
| `tools/window-frame-check.ps1` | 2.6 s | 隐藏壳，布局 + 命中 |
| `tools/last-tab-close-check.ps1` | 2.9 s | 隐藏壳 + 关最后一个标签 |
| `tools/tab-close-slide-check.ps1` | 3.9 s | `--ui-shot --ui-close-slide` 几何 |
| `tools/crash-report-check.ps1` | 4.6 s | 崩溃报告 + 脱敏 |
| `tools/newtab-slot-check.ps1` | 6.1 s | 关闭后新建的槽位 |
| `tools/tabsearch-live-check.ps1` | 6.3 s | 弹窗跟随新建标签 |
| `tools/newtab-check.ps1` | 7.0 s | 新标签页主题 + 搜索归属 |
| `tools/startup-check.ps1` | 9.1 s | 4 个 profile case |
| `tools/tabsearch-check.ps1` | 11.5 s | 弹窗 + 键盘激活 |
| `tools/null-engine-check.ps1` | 14.5 s | 4 个启动 case（每 case 2 s 存活断言）+ 表面 PNG 渲染 |
| `tools/address-uiedit-check.ps1` | 30.1 s | 5 个 case（地址键入/点击/拖选/IME + 查找），每 case 4 s 等待 |
| `tools/shortcut-check.ps1` | 15.5 s | 4 个 case（ctrl+T / ctrl+shift+A / ctrl+A / ctrl+shift+T），每个隐藏壳跑约 2 s |
| `tools/shell-api-check.ps1` | 24.9 s | 主机服务表 + SQLite：迁移、只读容器键、下载入库/重启/中断；等日志就提前结束，不靠固定 sleep |
| `tools/context-menu-check.ps1` | 2.6 s | 三处上下文菜单非模态：开菜单 + 选一行，等日志即结束 |
| `tools/window-leak-check.ps1` | 4.1 s | 隐藏运行采样 `EnumWindows`，断言菜单/对话框没有可见窗口 |
| `tools/page-input-check.ps1` | 2.2 s | 壳窗口合成点击 + 按键，页面回报监听器结果（B7 P2b） |
| `tools/page-layer-check.ps1` | 2.4 s | 页面层合成进壳背板，读 PNG 像素断言 |
| `tools/find-layer-check.ps1` | 3.5 s | 查找条卡片在背板上（两个壳：关闭/打开各一次 dump） |

合计约 147 s（不含 `favicon-check` / `navguard-check` / `settings-restore-check` 等长用例）。
完整清单与并行结果见下面的“全套”。

## 全套：tools/test-all.ps1（2026-11-16）

```powershell
pwsh -File tools\test-all.ps1 -Jobs 6      # 29/29 PASS，墙钟 40–43 s（取决于机器负载）
```

同一批运行：每个脚本独立 profile，也独立日志（`build-msvc\Release\logs\<script>.log`，
`test-all` 通过 `AGB_LOG_FILE` 设置），不再共用一个 `shell.log`。
单脚本实测（同一批次，含 PowerShell 启动与进程冷启动）：

| 脚本 | 实测 | 脚本 | 实测 |
|---|---|---|---|
| `address-uiedit-check` | 33.9 s | `zoom-check` | 33.2 s |
| `shell-api-check` | 30.7 s | `null-engine-check` | 23.5 s |
| `shortcut-check` | 19.8 s | `tabsearch-check` | 13.4 s |
| `startup-check` | 15.7 s | `favicon-check` | 15.2 s |
| `agave-internal-page-check` | 13.7 s | `navguard-check` | 13.6 s |
| `newtab-check` | 9.7 s | `backend-abi-check` | 9.4 s |
| `newtab-slot-check` | 7.4 s | `tabsearch-live-check` | 7.4 s |
| `scale-check` | 5.5 s | `newtab-open-check` | 5.4 s |
| `tab-close-slide-check` | 4.8 s | `crash-report-check` | 4.6 s |
| `settings-check` | 4.3 s | `last-tab-close-check` | 4.2 s |
| `settings-restore-check` | 3.5 s | `context-menu-check` | 2.9 s |
| `window-frame-check` | 2.8 s | `inspect-check` | 2.3 s |
| `layered-dib-check` | 1.4 s | | |

## 备注

- `address-uiedit-check.ps1` 最慢：四个 case 都是“启动隐藏壳 + 等 `WaitMs=4000`”。如果以后串到
  `test-all`，可以把它拆成并行（各 case 独立 profile/日志），或把 `WaitMs` 降到一个仍能稳定
  跑完 `ui-edit start` 的值（当前首次日志约 0.4 s，3 s 足够）。
- `null-engine-check.ps1` 的 2 s 存活断言是故意留的（要观察“不崩、不卡”），不要压到 1 s。
- 所有用例都是 headless：隐藏壳 / probe / `--ui-shot`，不占用桌面输入。
- 这些脚本都是幂等的，可以并行；共用 `build-msvc\Release\shell.log` 时按 `pid=` 过滤各自的
  进程（`newtab-slot-check` / `address-uiedit-check` 已经这么做了）。
