# 技术栈：原生 Win32、MinGW-w64、CMake、静态链接

> 语言标准见 [ADR-0008](0008-c17-conservative-subset.md)，运行时见 [ADR-0007](0007-ucrt64-runtime.md)。
> 本文只保留仍约束当前代码的结论；被取代的两节不在这里复述。

2026-12 把实现从 MSVC + C++ 迁到原生 Win32 + MinGW-w64（GCC 15.2.0），构建只用 CMake，静态链接。
三条理由：只维护一套工具链，不再有两套分支；代码直接对着 Win32 API，不引入框架层；静态链接后
只导入系统 DLL，分发不必带运行库。

仍然有效的结论：

- 原生 Win32，不引入 UI 框架或运行库。
- MinGW-w64 工具链；CMake 是唯一构建系统。
- `-static` 静态链接，`-municode` 选 `wWinMain`。
- 测试保留手写 harness（`check` 宏加逐文件入口），不引入第三方测试框架；AGENTS.md 的
  "无第三方代码依赖"因此成立。
- 可控制时钟用函数指针加 `void *` 上下文注入，替代 `std::function`；生产路径不读可写全局。

代价：`/guard:cf` 与 `/sdl` 在 MinGW 没有等价物，这部分加固不存在；静态检查通过不构成所有路径
安全或行为正确的证明。

语言标准与 C++ 两节的去向见 ADR-0008；msvcrt 与 UCRT 的选择见 ADR-0007；有界文本为什么集中在
一个翻译单元见 [ADR-0006](0006-single-translation-unit-for-bounded-text.md)。
