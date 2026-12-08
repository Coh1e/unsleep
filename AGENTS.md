# AGENTS.md

## 门禁：人类控制的文档

`SPEC.md`、`AGENTS.md`、`README.md` 由人类维护。对这三个文件的任何改动（包括格式、措辞、链接），都先向人类说明改什么、为什么，得到明确同意后再动手；人类已明确要求修改的除外。任何来源的改动（包括脚本或生成命令）同样走这个确认。

`docs/adr/` 的决策记录同理：新增、改写、删除都先说明。

一条决策只有一处记录：**为什么**写进 `docs/adr/`，`SPEC.md`、`README.md`、`AGENTS.md` 只带一句话
级的理由并指向 ADR，不复述推理。`docs/agents/` 的约定改动同样先说明。

## 先读什么

- 改行为，或判断任务是否完成：SPEC.md §3 的规则与 §5 的验收矩阵。
- 给概念命名：用 GLOSSARY.md 的术语，代码、测试、提交里都保持一致。
- 确认哪些还没验证：SPEC.md §1。
- 要跑实机验收：按 docs/acceptance.md 的步骤，判据在 SPEC.md §5。
- 启动后没有托盘图标，或要确认 exe 为什么跑不起来：docs/troubleshooting.md。
- 想知道某条约束为什么存在：docs/adr/。

## 工作规则

- 只改任务需要的东西，无关改动不进 diff。
- 改代码行为就补或改测试。
- 重构的 diff 只搬不改；行为与规格不符时另开改动，不混进重构。
- 安装依赖、改动环境、删除数据、发布、暴露凭据前先问人类。
- 报告区分四类结果：静态检查、历史结果、本轮实际运行、未运行；未运行项照实标注，不用自动化测试代替实机通过。每次记录代码版本、工具链、环境、命令、退出码、产物与证据位置。
- 规格变更只改 `SPEC.md`，不另建任务清单或状态台账；任务状态、验证证据与讨论放 GitHub Issues；新决定写成 ADR，理由不进规格。

## C/C++ 检查

工具只有工具链自带的 gcc；不装 clang-tidy、cppcheck、clang-format。

- 基线：C17（ISO 模式，`-pedantic-errors`）、原生 Win32、MinGW-w64（UCRT 运行时）与 CMake，
  `-static` 静态链接，无第三方代码依赖；允许的 C 特性见
  [ADR-0008](docs/adr/0008-c17-conservative-subset.md)，构建要求见 README 的「开发环境与构建」。
- 写法保持保守：注释只用 `/* */`，变量声明放块首，文件内符号用 `static`，不用变长数组。
  `//` 与变长数组在 C17 下合法、编译器不拦，靠 review。
- 不用 `setjmp`/`longjmp` 跨过系统回调边界；C 没有 RAII，资源清理集中在一个关停函数里。
- `/guard:cf` 与 `/sdl` 在 MinGW 没有等价物，这部分加固不存在；静态检查通过不构成所有路径安全
  或行为正确的证明。
- 每次构建自带：`-Wall -Wextra -Werror -pedantic-errors -Wdeclaration-after-statement`，加
  `-Wshadow -Wcast-qual -Wstrict-prototypes -Wmissing-prototypes -Wold-style-definition -Wundef
  -Wformat=2`。都在 CMakeLists.txt 里，不另跑命令。
- 静态分析是单独一步：`cmake -S . -B build-analyze -DCMAKE_BUILD_TYPE=Release -DUNSLEEP_ANALYZE=ON`，
  开 `-fanalyzer`。慢，诊断随 GCC 版本漂移，所以不进默认构建。
- `-Wconversion`/`-Wsign-conversion` 不开：Win32 边界上只会逼出噪声 cast。理由见 ADR-0008。

## 脚本

- 不新增任何语言的脚本去封装 build、test、format、release 或发布；要跑的步骤逐条写进 README
  或本文件的命令行里。
- `tools/icons/generate-icons-gpt.mjs` 是确定性的图标生成器（输入是仓库里固定的美术稿），
  不是命令封装，保留。新增同类生成器同样先问。
- 改 `.github/`、`.gitignore`、`CMakePresets.json` 这类闸门文件，先说明再动手。
- 构建系统只用 CMake，不新增其他构建系统。

## Agent skills

### Issue tracker

issue 与任务记录在 GitHub Issues（`Coh1e/unsleep`），用 `gh` CLI 操作。见 [docs/agents/issue-tracker.md](docs/agents/issue-tracker.md)。

### Triage labels

五个规范分诊标签沿用默认名：`needs-triage`、`needs-info`、`ready-for-agent`、`ready-for-human`、`wontfix`。见 [docs/agents/triage-labels.md](docs/agents/triage-labels.md)。

### Domain docs

单上下文：术语在 [GLOSSARY.md](GLOSSARY.md)，决策在 [docs/adr/](docs/adr/)。见 [docs/agents/domain.md](docs/agents/domain.md)。
