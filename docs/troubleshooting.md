# 排查

## 双击 exe 没反应，或托盘里没有图标

先分清两个「Low」：**令牌**的 Low 和**文件**的 Low。

```powershell
whoami /groups | Select-String 'S-1-16'                        # 当前 shell 的完整性级别
icacls .\build-mingw\unsleep.exe | Select-String 'Mandatory Label'
```

- `whoami` 出现 `Mandatory Label\Low`：只说明当前终端被沙箱降级，正常。
- `icacls` 出现 `Mandatory Label\Low ...(I)(NW)`：**exe 文件本身**带 Low 标签。此时无论从
  资源管理器双击还是从终端启动，进程都以 Low 完整性运行，换启动方式无效。

### 为什么托盘会消失

Windows 的强制完整性策略禁止低完整性进程向 Medium 的 Explorer 发消息，`Shell_NotifyIconW` 的
`NIM_ADD` 因此失败（常见 `GetLastError() == 5`，拒绝访问）。程序没有图标可用：当前版本会短暂重试，
仍失败则提示一次并退出（SPEC §3.6），不再静默常驻。

### 标签从哪来

DSH 的 Windows 沙箱为了让降为 Low 的子进程能写工作区，会在工作区根目录上用一次
`SetNamedSecurityInfoW(..., DACL | LABEL_SECURITY_INFORMATION, ...)` 同时写入工作区能力 ACE、
`Everyone:(CI)(DENY)(DC)` 和可继承的 Low 标签。工作区里生成的所有文件（包括构建产物）都会继承它。
机制与边界见 `%USERPROFILE%\.dsh\skills\diagnose-windows-sandbox-acl\SKILL.md` 的
「Low 完整性标签」一节；那条排查路径针对 DACL 修复，**不修标签**。

### 怎么办

- **在工作区外构建/运行**：把构建目录放到未打标签的路径，例如
  `cmake -S . -B "$env:TEMP\unsleep-build" -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release`，
  产物是 Medium 完整性，托盘正常。
- 或运行前把 exe **复制到未打标签的目录**；复制回工作区会重新继承标签。
- 去掉工作区标签需要管理员（`SeSecurityPrivilege`），并且受限沙箱将无法再写工作区，下次供给会
  重新打上；只有不再使用受限沙箱时才值得这么做。
- Release 包解压到普通目录再运行，不要解压进被标 Low 的工作区。

### 诊断日志

程序只通过 `OutputDebugStringW` 输出诊断（`tray icon add failed`、`fatal: ...`）。用 DebugView
之类的 DBWIN 监听器捕获；`NIM_ADD` 失败时的提示框是唯一面向用户的反馈。
