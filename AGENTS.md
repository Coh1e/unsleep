# AGENTS.md

本文件写给在本仓库工作的 agent。行为、边界与验收规则在 [SPEC.md](SPEC.md)，术语在 [GLOSSARY.md](GLOSSARY.md)，决策理由在 [docs/adr/](docs/adr/)；使用与构建在 [README.md](README.md)。改行为先改 SPEC.md，新决定写成 ADR。

## 先读什么

- 改行为，或判断任务是否完成：SPEC.md §3 的规则与 §5 的验收矩阵。
- 给概念命名：用 GLOSSARY.md 的术语，代码、测试、提交里都保持一致。
- 确认哪些还没验证：SPEC.md §1。
- 要跑实机验收：按 docs/acceptance.md 的步骤，判据在 SPEC.md §5。
- 启动后没有托盘图标，或要确认 exe 为什么跑不起来：docs/troubleshooting.md。
- 想知道某条约束为什么存在：docs/adr/。

## 工作规则

- 只改任务需要的东西，无关改动不进 diff。
- 语言与工具链的现状见 SPEC.md §4，迁移理由见 ADR-0005；构建只用 CMake，不新增其他构建系统。
- 核心模型不调用 Windows API；系统适配留在 `src/win32.c`，阈值文件的读写留在 `src/settings.c`。
- 工具不在 `PATH`：先把 `%USERPROFILE%\scoop\shims` 与
  `%USERPROFILE%\scoop\apps\mingw-winlibs\current\bin` 加进当前 shell 的 `PATH`，见 README 的
  「开发环境与构建」。
- 改行为就补或改测试。
- 常规可回退的工作不必征询；删除数据、发布、暴露凭据之前先问。
- 构建和测试限CMake加说明，禁止脚本封装。
- 禁止自行安装依赖和改动环境，如需请向人类说明。
- 所有文档必须被合适的在AGENTS.md、README.md、SPEC.md中索引和路由。

## Agent skills

### Issue tracker

issue 与 spec 记录在 GitHub Issues（`Coh1e/unsleep`），用 `gh` CLI 操作。见 [docs/agents/issue-tracker.md](docs/agents/issue-tracker.md)。

### Triage labels

五个规范分诊标签沿用默认名：`needs-triage`、`needs-info`、`ready-for-agent`、`ready-for-human`、`wontfix`。见 [docs/agents/triage-labels.md](docs/agents/triage-labels.md)。

### Domain docs

单上下文：术语在 [GLOSSARY.md](GLOSSARY.md)，决策在 [docs/adr/](docs/adr/)。见 [docs/agents/domain.md](docs/agents/domain.md)。
