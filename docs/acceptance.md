# 实机验收步骤

[SPEC.md](../SPEC.md) §5 的 W1–W4 怎么跑，写在这里：判据在 SPEC，这里只写步骤、命令、证据放哪。
C1–C5 是自动化边界，不在此列：`ctest --preset mingw`。

报告按 [AGENTS.md](../AGENTS.md) 工作规则分四类：静态检查、历史结果、本轮实际运行、未运行。每条记
代码版本、工具链、环境、命令、退出码与证据位置。核心模型测试不能代替实机通过。

## 前置条件

- Windows 11 x64 无电池设备覆盖 W1、W2、W4；W3 另需一台有电池的机器。
- 一个**提升权限**的终端：`powercfg /requests` 没有管理员会直接拒绝。
- 构建：`cmake --preset mingw`（先把工具目录加进 `PATH`，见 README 的「开发环境与构建」），
  产物 `build-mingw\unsleep.exe`。
- 证据落进对应的 GitHub issue：截图直接拖进评论，命令输出用代码块贴。

## W1 托盘

1. 启动 `build-mingw\unsleep.exe`，托盘出现冷杯图标。
2. 左键点图标，记下菜单五项及顺序：防休眠、保持屏幕常亮、持续时间、电池保护、退出；右键应得到
   同一个菜单。双击图标不应有额外动作。
3. 选中「防休眠」：图标出现蒸汽；勾选「保持屏幕常亮」后出现实线显示器角标；选 30 分钟后出现
   时钟角标；两者同时选中是实线显示器 + 时钟。
4. 停止防休眠：屏幕与持续时间两项变灰、不可选，电池保护仍可选，图标回到冷杯。
5. 悬浮提示读出实际状态、剩余时间、勾选配置与电池阈值。分别在浅色与深色任务栏下看一遍
   （任务栏设置 → 颜色 → 应用模式）。
6. 第二实例：再启动一次 `unsleep.exe`。第二个进程应立即退出，任务管理器里只剩一个
   `unsleep.exe`，第一实例的状态、选项与剩余时间不变。取证：`Get-Process unsleep | Select Id,StartTime`。
7. Explorer 重启：任务管理器 → 详细信息 → 结束 `explorer.exe` → 文件 → 运行新任务 → `explorer`。
   图标应重新出现在托盘，状态与剩余时间不变。
8. 托盘注册失败：在 exe 所在目录被打上 Low 完整性标签的环境里启动，应看到一次错误提示并退出，
   任务管理器里没有残留的 `unsleep.exe`。取证：`icacls <exe>` 的 Mandatory Label；步骤见
   [troubleshooting.md](troubleshooting.md)。提示框与退出必须在**未降级的 Medium 终端**里观察：
   Low 进程自己看不到 Medium 的提示框，从 Low 终端启动的进程继承 Low 令牌，观察不到退出。
   工作区是 Medium 时复制不会带 Low 标签，先自己造样本：

   ```powershell
   $d = "$env:TEMP\unsleep-lowprobe"; New-Item -ItemType Directory -Force $d | Out-Null
   Copy-Item .\build-mingw\unsleep.exe $d\
   icacls "$d\unsleep.exe" /setintegritylevel Low
   icacls "$d\unsleep.exe" | Select-String 'Mandatory Label'   # 应显示 Low (NW)
   ```

   然后从资源管理器启动 `$d\unsleep.exe`（不要从终端启动），观察提示框与任务管理器。

每步截图；第 3、4 步的图标状态截到任务栏局部即可。

## W2 电源

`powercfg /requests` 是唯一可信的证据，图标只说明界面状态（SPEC §3.1）。在提升权限的终端里跑：

```powershell
# 需要逐步观察时，先开一个记录窗口，之后锁屏、睡眠都不断
while ($true) { (Get-Date -Format o); powercfg /requests; Start-Sleep -Seconds 2 } |
  Tee-Object -FilePath .pi\tmp\requests.log
```

1. 未开启防休眠：`powercfg /requests` 里没有 `unsleep.exe`。
2. 开启防休眠：SYSTEM 下出现 `[PROCESS] ...\unsleep.exe`；未勾常亮时 DISPLAY 下没有。
3. 勾选「保持屏幕常亮」：DISPLAY 下出现 `unsleep.exe`。
4. 取消常亮：DISPLAY 项消失，SYSTEM 项保留。
5. 锁屏（Win+L）停留十秒后解锁：锁屏期间 DISPLAY 项应消失、SYSTEM 项保留；解锁后本次仍在运行且
   勾过常亮时，DISPLAY 项恢复。
6. 手动睡眠后唤醒：防休眠应为停止（冷杯、菜单显示停止），`powercfg /requests` 里没有 `unsleep.exe`。
7. 合盖：按系统设置睡眠即可，不验证阻止合盖。
8. 退出程序：`powercfg /requests` 里没有 `unsleep.exe`。

每步贴 `powercfg /requests` 的完整输出，锁屏与睡眠用第 5 步的记录窗口取时间点。

## W4 交付可靠性

1. 只恢复阈值：把电池保护设为 30% → 退出 → 重新启动。电池保护应为 30%，持续时间回到不限时、
   常亮未勾选。文件内容应为单行 `threshold=30`。
2. 正常退出释放请求：同 W2 第 8 步。
3. 句柄与资源清理审查：读 `src/win32.c` 的 `app_shutdown` 与 `wWinMain`，确认窗口、两条通知、
   托盘图标、电源请求与单实例互斥量都在退出路径上释放，并记下每条退出路径。
4. 资源许可证与来源：`LICENSE` 是 MIT；图标原画的 SHA-256 应等于
   `resources/icons/generate-icons-gpt.mjs` 里的 `SOURCE_SHA256`（核对方法：`Get-FileHash
   resources/icons/source/gpt-cup-refinement-002.png -Algorithm SHA256`）。历史图标来源未知的说明见
   SPEC §6，不因 MIT 被主张。
5. 支持架构构建与冒烟：x64 构建成功后启动、开菜单、停止、退出各做一次。

## W3 设备限制

需要一台有电池的机器；没有就标记「未运行」，不要用无电池设备凑。

1. 三个阈值各测一次：电量高于、等于、低于阈值时的表现。
2. 插电、拔电、电量数据恢复各一次，确认都不会自动重开。
3. 记录机型、Windows 版本、Modern Standby 状态与实测到的限制。

## 记录模板

贴进 issue：

```
代码版本：
工具链：
环境：
命令与退出码：
本轮实际运行：
未运行：
结论：
```
