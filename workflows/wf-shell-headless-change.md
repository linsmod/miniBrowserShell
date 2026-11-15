# 工作流：外壳改动的 headless 验证与提交

适用于 `browsershell/` 下的代码/文档改动：从动手到提交、再到把 exe 和版本号对齐。

## 前置

- 仓库根：`H:\迅雷下载\miniblink132_261110`（文档在 `docs/`、`workflows/`、`tools/INDEX.md`；
  代码在 `browsershell/`）。
- 唯一允许的构建目录：`browsershell/build-msvc`。
- 测试纪律见 `browsershell/AGENTS.md`（headless、不碰桌面）。

## 步骤

1. **认领现状**：`git status --short` + `git log --oneline -3`，确认工作树里有没有并行/用户改动；
   只提交自己的改动（必要时按 hunk/整文件分离）。
2. **构建**（exe 被占用时先结束残留进程，这是项目约定）：

   ```powershell
   Get-Process minishell -ErrorAction SilentlyContinue | Stop-Process -Force
   Start-Sleep -Seconds 1
   cd browsershell
   cmake --build build-msvc --config Release
   ```

   输出必须是 `build-msvc\Release\minishell.exe`。
3. **跑受影响的检查**（按改动面选；不确定就 `pwsh -File tools\test-all.ps1`，
   25 个脚本并行，`-Jobs 6` 约 53 s）：

   - UI/chrome/标签条：`minishell.exe --ui-shot %TEMP%\ui.png`（215 checks）、
     `tab-close-slide-check.ps1`、`window-frame-check.ps1`、`context-menu-check.ps1`
   - 标签搜索/设置/启动：`tabsearch-check.ps1`、`tabsearch-live-check.ps1`、`settings-check.ps1`、
     `startup-check.ps1`
   - 文本字段/视图后端：`address-uiedit-check.ps1`、`null-engine-check.ps1`、`newtab-check.ps1`
   - 页面像素/加载：`screenshot.ps1`、`probe.ps1`、`newtab-check.ps1`
4. **视图后端改动的额外步骤**（`mb_view.c` / `view_ops` / `view_backend`）：

   - 确认 `AGB_SHELL_VIEW` 不再存在；`view_backend.h` 是唯一选择点。
   - 用 `AGB_TEST_FB_DUMP=<png>` 抓一帧宿主 DIB，确认页面真的进了 framebuffer。
   - 真引擎下地址栏/IME 的按键问题仍见 `issues/ui-edit-focus-deadlock.md`；改动涉及 focus 时在
     提交信息里注明。
5. **人工验证项**：真实鼠标/键盘/IME/右键菜单/拖动无法 headless 覆盖，在回复里明确列出，
   不要写“已验证”。
6. **提交**：只 add 本次文件；信息 `type: 简短说明`（`feat`/`fix`/`refactor`/`test`/`docs`/`chore`），
   正文写动机与验证命令/结果。
7. **收尾**：提交后再构建一次，让 `build-msvc/generated/shell_version.h` 反映新提交；
   `git status` 应为空（`issues/` 已被忽略）。

## 经验

- `--ui-shot` 的 215 条断言是最快的“没把 chrome 画坏”信号；改动绘制/布局先用它。
- `tools/test-all.ps1` 能一次跑完 25 个 headless 脚本（`-Jobs 6` 约 53 s）；新增脚本要加进
  它的 `$suite`，否则不算“全套回归”。
- 需要像素证明时优先 `AGB_TEST_FB_DUMP` / `screenshot.ps1`，不要 `SetCursorPos`/`mouse_event`。
- 并行 agent 的改动若在同文件：用临时 blobs + `update-index --cacheinfo` 只提交自己的版本，
  或先等其提交；不要 `reset --hard`/`checkout --` 掉别人的改动。
- 编译错误里 `C2371 重定义；不同的基类型` 往往意味着“函数在声明前被用了”（隐式 int），
  在文件前部补原型即可。
