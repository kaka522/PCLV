# 架构说明 · ProcCmdLine

> 一个单文件的原生 Win32 小工具。本文记录它的结构、数据流和几处不太显然的设计取舍，
> 顺便把开发过程中踩到的坑写清楚，方便以后自己（或别人）改代码。

## 1. 定位与用途

**解决什么问题**：任务管理器看不到命令行，`wmic` / `Get-CimInstance` 输出是一坨纯文本，要在一两千行里找一个特定启动参数的实例很痛苦。

**做法**：一次取全量进程快照放进内存，之后所有过滤都在内存里做，每敲一个字就重新过滤一遍。因为快照不变，过滤是纯计算，不需要重新访问 WMI，所以可以做到"输入即结果"。

**典型用途**：

- 找某个游戏/客户端实例的真实启动参数（区服、账号、`hwnd` 之类）
- 排查端口占用：输入端口号，看哪个进程的命令行里带它
- 确认某个后台常驻程序加载的是哪个配置路径
- 提权后核对 SYSTEM 进程到底在跑什么

## 2. 技术选型

| 选择 | 原因 |
| --- | --- |
| 纯 Win32 + GDI+ 自绘 | 只有一个 exe、没有运行时依赖；Win32 原生控件做不出这套圆角卡片风格，所以除了输入框和 Memo，其余全是父窗口 `WM_PAINT` 里画的 |
| WMI `Win32_Process` | 比 `NtQueryInformationProcess` + PEB 读取省事得多，还能顺手拿到 PID / 父 PID / 命令行 / 创建时间；代价是慢（约 200~300ms），所以放后台线程 |
| RichEdit 50 (`RICHEDIT50W`) | 需要分段着色 + 背景高亮；普通 Edit 做不到 |
| RTF 整篇灌入 | 见第 4 节，这是"输入不卡"的关键 |
| CMake | 用户要求，也方便别人克隆下来直接编 |

## 3. 模块划分（`main.cpp` 顺序）

| 段落 | 内容 |
| --- | --- |
| 常量 / 主题 | 淡紫色板 `kBg` `kHeaderTop` `kHeaderBot` `kAccent` … 改配色只动这一处 |
| 语言 / 文案 | `struct Strings` + `kStrZh` / `kStrEn` 两张表，`T()` 取当前语言 |
| 控件 ID / 消息 | 按钮、开关、语言段、托盘菜单 ID；`WM_APP_*` 自定义消息 |
| 全局状态 | 窗口句柄、字体对象、进程快照、状态栏状态机、托盘句柄 |
| 语言持久化 | 注册表读写 + 系统语言探测 |
| 布局 | `RebuildHotspots` 算所有热区矩形（含文字实测宽度），`LayoutChildren` 摆两个真子窗口 |
| 绘制 | `DrawButton` / `DrawToggle` / `DrawScene`，全部 GDI+ 双缓冲 |
| WMI | `QueryProcesses`，COM 初始化 + WQL 查询 + 变体取值 |
| 渲染 | `RtfEscaped` / `RtfEmitLine` / `BuildRtf` / `RtfStreamCB` / `ApplyRtf` |
| 调度 | `StartQuery`（查询线程）、`ApplyFilter`（渲染线程） |
| 托盘 | `AddTrayIcon` / `RemoveTrayIcon` / `ShowTrayMenu` / `HideToTray` / `ShowMainWindow` |
| 窗口过程 | 消息分发、自绘命中测试、语言切换 |
| 入口 | DPI、GDI+、注册表语言、窗口类、居中创建、消息循环 |

## 4. 数据流

