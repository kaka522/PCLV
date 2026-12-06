# 开发日志 · CHANGELOG

个人项目，记录得随意些。版本号就按功能节点走，没有严格语义化。

---

## v1.0.1 — 2026-12-06

发布后的小调整，只动了示例文案和配图，功能逻辑没变。

- 搜索框提示语里的示例关键字从 `supertank` 换成 `svchost`：后者任何一台 Windows 上都有十几到几十个实例，`-k xxx -p` 这组参数也更能说明"看命令行"的意义，不会显得像某款特定软件的工具。中英文两套文案同步改。
- `docs/screenshots/` 两张界面图按新示例重截（`svchost` 命中 84 个进程）。
- README / README.zh-CN 里"为什么写它"和"用法"两段的示例同步换成 `svchost`。
- 版本号升到 1.0.1（CMake 工程版本 + EXE 版本信息同步）。

---

## v1.0.0 — 2026-12-06

准备开源的第一个正式版本。

### 新增

- **中英双语界面**：右上角文案、按钮、开关、状态栏、Memo 提示、托盘菜单全部双语；右下角 `中 | EN` 胶囊随时切换。
- **语言记忆**：选择写入 `HKCU\Software\SuiYuErAn\ProcCmdLine` 的 `Lang` 值；没有值时按系统 UI 语言自动判断，删值即可恢复自动。
- **托盘驻留**：关闭窗口 / 最小化都收进托盘，右键菜单「显示窗口 / 重新查询 / 退出」，双击图标恢复。第一次进托盘弹一次气泡提示，避免用户以为程序没了。
- **启动居中**：按工作区（避开任务栏）居中，并按 DPI 缩放初始尺寸。
- 版权信息三处落地：界面右上角、EXE 版本信息 `LegalCopyright`、`app.rc` 的 UTF-8 代码页声明。

### 修复

- 从托盘恢复后窗口被压成最小尺寸（`SW_RESTORE` 套用 `WM_GETMINMAXINFO` 的最小值）。改为隐藏前记住 `g_normalRect`，恢复时 `SetWindowPos` 还原。
- 按钮宽度改为按文字实测，避免"以管理员运行"换行或英文按钮文字被裁。

### 内部

- 文档拆分：`README.md`（英文）、`README.zh-CN.md`（中文）、`docs/ARCHITECTURE.md`（架构）、`CHANGELOG.md`（本文）。

---

## v0.9.0 — 2026-12-06

### 性能：输入不再卡

问题：每敲一个字符，UI 线程都要 `SetWindowText` 两万字符 + 对 400 条记录发约 800 次 `EM_SETCHARFORMAT` + 整篇 `EM_SETPARAFORMAT` 重排，肉眼可见的卡顿。

改法：

- 整篇结果改为**在工作线程生成 RTF**，UI 线程只做一次 `EM_STREAMIN(SF_RTF)`；
- 引入 `std::atomic<unsigned> g_renderGen`：每次过滤自增，回调里比对，过期结果直接丢弃；
- 进程快照改为 `std::shared_ptr<const std::vector<ProcEntry>>`，线程间共享只读数据，不需要锁；
- 防抖 120ms → 220ms。

结果：全量 400 进程渲染期间窗口响应 0–5ms。

### 细节

- RTF 里中文统一 `\uNNNN?` 转义 + `{\f1 …}` 切中文字体，换行用 `\par`。

---

## v0.5.0 — 2026-12-06

### 品牌

- 设计并嵌入多尺寸图标（16/24/32/48/64/128/256）。16/24/32 三个小尺寸是**单独矢量手绘**的（笔画 0.145×边长、留白 0.02），不是从 1024 缩下来的，否则任务栏里糊成一团。
- 图标语言：紫色渐变圆角方 + 白色 `>_` 终端提示符，与界面主题同色系。
- 界面头部右侧加"随遇而安 出品 / QQ 168751"。

---

## v0.2.0 — 2026-12-06

### 从 PowerShell 脚本升级为原生 GUI

第一版是 `Get-ProcCmdLine.ps1`：CIM 查询 + `-Keyword` 模糊匹配 + `-Split` 拆参 + `-Json` 输出，够用但每次都得开终端、等 PowerShell 启动。

改成 C++ 单文件 GUI：

- 淡紫色主题、圆角卡片、渐变头部、自绘按钮与开关；
- 结果直接显示在 RichEdit Memo 区，不用对话形式；
- 查询放独立线程（WMI 约 250ms），结果 `PostMessage` 回主线程；
- 三个开关：只匹配进程名 / 拆分参数 / 高亮关键字；
- `Ctrl+C` 复制、一键以管理员身份重启。

### 画界面时踩的坑

- `EM_SETCHARFORMAT` 前的 `MeasureString` 用错了 `PointF` 重载，样式全落空；
- `SetWindowTheme` 要 `uxtheme.h + uxtheme.lib`；
- `.rc` 里的 MANIFEST 与链接器自动生成的清单冲突（CVT1100），链接加 `/MANIFEST:NO`；
- RichEdit 内部把 `\r\n` 归一化成 `\r`，字符偏移整体错位——拆分模式下上千行时格式全落到错误位置，只能全程用 `\r`；
- `PARAFORMAT2` 的 `bLineSpacingRule=5 + dyLineSpacing=105` 不是"1.05 倍行距"，是 5.25 倍，导致整篇大段空白；
- `GetWindowTextLength` 对 RichEdit 返回 0，复制必须走 `WM_GETTEXTLENGTH` / `WM_GETTEXT`。

---

## v0.1.0 — 2026-12-06

第一个能跑的东西：`Get-ProcCmdLine.ps1`。

- WMI `Win32_Process` 取 `ProcessId / ParentProcessId / Name / CommandLine`；
- `-Keyword` 模糊匹配进程名 + 命令行；
- `-NameOnly` 只匹配进程名；`-Split` 用 `CommandLineToArgvW` 拆参数；
- `-Json` 输出、`-MaxWidth` 控制命令行截断。

### PowerShell 的两个坑

- `Marshal.Copy(IntPtr, string[], int, int)` 有重载歧义，改成 `ReadIntPtr` + `PtrToStringUni` 循环；
- 单参数返回时被当成字符串，`$argv[0]` 取到首字母，用 `[string[]]@(...)` 包一层解决。

这个脚本仍然留在仓库里，命令行里快速查一下还挺方便。