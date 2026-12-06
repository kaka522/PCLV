# ProcCmdLine — Process Command Line Viewer

[![build](https://github.com/kaka522/PCLV/actions/workflows/build.yml/badge.svg)](https://github.com/kaka522/PCLV/actions/workflows/build.yml)

A tiny native Windows tool that lists the **full command line of every running process**, with instant fuzzy filtering, keyboard-highlighting, bilingual UI (中文 / English) and a tray icon.

Pure **Win32 + GDI+**. No Qt, no MFC, no ImGui, no runtime dependencies — a single `main.cpp` and CMake.

![English UI](docs/screenshots/ui-en.png)

![中文界面](docs/screenshots/ui-zh.png)

---

## Why

Task Manager shows you *that* a process is running, and `wmic process` shows you everything but in a wall of text. When you need to answer "which instance of SuperTank is that, and with which arguments did it start?", neither is pleasant.

ProcCmdLine keeps one WMI snapshot in memory and filters it **on every keystroke**, so typing `supertank` instantly leaves you with only the process you care about — command line, PID and all.

## Features

- **Full command lines** — via WMI `Win32_Process`, including quoted paths and `--flag=value` pairs
- **Fuzzy filter** — case-insensitive substring match over process name *and* command line, applied as you type
- **Process name only** toggle — avoids false hits from a keyword that merely appears in someone's arguments
- **Split arguments** — `CommandLineToArgvW`, one argument per line, so quoting and escaping match what the target process actually received
- **Keyword highlight** — matched substrings get a soft violet background
- **Copy** — whole result to clipboard (`Ctrl+C`)
- **Run as admin** — relaunch elevated so SYSTEM / protected process command lines become readable
- **Bilingual UI** — 中文 / English, switchable at runtime, remembered across restarts, auto-selected from the system UI language on first run
- **Tray icon** — closing the window keeps the app running in the notification area; double-click restores it
- **Centered on launch**, per-monitor DPI aware, violet theme

## Requirements

- Windows 10 / 11 (x64; also builds for x86)
- Visual Studio 2019/2022 with the C++ desktop workload, or any MSVC toolchain
- CMake 3.16+

## Build

```powershell
cmake -S . -B build -G "Visual Studio 16 2019" -A x64
cmake --build build --config Release
```

The binary lands in `build/bin/ProcCmdLine.exe`.

Other generators work too:

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

## Usage

1. Launch the exe. It enumerates processes in the background and shows the list.
2. Type a keyword — e.g. `supertank`, a port number, a path fragment, a `-d=https://` prefix.
3. Flip **Split arguments** to see the argv breakdown; flip **Process name only** to filter on the image name alone.
4. **Copy** or `Ctrl+C` puts the visible result on the clipboard.
5. If high-privilege processes show `(unreadable, admin rights required)`, hit **Run as admin**.

Language: use the `中 | EN` pill in the bottom-right corner. The choice is stored in

```
HKEY_CURRENT_USER\Software\SuiYuErAn\ProcCmdLine   value: Lang = zh | en
```

Delete the value to fall back to automatic detection (system UI language).

Tray: closing the window hides it to the tray; right-click the tray icon for **Show window / Refresh / Exit**.

## Repository layout

```
main.cpp                 全部实现（UI、WMI、渲染、i18n、托盘）
app.rc / app.manifest    图标、版本信息、DPI 与 UTF-8 清单
app.ico                  多尺寸图标 16/24/32/48/64/128/256
CMakeLists.txt           构建脚本
.github/workflows/        CI：MSVC x64 / Win32 自动构建
docs/ARCHITECTURE.md     架构说明
CHANGELOG.md             开发日志
README.zh-CN.md          中文说明
```

## CI

GitHub Actions builds the project with MSVC for both x64 and Win32 on every push and pull request; the compiled exe is attached as a build artifact.

## Documentation

- [Architecture](docs/ARCHITECTURE.md) — threading model, RTF rendering pipeline, i18n, tray, and the traps found along the way
- [Changelog / dev log](CHANGELOG.md)
- [中文 README](README.zh-CN.md)

## License

MIT — see [LICENSE](LICENSE).

Made by **随遇而安** · QQ **168751**

