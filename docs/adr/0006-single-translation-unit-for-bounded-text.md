# 有界文本与格式化集中在 src/core/strings.c 一个翻译单元

MinGW 的 strsafe 工作函数不是 `static`：两个翻译单元同时包含就会重复定义。把有界格式化全部收进
[src/core/strings.c](../../src/core/strings.c)，核心模型因此只包含 `strings.h`，不包含 `<windows.h>`。

代价是多一层薄封装，而且新增的格式化助手只能加在这个文件里，别处不能包含 strsafe 的头。
任何新增的文本拼装都只经 `strings.h` 使用有界格式化。
