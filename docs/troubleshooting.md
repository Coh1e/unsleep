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

## git 提交被拒（写 `.git/index.lock` 报 Access is denied）

症状：`git add` 或 `git commit` 报
`fatal: Unable to create '.../.git/index.lock': Permission denied`。仓库没坏，是 `.git`
**目录本身**没拿到工作区授权。

### 怎么认

```powershell
whoami /groups | Select-String 'S-1-16'      # 当前 shell 的完整性级别
icacls .git | Select-String 'Mandatory Label'
icacls .pi  | Select-String 'Mandatory Label'   # 一个已知可写的目录做对照
```

判据：`.git` 没有 `Mandatory Label` 这一行、而 `.pi` 有；同时 `.git` 上没有你本人的完全控制项
（根目录有 `<你>:(F)` 之类，`.git` 只有继承来的 `Authenticated Users:(M)`，而 `Modify`
不含改标签所需的写所有者权限）。两条都中，就是供给没覆盖到这个子目录。

### 怎么办

1. **把会话切到完全权限**（`danger-full-access` / 中文界面「完全权限」）。这是实测有效的路径：
   切过去之后工作区被重新供给，根目录与 `.git` 都变成 Medium 完整性，并在根上留下可继承的完全
   控制项，`.git` 的子项一并继承，git 恢复正常。
2. 不切权限时，用 `diagnose-windows-sandbox-acl` 的脚本补 `.git`（把 `<仓库>` 换成本工作区的绝对路径）：

   ```powershell
   & "$env:USERPROFILE\.dsh\skills\diagnose-windows-sandbox-acl\scripts\dsh-acl-recovery.ps1" `
     -Path '<仓库>\.git' -AllowRoot '<仓库>'
   ```

   它补的是 ACL，**不补完整性标签**。标签要另外设，注意 PowerShell 里 `(OI)(CI)` 必须加引号，
   否则会被当成表达式解析并报 `CommandNotFoundException`：

   ```powershell
   icacls .git /setintegritylevel '(OI)(CI)Low'
   icacls .git /setintegritylevel '(OI)(CI)Low' /T
   ```

3. 子树里**已有**的文件要各自具备写所有者权限才能改标签；只设了目录时，`HEAD`、`config`、`refs/`
   这些老文件可能改不动（报 `Access is denied`）。改不动就回到第 1 条，让供给整体重刷。

不要为了绕过而手工拼 ACL：后续供给会覆盖，也会让下一次排查更难判断。