```
                    ┌──────────────────────────────┐
   点击查询 ───────▶ │ StartQuery()                 │
                    │   std::thread: QueryProcesses│  WMI → vector<ProcEntry>
                    └──────────────┬───────────────┘
                                   │ PostMessage(WM_APP_RESULTS, payload*)
                                   ▼
                    ┌──────────────────────────────┐
   键入 / 切开关 ──▶ │ ApplyFilter()                │
   防抖 220ms        │   ++g_renderGen              │
                    │   std::thread: BuildRtf()    │  纯 CPU，拼一整篇 RTF
                    └──────────────┬───────────────┘
                                   │ PostMessage(WM_APP_RENDER, RenderResult*)
                                   ▼
                    ┌──────────────────────────────┐
                    │ UI 线程：gen 校验 → ApplyRtf │
                    │   一次 EM_STREAMIN(SF_RTF)   │
                    └──────────────────────────────┘
```

### 4.1 为什么要把渲染丢到线程

初版是在 UI 线程里手工拼纯文本再逐段套格式：

1. `SetWindowTextW` 两万字符；
2. 对每条记录（2 行）发 `EM_EXSETSEL + EM_SETCHARFORMAT`，400 条 ≈ 800 次跨进程 `SendMessage`；
3. 全篇 `EM_SETPARAFORMAT` 触发一次整篇重排。

键入一个字符就是几百毫秒的白屏。改造后：

- **防抖**：`EN_CHANGE` 只重置 220ms 定时器，停止输入才真正渲染；
- **RTF 在后台线程生成**：颜色、字体、加粗、高亮底全部编码进 RTF 文本，UI 线程只做一次流式灌入；
- **generation 号**：每次 `ApplyFilter` 自增，回调里 `gen != g_renderGen` 就直接 `delete` 丢弃，快速连打不会排队渲染过期结果；
- **快照**：进程列表用 `std::shared_ptr<const std::vector<ProcEntry>>`，工作线程拿一份引用，主线程替换指针互不影响。

实测全量 400 进程渲染期间，窗口消息响应 0–5ms（改造前是几百毫秒级别的卡死）。

### 4.2 RTF 的几个细节

- 头部 `{\rtf1\ansi\ansicpg1252\deff0\uc1}`；字体表 `f0=Consolas`（数据）、`f1=Microsoft YaHei UI`（中文）；
- 颜色表 4 项：正文 `#3A2E48`、标题行 `#704496`、高亮字 `#6C4094`、高亮底 `#EDE2FA`；
- 字号 `\fs21` = 10.5pt ≈ 14px，段后距 `\sa45`（45 twips ≈ 3px）；
- **非 ASCII 必须转 `\uNNNN?`** 并用 `{\f1 …}` 包住连续的中文段，否则默认 ANSI 代码页会输出乱码；大括号配对错一个，整篇解析失败、Memo 直接空白；
- 换行用 `\par`，不用 `\r\n`。

## 5. UI 结构

- 真子窗口只有两个：搜索框（`EDIT`，ID 1001）和 Memo（`RICHEDIT50W`，ID 1002）。
- 其余控件（三个按钮、三个开关、语言胶囊）都是父窗口自绘 + 手写命中测试：`RebuildHotspots` 在每次 `WM_SIZE` / 语言切换时重算 `std::vector<Hotspot>`，`WM_MOUSEMOVE` 找 hover，`WM_LBUTTONDOWN/UP` 找点击。
- 按钮宽度按文字 `MeasureString` 实测后加内边距，所以"查询 / Refresh"、"以管理员运行 / Run as admin"都能自适应，不用为两种语言写死两套坐标。
- 双缓冲：`WM_PAINT` 里 `CreateCompatibleBitmap` → `Graphics` 绘制 → `BitBlt`。

## 6. 多语言

- `enum Lang { LANG_ZH, LANG_EN }`，两张 `const Strings` 表，`T()` 返回引用；
- 状态栏文字不存字符串，而是存 **状态类型 + 参数**（`StatusKind` + `g_statusMatched`），`StatusText()` 现算——这样切语言时状态栏会自动跟着变，不需要追着改所有赋值点；
- 字体跟着语言走：中文用 `Microsoft YaHei UI`，英文用 `Segoe UI`（`Strings::uiFont`）；
- 首次运行按 `GetUserDefaultUILanguage()` 的低字节判断是否 `0x04`（中文）；用户点过胶囊就写入注册表，之后以注册表为准；
- 切换时 `ApplyLanguage()` 统一做：窗口标题、搜索框提示语、字体、热区、重绘、重新渲染 Memo。

