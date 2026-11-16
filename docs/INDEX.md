# docs 索引

| 文件 | 类型 | 说明 |
|---|---|---|
| `task-ui-compositor.md` | task | UI 组件化 + 多后端绘制的总任务文档（分阶段计划、当前进度、恢复指引） |
| `design-surface-manager.md` | design | 菜单 / 标签搜索 / 对话框的 surface 模型（激活栈、Esc 冒泡、restore token）。不是现状 |
| `design-input-routing.md` | design | B3 输入路由：现状是六个窗口各自收事件，目标是单窗口 + 命中链（surface 栈 → chrome → 页面）；分 B3a 纯逻辑 / B3b 随 B7 接线。不是现状 |
| `design-backend-abi.md` | design | 后端 ABI 与接入真引擎的实测缺口：DLL 边界可用；缺脏区/光标/IME 信号、能力声明、ABI 版本；附建议签名。不是现状 |
| `design-shell-host-api.md` | design | 立项：Shell 向视图提供的**C 主机服务表**（数据读写 + 菜单/面板/弹窗/标签/剪贴板），视图无页面/无 JS 也适用；HTML 与 JS 投影只是视图自己的选择。S1–S4 分阶段。不是现状 |
| `task-shell-host-api.md` | task | Shell 主机服务 API 的执行文档（S1：扁平表 + SQLite 存储 + 迁移；S2 页面资源；S3 非模态 surface；S4 清理） |
| `task-downloads-persistence.md` | task | 下载记录入库（<profile>/shell.db）+ ShellHost 三个半实现表项（panel/downloads、popup kind+ms、menu 子菜单） |
| `design-compositor.md` | design | B7 合成器范围：现状四类画面各自负责；目标“页面层 + chrome 显示列表 + overlay 层 + 脏区合成”；分 P1 脏区重画 / P2 页面成层 / P3 overlay 入窗 / P4 popup 收尾。不是现状 |
| `design-platform-boundary.md` | design | 平台分层：`platform_win32`（窗口/消息/DPI/IME/剪贴板）+ `shell_app`（业务）+ `ui/`（绘制/命中），输入用 `UiPointerEvent`/`UiKeyEvent`/`UiImeEvent`。不是现状 |
| `task-platform-boundary.md` | task | 平台边界的执行文档：现状行数清单、拆分方法（funcmap CSV + 逐字草稿）、P1 事件契约 / P2a 窗口类与 paint（已完成）/ P2b 消息分支 / P3 输入 / P4 IME 与 popup 载体（P4d-1/2/3 已完成）/ P5a 定时器原语、P5b-1 `WM_TIMER` 翻译（已完成）、P5b-2 探针与 handoff、每片验收 |
| `task-shell-lite.md` | task | lite 壳：基于平台/ui/popup 载体**新写**的精简壳 `minishell2.exe`（旧 `main.c` 不动、并行构建）。范围 A（窗口/chrome/页面/导航/多标签/popup 三件）、`app_tabs` 纯模型单测、已知缺口与下一步 |
| `arch-mb-offscreen.md` | arch | miniblink 非控件（离屏）集成：`mbCreateWebView` 生命周期、三种取帧方式、输入坐标/键盘/IME、DPI 坑、实测数据 |
| `todo-framebuffer-migration.md` | todo | framebuffer 后端的收尾清单（T1–T8）：验 B2 死锁、输入/IME 人工验证、has_frame、删 windowed 与原生 EDIT、vtable、B3/B5/B7/B8、文档基础设施 |
| `test-timing.md` | arch | 常用 headless 脚本的实测耗时（2026-11-15）与并行/耗时建议 |
| `todo-dillo-engine.md` | todo | dillo 引擎后端（`dilloengine.dll`）的计划与可行性实测：官方仓库/本地 clone 现状、dw core 无 FLTK 可编、`html.cc` 的 shim 面、M0–M3 验收、无 JS/flexbox 的限制。未开工 |
