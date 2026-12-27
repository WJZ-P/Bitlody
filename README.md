<div align="center">

<img src="assets/icon/icon-1024.png" width="112" height="112" alt="">

# Bitlody

**能和 AI 一起动手的编曲软件**

你写前半段，它接后半段。它改过的地方看得见、听得到，也撤得回。

[![build](https://github.com/WJZ-P/Bitlody/actions/workflows/build.yml/badge.svg?branch=main)](https://github.com/WJZ-P/Bitlody/actions/workflows/build.yml)
[![nightly](https://img.shields.io/badge/nightly-Windows%20%7C%20macOS-ffb36b?labelColor=333f48)](https://github.com/WJZ-P/Bitlody/releases/tag/nightly)
![C++20](https://img.shields.io/badge/C%2B%2B20-JUCE%209-9da5eb?labelColor=333f48)
[![AGPLv3](https://img.shields.io/badge/license-AGPLv3-8fcf9f?labelColor=333f48)](LICENSE)

[**网页**](https://wjz-p.github.io/Bitlody/) · [**下载**](#下载) · [使用手册](docs/USER_GUIDE.md)

简体中文 · [繁體中文](README.zh-TW.md) · [English](README.en.md) · [日本語](README.ja.md)

</div>

![编曲与钢琴卷帘](site/img/roll-zh.webp)

## 下载

[**下载正式版 v0.2.1**](https://github.com/WJZ-P/Bitlody/releases/tag/v0.2.1) · 新增跨轨音符编辑、[录音拼接和局部变速](docs/AUDIO_EDITING.md)、[单旋律扒谱预览](docs/TRANSCRIPTION.md)、多代恢复、音色试听和乐器轨冻结。下表为持续更新的 nightly 构建。

| 系统 | 文件 |
|---|---|
| Windows 10 / 11（64 位） | [安装程序](https://github.com/WJZ-P/Bitlody/releases/download/nightly/Bitlody-windows-x64-setup.exe) · [免安装压缩包](https://github.com/WJZ-P/Bitlody/releases/download/nightly/Bitlody-windows-x64.zip) |
| macOS 12 以上（Apple 芯片） | [.dmg](https://github.com/WJZ-P/Bitlody/releases/download/nightly/Bitlody-macos-arm64.dmg) |

每次合入 `main` 都会自动编译、测试和打包，链接始终指向最新的一次。

安装包还没有签名，第一次打开会被系统拦一下：

- **Windows**：在“Windows 已保护你的电脑”里点“更多信息”，再点“仍要运行”。
- **macOS**：打开一次之后，到“系统设置 → 隐私与安全性”里点“仍要打开”。

界面有简体中文、繁体中文和英文，第一次启动时跟随系统语言。

## 能做什么

| 混音台 | 步进格 |
|---|---|
| ![混音台](site/img/mixer-zh.webp) | ![步进格](site/img/steps-zh.webp) |

- **写**：编曲、钢琴卷帘、步进格、自动化、弯音、链接片段。
- **响**：7 件内置乐器（芯片、FM、复音合成器、鼓机、采样器、SoundFont、拨弦），均衡、压缩、混响、延迟、失真等效果器，还有琶音、和弦、音阶。不装插件也能做完一首歌。
- **接**：VST3 插件，macOS 上还有 Audio Unit。扫描在单独的进程里，插件崩溃不会带走工程。
- **弹**：MIDI 键盘插上就能用，旋钮和推子可以绑到任何参数；没有键盘就用电脑键盘。
- **录与导**：录音，导出 WAV / FLAC / OGG，混音或分轨，附响度与峰值报告。
- **一首歌一个文件**：`.bitlody` 里装着曲谱、混音、插件状态和录音，备份或发给别人只要带上它。它是标准 ZIP，[格式公开](docs/SONG_FORMAT.md)。
- **轻**：每个控件都有悬停和按下的动画，画面不动时不占显卡。

## 和 AI 一起做音乐

界面里能做的每件事，AI 都能通过同一套命令做到。它能读懂整首歌，写音符、换音色、画自动化、调混音，再用响度和频段数据检查自己写的东西。

**在软件里说。** 选中一段音乐，在右侧的 AI 面板里直接讲你想要什么。

**从你常用的 AI 工具里说。** 支持 Claude Code、Claude Desktop、Codex、Gemini CLI、Cursor 和 VS Code：

```bash
bitlody-cli setup claude --write
```

把 `claude` 换成 `claude-desktop`、`codex`、`gemini`、`cursor` 或 `vscode` 即可，也可以在“设置 → AI”里复制连接命令。

**自己写脚本。** `bitlody-cli call track_add --name Bass`，或者访问本机的 HTTP / MCP 接口。`bitlody-cli list` 列出全部命令。

放心让它动手：

- 一轮对话是一步撤销；也可以只撤掉它的修改，保留你后来的工作。
- 拿不准的改动先给**提案**：看预览，听前后对比，再决定要不要。
- 锁定的轨道它碰不了。
- 接口只开在本机，并且需要令牌，不用时可以关掉。

## 第一次打开

1. 在欢迎页选好主题和语言，确认声音设备能响。Windows 上推荐 ASIO，没有专用驱动就用 WASAPI。
2. 按 `T` 加一条轨道，或者从左边的浏览器拖一件乐器到编曲区。
3. 在轨道上双击新建片段，再双击片段打开钢琴卷帘，画几个音符，按空格听。
4. `Ctrl+K` 打开命令面板，什么功能都能搜到；`F1` 查看全部快捷键。

## 从源码编译

<details>
<summary><b>Windows</b></summary>

需要 [Visual Studio](https://visualstudio.microsoft.com/)（勾选“使用 C++ 的桌面开发”，自带 CMake 和 Ninja）和 Git。第一次配置会自动下载 JUCE。在 Developer PowerShell 里运行：

```powershell
cmake --preset windows-ninja
cmake --build --preset windows-ninja
.\build\windows-ninja\Bitlody_artefacts\RelWithDebInfo\Bitlody.exe
```

想在 Visual Studio 里打开工程，就把 `windows-ninja` 换成 `windows`（VS 2022）或 `windows-vs2026`。

打包用 `cmake --build --preset windows-ninja --target package`；安装程序需要 [NSIS](https://nsis.sourceforge.io/)。

</details>

<details>
<summary><b>macOS</b></summary>

需要 Xcode 命令行工具、CMake 3.24 以上和 Ninja。

```bash
cmake --preset macos
cmake --build --preset macos
open build/macos/Bitlody_artefacts/RelWithDebInfo/Bitlody.app
```

</details>

## 参与开发

- 先读[架构与开发约定](docs/ARCHITECTURE.md)：分层、线程规则、代码风格、MSVC 注意事项。
- 跑测试：`ctest --preset windows-ninja`（或 `macos`），不需要声卡、窗口和显卡。
- 看界面不用开窗口：`ui_shot --view main --out main.png`，还能带输入脚本。
- 网页在 `site/`：`python3 site/build.py` 生成到 `build/site`，文字在 `site/text/`。
- 发布正式版：推送 `v` 开头的标签，流水线会自动打包并创建发布页。

## 第三方组件

[JUCE](https://juce.com) · [nlohmann/json](https://github.com/nlohmann/json) · [cpp-httplib](https://github.com/yhirose/cpp-httplib) · [Signalsmith Stretch](https://github.com/Signalsmith-Audio/signalsmith-stretch) · [TinySoundFont](https://github.com/schellingb/TinySoundFont) · [Catch2](https://github.com/catchorg/Catch2) · [Phosphor Icons](https://phosphoricons.com) · [Resource Han Rounded](https://github.com/CyanoHao/Resource-Han-Rounded)

各自的许可证见[第三方组件说明](third_party/README.md)。

## 许可证

Bitlody 是自由软件，采用 [GNU AGPLv3](LICENSE)：可以免费使用、修改和分发；分发修改版，或把它放在网络上供人使用时，要以同样的许可证公开源代码。

**你用 Bitlody 做的音乐完全属于你**，不受这个许可证约束，可以商用。

© 2026 WJZ-P
