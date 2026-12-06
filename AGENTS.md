# AGENTS.md

本文件写给在本仓库工作的 agent。行为、边界、验收规则与术语在 [SPEC.md](SPEC.md)；使用与构建在 [README.md](README.md)。改行为先改 SPEC.md，新决定追加进 SPEC.md §7，不新建文档。

## 先读什么

- 改行为，或判断任务是否完成：SPEC.md §3 的规则与 §5 的验收矩阵。
- 给概念命名：用 SPEC.md §7 的术语，代码、测试、提交里都保持一致。
- 确认哪些还没验证：SPEC.md §1。

## 工作规则

- 只改任务需要的东西，无关改动不进 diff。
- 语言与工具链的现状和迁移目标见 SPEC.md §7；构建只用 CMake，不新增其他构建系统。
- 核心模型不调用 Windows API；平台相关代码留在 `src/win32.cpp` 一侧。
- 改行为就补或改测试。
- 缓存、构建产物、临时数据放 `.pi/`（已被忽略）。一个项目一个 agent。
- 常规可回退的工作不必征询；删除数据、发布、暴露凭据之前先问。
- 任务用 GitHub Issues（`Coh1e/unsleep`）：`gh --repo Coh1e/unsleep`，长正文用 `--body-file`；标签 `needs-triage`、`needs-info`、`ready-for-agent`、`ready-for-human`、`wontfix`。

## 验证

```powershell
cmake -S . -B build-release -G Ninja -DCMAKE_BUILD_TYPE=Release; cmake --build build-release
ctest --test-dir build-release --output-on-failure
node resources/icons/generate-icons-gpt.mjs --check
```

构建前先按 README 准备工具链。没跑成的检查要点名说明，不能把计划中的检查写成已完成。

## 收尾

报告结果、关键改动、已跑的检查及结果、剩余限制。最后给且只给一个下一步动作：

```text
Next action: [一个具体动作] / Chat: SAME | NEW / Reason: [为什么] / Prompt: [可直接使用的提示]
```

上下文还有用时选 `SAME`；独立工作选 `NEW`，提示要自带全部背景。
