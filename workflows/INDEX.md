# 工作流索引（workflows/INDEX.md）

| 工作流 | 适用场景 | 文件 |
|---|---|---|
| 外壳改动的 headless 验证与提交 | 改 `browsershell/src` 下的代码后：构建、跑受影响的 headless 检查、提交、更新版本号 | `wf-shell-headless-change.md` |
| Framebuffer / 视图后端改动 | 动 `mb_view.c`、`view_backend/view_ops`、focus/输入翻译时 | `wf-shell-headless-change.md` 的“视图后端”章节 + `docs/todo-framebuffer-migration.md` |
| 把另一个引擎接成后端 DLL | 引擎在别的仓库（如 `E:\mybrowsers\agave`），在那边构建 `agaveengine.dll`，拷到 `build-msvc/Release`，用 `AGB_SHELL_BACKEND_DLL` 启动外壳做实验 | `wf-attach-engine-backend.md` + `docs/design-backend-abi.md` |

## 约定

- 只允许 `browsershell/build-msvc` 构建目录；exe 被占用时先按工作流里的命令结束残留进程。
- 所有测试默认 headless：`--probe` / `--ui-shot` / `AGB_SHELL_HIDDEN=1`，不移动真实鼠标、不抢焦点。
- 人工验证项（真实输入、IME、菜单、拖动）在文档里单独标注，不假装测过。
- 提交信息用英文；正文写“改了什么 + 为什么 + 怎么验证”。
