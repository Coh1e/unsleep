# Unsleep

一个极简的 Windows 托盘防休眠工具。下载、编译或备份时，让电脑保持唤醒；需要时也可以保持屏幕常亮。没有主窗口，日常操作都在托盘菜单里完成。

使用 C89 与原生 Win32 开发，MinGW-w64 构建；无第三方运行库依赖，无需管理员权限。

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

下载版本见 [Releases](https://github.com/Coh1e/unsleep/releases)。当前最新版 v0.2.0 由 MinGW-w64 从迁移后的代码构建；也可按下方步骤从源码构建。

## 使用限制

Unsleep 请求 Windows 阻止空闲自动休眠，不改变系统电源策略，也不能阻止手动睡眠、休眠、关机或合盖导致的睡眠。电池状态无法确认时，会停止防休眠。

当前只在 **Windows 11 x64 无电池设备**上完成验收（迁移后的代码只重跑了构建与自动化测试，未重做实机验收）。真实电池保护、插拔电、合盖及其他 Windows 版本和架构尚未验证；Modern Standby 下的效果取决于设备与系统策略。完整的实现状态见 [SPEC.md](SPEC.md#1-实现状态)。

## 开发环境与构建

需要 Windows、CMake ≥ 3.28、MinGW-w64（GCC ≥ 13），以及 `gcc`、`windres`、`make`。

开发机上的工具都由 scoop 安装，且都不在 `PATH` 上：`git`、`gh`、`cmake`、`make` 是
`%USERPROFILE%\scoop\shims` 下的 shim，`gcc` 与 `windres` 在
`%USERPROFILE%\scoop\apps\gcc\current\bin`；`PATH` 里指向 Git 与 GitHub CLI 的两个条目都是
不存在的目录。`scripts\dev-env.cmd` 只把这两个目录加进它启动的那个进程的 `PATH`，不改机器环境：

```powershell
.\scripts\dev-env.cmd cmake --preset mingw-scoop   # 跑一条命令
.\scripts\dev-env.cmd powershell                   # 进一个工具齐全的 shell
```

本机同样**不执行未签名的 `.ps1`**（策略直接拒绝），所以仓库里的辅助脚本用 `.cmd` 写。

`cmake/mingw-scoop-toolchain.cmake` 另外从 `%USERPROFILE%` 推出 gcc、windres 与 make 的实际位置，
`mingw-scoop` preset 用它，configure 不读 `PATH`——但 `cmake` 本身仍须在 `PATH` 上：

```powershell
cmake --preset mingw-scoop
cmake --build --preset mingw-scoop
ctest --preset mingw-scoop
```

工具本来就在 `PATH` 上的机器用 `mingw` preset，或完全不用 preset：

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

产物为 `build-mingw/unsleep.exe`，静态链接，只导入系统 DLL。测试按验收域分成 5 个可执行文件，每个是 CTest 的一个用例；测试临时数据位于 `.pi/tmp/core-tests/`。

## 参与开发

产品行为、边界与验收规则见 [SPEC.md](SPEC.md)，术语见 [GLOSSARY.md](GLOSSARY.md)，决策的理由见 [docs/adr/](docs/adr/)。问题、任务及验证记录在 [GitHub Issues](https://github.com/Coh1e/unsleep/issues)；AI 协作规则见 [AGENTS.md](AGENTS.md)。

## 许可证与资源

本项目采用 [MIT 许可证](LICENSE)。当前咖啡杯图标由 GPT 绘制、人类选定，经项目脚本转换为应用与托盘图标。原稿及转换脚本保留在仓库中，来源与核对方法见 [SPEC.md](SPEC.md#6-资源与许可)。
