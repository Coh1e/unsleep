# 语言标准：C17 与保守子集

2026-12：编译标准从 C89 提到 C17（ISO 模式），写法继续贴着 C89。取代
[ADR-0005](0005-c89-native-win32-toolchain.md) 的"语言标准"与"C++"两节；原生 Win32、MinGW-w64、
CMake、静态链接与 UCRT 运行时的结论不变。

## 为什么改

ADR-0005 选 C89 的理由是"语言面小，交给 agent 或新人都没有歧义"。这条约束没有被机器强制：
`-std=c90` 只把 `//` 与 `inline` 判成硬错，`long long`、`<stdint.h>`、变长数组、指定初始化器
都能静默通过（实测 GCC 16.2.0）。它靠约定和 review 维持，在 agent 改代码的节奏里维持不住。

同一个 GCC 16.2.0 的默认方言已经是 C23（`__STDC_VERSION__` 为 `202311L`）。继续钉在
`-std=c90` 是显式收窄，而挡住的正好是这个代码库真会用到的少数东西。

口径改成：**标准定 C17，写法保持保守**。不声明"C89 也能编译"——允许清单里的特性一旦用上，
那句话就是假的，而没人检查的声明迟早是错的。C89 从这里起是风格，不是可验证属性。

## 保守子集

每个翻译单元都遵守：

- 注释只用 `/* */`，不用 `//`。
- 变量声明放在块首，第一条语句之前。`-Wdeclaration-after-statement` 让这条成为构建失败。
- 不用变长数组。
- 文件内符号用 `static`；头文件只放公开接口。

## 允许清单

只有四项，都属于 C89 之后但已确认无成本的特性：

| 特性 | 标准 | 用它的理由 |
| --- | --- | --- |
| `<stdint.h>` 的定宽类型 | C99 | 宽度写在类型里，不靠猜 `int`/`long` |
| `<stdbool.h>` 的 `bool` | C99 | 布尔值有类型，不用 `int` 兼作布尔 |
| 指定初始化器 `{ .a = 1 }` | C99 | 表驱动初始化时字段名可见，增删不漏项 |
| `for (int i = 0; ...)` | C99 | 循环变量就近声明，作用域收窄 |

不在表里的 C99 及以后特性一律不用。要加一项，先说明理由、代价和影响面，再写进这张表。
明确不用：变长数组、compound literal、`_Generic`、`typeof`、`_Atomic` 与线程接口，以及 C23 的
`nullptr`、`constexpr`、`auto`、`#embed`。

## 检查

编译器就是检查器，全部写在 [CMakeLists.txt](../../CMakeLists.txt)，不另设命令：

- `-std=c17 -pedantic-errors`：拒绝 GNU 扩展（`\e`、语句表达式、零长数组），不拒绝清单内的特性。
- `-Wall -Wextra -Werror`，加 `-Wdeclaration-after-statement` 与
  `-Wshadow -Wcast-qual -Wstrict-prototypes -Wmissing-prototypes -Wold-style-definition -Wundef
  -Wformat=2`。加入时全树零警告。
- `-fanalyzer` 走单独配置：`-DUNSLEEP_ANALYZE=ON`。它慢，诊断随 GCC 版本漂移，不进默认构建。
- 不开 `-Wconversion` 与 `-Wsign-conversion`：Win32 API 的类型（`BOOL` 与 `EXECUTION_STATE`
  之类）会逼出一串纯噪声 cast，把真问题淹掉。

不引入 clang-tidy、cppcheck、clang-format：这套工具链里没有。需要时装不装由人类决定。

## C++

`project()` 保持 `LANGUAGES C RC`。C++ 不是默认选项，但也不是禁区：某个模块确实更胜任时可以用，
条件是

1. 人类批准，并写一条 ADR 取代本文的 C++ 条款；
2. 显式 `enable_language(CXX)`，并说明为什么这个模块非 C++ 不可；
3. 限于单个模块，对外只暴露 C 接口，公开头文件必须能被 C 翻译单元包含；
4. 记录体积代价。实测：带 `std::string` 的静态链接 C++ 程序 571,594 字节，等价的 C 程序
   60,473 字节，当时产物 438,702 字节；`-fno-exceptions -fno-rtti` 没有减小这个体积。

异常与 RTTI 默认关，除非 ADR 另说。不把 STL 类型放进跨模块接口。

## 代价

C89 的可移植性卖点没了：代码不再承诺能被 C89 编译器编译，也不再承诺能被 MSVC 编译。换来的是
一份可读、工具能检查、允许清单说得清的写法。
