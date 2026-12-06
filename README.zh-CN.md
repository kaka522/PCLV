# ProcCmdLine · 进程命令行查看器

[![build](https://github.com/kaka522/PCLV/actions/workflows/build.yml/badge.svg)](https://github.com/kaka522/PCLV/actions/workflows/build.yml)

一个小巧的原生 Windows 小工具：**列出所有正在运行的进程的完整命令行**，输入关键字即时模糊过滤，支持参数拆分、关键字高亮、中英文界面切换和托盘驻留。

纯 **Win32 API + GDI+**，没有 Qt / MFC / ImGui，没有任何运行时依赖，一个 `main.cpp` + CMake 就能编出来。

![中文界面](docs/screenshots/ui-zh.png)

![English UI](docs/screenshots/ui-en.png)

---

## 为什么写它

任务管理器只告诉你进程在跑，`wmic process` 告诉你一切但糊成一屏。想知道"这个 SuperTank 到底是哪个实例、用什么参数启动的"，两边都不好用。

ProcCmdLine 把一次 WMI 快照放在内存里，**每敲一个字符就重新过滤**，输入 `supertank` 立刻只剩那个进程和它的完整命令行。

## 功能

- **完整命令行**：WMI `Win32_Process` 取，带引号的路径、`--flag=value` 都原样显示
- **模糊过滤**：进程名 + 命令行任意位置，不区分大小写，边打边过滤
- **只匹配进程名**：避免"关键字只是出现在别人参数里"的误命中
- **拆分参数**：`CommandLineToArgvW` 拆 argv，一行一个，引号/转义规则与目标程序实际收到的一致
- **关键字高亮**：命中处淡紫底 + 深紫字
- **复制**：整份结果进剪贴板（`Ctrl+C` 也行）
- **以管理员运行**：一键提权重启，提权后才能读到 SYSTEM 等受保护进程的命令行
- **中英双语**：运行中随时切换，会记住选择，首次启动按系统 UI 语言自动判断
- **托盘驻留**：关闭窗口不退出程序，图标留在通知区，双击恢复
- **启动居中**、Per-Monitor V2 DPI、淡紫主题

## 环境要求

- Windows 10 / 11（x64，也可编 x86）
- Visual Studio 2019/2022（C++ 桌面开发负载）或任意 MSVC 工具链
- CMake 3.16+

## 编译

```powershell
cmake -S . -B build -G "Visual Studio 16 2019" -A x64
cmake --build build --config Release
```

产物：`build/bin/ProcCmdLine.exe`

换生成器也行：

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

## 用法

1. 双击 exe，程序在后台枚举进程并显示列表。
2. 直接输入关键字——进程名、端口号、路径片段、`-d=https://` 前缀都可以。
3. 打开 **拆分参数** 看逐个参数的拆解；打开 **只匹配进程名** 只用映像名过滤。
4. **复制** 或 `Ctrl+C` 把当前结果放进剪贴板。
5. 高权限进程显示 `（不可读，需管理员权限）` 时，点 **以管理员运行**。

切换语言：右下角 `中 | EN` 胶囊。选择保存在

```
HKEY_CURRENT_USER\Software\SuiYuErAn\ProcCmdLine   值：Lang = zh | en
```

删掉这个值就恢复"按系统 UI 语言自动判断"。

托盘：关闭窗口 = 收进托盘；右键托盘图标有 **显示窗口 / 重新查询 / 退出**。

## 目录结构

```
main.cpp                 全部实现（UI、WMI、渲染、i18n、托盘）
app.rc / app.manifest    图标、版本信息、DPI 与 UTF-8 清单
app.ico                  多尺寸图标 16/24/32/48/64/128/256
CMakeLists.txt           构建脚本
.github/workflows/        CI：MSVC x64 / Win32 自动构建
docs/ARCHITECTURE.md     架构说明
CHANGELOG.md             开发日志
README.md                English README
```

## 持续集成

GitHub Actions 每次 push / PR 都会用 MSVC 编 x64 和 Win32 两个版本，编好的 exe 作为 artifact 附在构建结果里。

## 文档

- [架构说明](docs/ARCHITECTURE.md)——线程模型、RTF 渲染管线、多语言、托盘，以及踩过的坑
- [开发日志](CHANGELOG.md)
- [English README](README.md)

## 许可

MIT，见 [LICENSE](LICENSE)。

随遇而安 出品 · QQ **168751**

