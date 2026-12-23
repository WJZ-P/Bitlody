# Bitlody

**AI 原生的数字音频工作站。** 界面轻软，动效里带一点像素质感；人能做的每一件事，AI 都能通过同一套接口做到。

*An AI-native digital audio workstation for Windows and macOS. Everything a person can do in the window, an AI can do through MCP, HTTP or the command line. The interface speaks English and Chinese.*

![编曲与钢琴卷帘](docs/images/main.png)

![混音台](docs/images/mixer.png)

## 能做什么

- **编曲、钢琴卷帘、步进格、混音台、设备链**一应俱全：片段拖拽、链接片段、自动化曲线、编组、发送、侧链、弯音和多通道控制器。
- **内置 7 件乐器**：芯片合成器、FM 合成器、复音合成器、鼓机、采样器、SoundFont 播放器、拨弦；还有均衡、压缩、混响、延迟、失真、调制、节奏门等效果器，以及琶音、和弦、音阶等音符效果。不装任何插件就能做完一首歌。
- **加载 VST3 插件**（macOS 上另有 Audio Unit）。扫描在独立进程里进行，某个插件崩溃不会带走你的工程。
- **MIDI 键盘即插即用**，旋钮和推子可以“学习”到任何参数；没有键盘时用电脑键盘也能弹。
- **录音、离线导出**（WAV / FLAC / OGG，混音或分轨，附响度与真峰值报告）。
- **没有静止的按钮，也没有白转的风扇**：所有控件都有悬停和按下的动画，但画面不动时 CPU 和显卡占用为零。

## 和 AI 一起做音乐

AI 不是贴在旁边的聊天框，而是另一双能摸到工程的手。它能读懂整首歌、写音符、换音色、拧旋钮、画自动化、混音，还能“听”——用响度、频段、遮蔽等数据检查自己写的东西。

三种用法，任选其一：

1. **软件里的 AI 面板**：选中一段音乐，直接说要什么。
2. **你已经在用的 AI 工具**：Claude Code、Claude Desktop、Codex、Gemini CLI、Cursor、VS Code。在“设置 → AI”里一键复制连接命令，或者在终端里运行：

   ```
   bitlody-cli setup claude --write
   ```

   把 `claude` 换成 `codex`、`gemini`、`cursor`、`vscode` 或 `claude-desktop` 即可。之后对它说“给第二段副歌加一个更忙的贝斯”就行。
3. **自己写脚本**：`bitlody-cli call track_add --name Bass`，或直接访问本机的 HTTP / MCP 接口。`bitlody-cli list` 列出全部命令。

放心让它动手：

- AI 的每次改动都有颜色标记，**一轮对话是一步撤销**；你可以只撤销它的修改，保留自己后来的工作。
- 拿不准的改动会以**提案**出现：先看到半透明的预览，先听前后对比，再决定接受还是放弃。
- 锁定的轨道 AI 不能碰。
- 接口只监听本机，并需要令牌。不想用时可以在设置里关掉。

## 安装与构建

### Windows（主力平台）

需要 [Visual Studio 2022](https://visualstudio.microsoft.com/)（勾选“使用 C++ 的桌面开发”，自带 CMake 和 Ninja）和 Git。第一次配置会自动下载 JUCE。

在“Developer PowerShell for VS 2022”里：

```powershell
cmake --preset windows-ninja
cmake --build --preset windows-ninja
.\build\windows-ninja\Bitlody_artefacts\RelWithDebInfo\Bitlody.exe
```

想用 Visual Studio 打开工程，就把 `windows-ninja` 换成 `windows`（VS 2022）或 `windows-vs2026`，解决方案在 `build/` 下对应的文件夹里。

打包成压缩包和安装程序（安装程序需要 [NSIS](https://nsis.sourceforge.io/)）：

```powershell
cmake --build --preset windows-ninja --target package
```

### macOS

需要 Xcode 命令行工具、CMake 3.24 以上和 Ninja。

```bash
cmake --preset macos
cmake --build --preset macos
open build/macos/Bitlody_artefacts/RelWithDebInfo/Bitlody.app
```

## 第一次打开

1. 欢迎页里选主题和语言，确认声音设备能响。Windows 上推荐 ASIO；没有专用驱动时用 Windows Audio（WASAPI）。
2. 按 `T` 加一条轨道，或者从左边浏览器拖一件乐器到编曲区。
3. 在轨道上双击新建片段，再双击片段打开钢琴卷帘，画几个音符，按空格听。
4. 按 `Ctrl+K` 打开命令面板，什么功能都能搜到；`F1` 查看全部快捷键。

更详细的说明见 [使用手册](docs/USER_GUIDE.md)。

## 参与开发

- 先读 [架构与开发约定](docs/ARCHITECTURE.md)：分层、线程规则、代码风格、MSVC 注意事项。
- 跑测试：`ctest --preset windows-ninja`（或 `macos`）。不需要声卡、窗口和显卡。
- 看界面不用开窗口：`ui_shot --view main --out main.png`，还能带输入脚本。
- 在 Mac 上检查 Windows 能否编过：`scripts/wincheck/`。

## 第三方组件

[JUCE](https://juce.com)、[nlohmann/json](https://github.com/nlohmann/json)、[cpp-httplib](https://github.com/yhirose/cpp-httplib)、[Signalsmith Stretch](https://github.com/Signalsmith-Audio/signalsmith-stretch)、[TinySoundFont](https://github.com/schellingb/TinySoundFont)、[Catch2](https://github.com/catchorg/Catch2)、[Phosphor Icons](https://phosphoricons.com)、[Resource Han Rounded](https://github.com/CyanoHao/Resource-Han-Rounded)。各自的许可证见“设置 → 关于”。
