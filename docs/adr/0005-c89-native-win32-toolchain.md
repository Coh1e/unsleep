# 技术栈：C89、原生 Win32、MinGW-w64

> 语言标准与 C++ 两节已由 [ADR-0008](0008-c17-conservative-subset.md) 取代；原生 Win32、MinGW-w64、
> CMake、静态链接与 UCRT 运行时的结论仍然有效。

2026-12 把实现从 MSVC + C++ 迁到 C89 + 原生 Win32 + MinGW-w64（GCC 15.2.0），构建只用 CMake，
运行时用 msvcrt 并静态链接。三条理由：只维护一套工具链，不再有两套分支；C89 的语言面小，
代码里没有 `stdint.h`、`stdbool.h`、`long long`、变长数组、指定初始化器，交给 agent 或新人都没有
歧义；静态链接后只导入系统 DLL，分发不必带运行库。

迁移带出的硬约束，改代码前先看：

- ISO 模式编译（`-std=c90`）。注释只用 `/* */`：GCC 15 在 C89 下把 `//` 判为错误，`-Wno-comment`
  也关不掉；唯一能接受 `//` 的 `-std=gnu90` 会同时放开整套 GNU 扩展，因此不采用。
- 宽字符格式化统一走 `StringCchPrintfW`（strsafe）。不用 `_snwprintf`：它不保证终止符，
  而 C89 没有 `snprintf`。
- 测试保留手写 harness（`check` 宏加逐文件 suite 入口），按验收域拆文件，每个 suite 一个 CTest
  用例；不引入第三方测试框架，[AGENTS.md](../../AGENTS.md) 的"无第三方依赖"因此成立。
- 可控制时钟用函数指针加 `void *` 上下文注入，替代 `std::function`；生产路径不读可写全局。
- C++ 的例外只有一条路：确有必要时隔离在单个翻译单元内、对外只暴露 C 接口，并先记一条 ADR。

代价：`/guard:cf` 与 `/sdl` 在 MinGW 没有等价物，加固减少；不引入 UCRT；没有 C99 之后的语言设施。
产品不需要 64 位时间，`GetTickCount` 的 32 位计数配符号比较足够。
