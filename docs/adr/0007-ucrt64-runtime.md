# 运行时从 msvcrt 迁到 UCRT（UCRT64 工具链）

2026-12：构建与发布从 MSYS2 的 MINGW64 环境（msvcrt 运行时）迁到 UCRT64 环境（UCRT 运行时），
语言、构建方式与静态链接不变。理由：MSYS2 于 2026-03-15 宣布弃用 MINGW64，2026-10-24 起已在
日常更新中删除它的叶子包，setup-msys2 从 v2.33.0 起对弃用环境告警；继续留在 MINGW64 会在某次
包更新后断构。

影响：

- 产物导入表从 `msvcrt.dll` 改为 `ucrtbase.dll`；`-static` 仍把 libgcc 与 libwinpthread 静态链接。
- `ucrtbase.dll` 是 Windows 10 及以上的系统组件，项目只在 Windows 11 x64 验收过，支持面不变。
- 源码不依赖 CRT 的格式化、locale 或控制台 I/O，预期不改代码；以全量测试与实机冒烟为准。
- 发布与验收以 CI 的 UCRT64 产物为准。本地构建工具链也应为 UCRT64；否则本地产物与发布产物的
  运行时不一致，只能用于快速迭代，不能作为验收证据。

取代 ADR-0005 中"运行时用 msvcrt"与"不引入 UCRT"两条；原生 Win32、MinGW-w64、CMake 与
静态链接的其余结论不变。其中 C89 一条已由 [ADR-0008](0008-c17-conservative-subset.md) 取代。