## 7. 托盘

- `Shell_NotifyIconW(NIM_ADD)` 在 `WM_CREATE` 里注册，回调消息 `WM_APP_TRAY`；
- `WM_CLOSE` 不退出，`HideToTray()` 隐藏窗口并弹一次气泡提示（只弹第一次）；
- `WM_SIZE == SIZE_MINIMIZED` 同样进托盘；
- 托盘双击/左键 → `ShowMainWindow()`；右键 → `TrackPopupMenu`（显示 / 重新查询 / 退出）；
- 退出走托盘菜单：`NIM_DELETE` → `DestroyWindow` → `WM_DESTROY` 里 `PostQuitMessage`。

**坑**：`ShowWindow(SW_RESTORE)` 恢复一个隐藏窗口时，Windows 会把窗口压回 `WM_GETMINMAXINFO` 里的最小尺寸（720×500）。所以隐藏前用 `GetWindowRect` 记住正常尺寸（`g_normalRect`），恢复时用 `SetWindowPos` 还原。

## 8. 启动居中与 DPI

- 进程启动即 `SetProcessDpiAwarenessContext(PER_MONITOR_AWARE_V2)`（清单里也声明了，双保险）；
- `g_dpi` 从 `GetDeviceCaps(LOGPIXELSX)` 取，所有尺寸走 `S()` / `SF()` 缩放；
- 居中用 `SPI_GETWORKAREA`（工作区，避开任务栏）而不是屏幕分辨率，窗口尺寸先 `AdjustWindowRectEx` 换成外框尺寸再算左上角。

## 9. 踩过的坑一览

| 现象 | 原因 | 处理 |
| --- | --- | --- |
| 逐段上色全错位 | RichEdit 内部把 `\r\n` 归一化成 `\r`，字符偏移整体漂移 | 旧文本路径统一用 `\r`；现在走 RTF 的 `\par` |
| 复制出来每条记录多一个空行 | `WM_GETTEXT` 返回的已经是 `\r\n`，又转了一次 | 不再转换 |
| `GetWindowTextLength` 对 Memo 返回 0 | RichEdit 不响应这个 API | 用 `WM_GETTEXTLENGTH` / `WM_GETTEXT` |
| .rc 报 CVT1100 资源重复 | `.rc` 里的 MANIFEST 与链接器自动生成的清单冲突 | 链接加 `/MANIFEST:NO` |
| 多倍行距、大段空白 | `bLineSpacingRule=5` + `dyLineSpacing=105` 等于 5.25 倍行距 | 只保留 `PFM_SPACEAFTER` |
| 中文件属性乱码 | `.rc` 默认按 ANSI 代码页解析 | 文件头加 `#pragma code_page(65001)` |
| 从托盘恢复后窗口变小 | `SW_RESTORE` 套用了最小跟踪尺寸 | 记住 `g_normalRect` 再 `SetWindowPos` |
| 截图抓到别的窗口 | `CopyFromScreen` 抓的是屏幕 | 调试统一用 `PrintWindow(hwnd, dc, 2)` |

## 10. 已知限制

- `csrss.exe`、`smss.exe` 这类受保护进程，即使提权 WMI 也拿不到命令行，会标注"不可读"。
- 少数程序（例如某些游戏平台）会改写自己的命令行字符串，WMI 返回的可能不含 exe 完整路径——这是被采集进程的真实状态，不是工具的问题。
- 过滤是子串匹配，没有正则。真需要正则的话，把 `ContainsNoCase` 换成 `std::wregex` 即可。
- 没有做单实例限制，多开会有多个托盘图标。