# Unsleep

一个极简的 Windows 托盘防休眠工具。下载、编译或备份时，让电脑保持唤醒；需要时也可以保持屏幕常亮。没有主窗口，日常操作都在托盘菜单里完成。

使用 C17 与原生 Win32 开发，代码保持保守的 C 子集（见 [ADR-0008](docs/adr/0008-c17-conservative-subset.md)）；MinGW-w64 构建；无第三方运行库依赖，无需管理员权限。

> **In English** — Unsleep is a minimal Windows tray utility that keeps the machine awake while
> downloads, builds or backups run, and can keep the screen on too. C17 and native Win32, built with
> MinGW-w64 and CMake, statically linked, no third-party runtime, no admin rights. Run
> `unsleep.exe` and use the tray icon: keep-awake on/off, screen-on, a 30 min / 1 h / 2 h timer, and
> a 10 / 20 / 30 % battery threshold. Verified on Windows 11 x64 only; Windows 10 is not verified.
> MIT licensed.

## 使用

运行 `unsleep.exe` 即开启防休眠，默认允许屏幕熄灭。左键或右键点击托盘图标，打开同一个菜单：

| 菜单 | 作用 |
| --- | --- |
| 防休眠 | 开启或停止防休眠；停止后仍留在托盘 |
| 保持屏幕常亮 | 本次运行期间阻止自动息屏，默认关闭 |
| 持续时间 | 不限时、30 分钟、1 小时或 2 小时；到期后停止防休眠 |
| 电池保护 | 选择 10%、20% 或 30%，默认 20%；未插电且电量达到或低于阈值时停止 |
| 退出 | 退出程序并释放防休眠请求 |

锁屏、睡眠、合盖、电池保护与计时的完整规则见 [SPEC.md](SPEC.md)。

电池阈值保存在程序同目录的 `unsleep.settings`，其他选项不保存。删除该文件即可恢复默认阈值；目录不可写时，本次选择仍有效，但无法保存。

下载版本见 [Releases](https://github.com/Coh1e/unsleep/releases)。当前最新版 v1.0.0 由 MinGW-w64
构建，运行时是 UCRT（ADR-0007）；也可按下方步骤从源码构建。

## 支持矩阵与已知限制

| 平台 | 状态 |
| --- | --- |
| Windows 11 x64，无电池设备 | 已验收（v0.1.0，2026-10-24）；v1.0.0 未重做 W1／W2／W4 |
| Windows 11 x64，有电池设备 | 电池阈值与插拔电**未在真机验证** |
| Windows 10 x64 | 未验证：编译目标是 Win10 起，但没有实机验收 |
| x86、ARM64 | 未构建、未运行 |

Unsleep 请求 Windows 阻止空闲自动休眠，不改变系统电源策略，也不能阻止手动睡眠、休眠、关机或
合盖导致的睡眠。电池状态无法确认时会停止防休眠，不猜测可以继续。Modern Standby 下的效果取决于
设备与系统策略。

产物未做代码签名，首次运行可能出现 SmartScreen 提示：选择「更多信息 → 仍要运行」。完整的实现
状态见 [SPEC.md §1](SPEC.md#1-实现状态)。

## 开发环境与构建

需要 Windows、CMake ≥ 3.28、MinGW-w64（UCRT 运行时，GCC ≥ 13），以及 `gcc`、`windres`、`make`。
本仓库在 WinLibs GCC 16.2.0（scoop 包 `mingw-winlibs`）上构建与验收；UCRT 是发布产物的运行时
（ADR-0007）。

开发机上的工具由 scoop 安装：`git`、`gh`、`cmake` 是 `%USERPROFILE%\scoop\shims` 下的 shim，
`gcc`、`windres` 与 `make` 在 `%USERPROFILE%\scoop\apps\mingw-winlibs\current\bin`。当前 shell
缺少这些目录时加进去：

```powershell
$env:Path = "$env:USERPROFILE\scoop\shims;$env:USERPROFILE\scoop\apps\mingw-winlibs\current\bin;$env:Path"
```

构建与测试只用 CMake 和本文的说明，不另加脚本封装。preset 只写工具名，不记录某台机器的
安装目录；工具进了 `PATH` 之后用 `mingw` preset，或完全不用 preset：

```powershell
cmake --preset mingw
cmake --build --preset mingw
ctest --preset mingw
```

```powershell
cmake -S . -B build-mingw -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release -DCMAKE_MAKE_PROGRAM=make
cmake --build build-mingw
ctest --test-dir build-mingw --output-on-failure
```

产物为 `build-mingw/unsleep.exe`，静态链接，只导入系统 DLL。测试是 6 个可执行文件，每个 CTest 一个用例，按验收编号命名（`c1_lifecycle` 到 `c5_failure`，加 `settings`）；对应关系见 [SPEC.md §5](SPEC.md#5-测试与验收)。测试临时数据写在构建目录下的 `core-tests/`。

默认构建带上 [ADR-0008](docs/adr/0008-c17-conservative-subset.md) 的检查：`-std=c17`、`-pedantic-errors`、
`-Werror`、`-Wdeclaration-after-statement` 与一组额外警告。静态分析是单独一步，不进默认构建：

```powershell
cmake -S . -B build-analyze -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release -DCMAKE_MAKE_PROGRAM=make -DUNSLEEP_ANALYZE=ON
cmake --build build-analyze
```

CI 在每次 push 与 pull request 上跑配置、构建、测试，并单独跑一次静态分析。

启动后没有托盘图标、双击 exe 没反应，或要在受限目录里运行产物：先看
[docs/troubleshooting.md](docs/troubleshooting.md)。

## 发布

打 `v<major>.<minor>.<patch>` 标签即发布：`release.yml` 从标签取版本号，重新构建并测试，产出
`unsleep-v<version>-x64.zip` 与 SHA-256。`CMakeLists.txt` 因此不写 `VERSION`——它只会过期。

## 参与开发

产品行为、边界与验收规则见 [SPEC.md](SPEC.md)，术语见 [GLOSSARY.md](GLOSSARY.md)，决策的理由见 [docs/adr/](docs/adr/)。问题、任务及验证记录在 [GitHub Issues](https://github.com/Coh1e/unsleep/issues)；AI 协作规则见 [AGENTS.md](AGENTS.md)。

## 许可证与资源

本项目采用 [MIT 许可证](LICENSE)。当前咖啡杯图标由 GPT 绘制、人类选定，经项目脚本转换为应用与托盘图标。原稿及转换脚本保留在仓库中，来源与核对方法见 [SPEC.md](SPEC.md#6-资源与许可)。
