# Bitlody 架构与开发约定

Bitlody 是界面轻软、动效带一点像素质感、AI 原生的数字音频工作站。C++20，主力平台 Windows（MSVC），同时支持 macOS。

## 1. 分层

下层不知道上层的存在；`src/<模块>/` 各自编成一个静态库 `bitlody_<模块>`，源文件自动收集，新增文件不用改 CMake。

| 模块 | 职责 | 入口头文件 |
|---|---|---|
| `core` | 歌曲模型、历史、节拍换算、乐理、文件格式、编辑运算 | `Model.h` `Document.h` `TempoMap.h` `Music.h` `Edit.h` `Diff.h` |
| `music` | 音符文本记谱、和弦进行、鼓点与贝斯生成 | `NoteText.h` `Generate.h` |
| `dsp` | 振荡器、滤波器、FFT、分析、实时线程工具 | `Realtime.h` `AudioData.h` |
| `devices` | 设备接口与参数描述；子目录 `chip/` `analog/` `effects/` 是各自独立的库，放具体的乐器和效果器 | `Device.h` `Param.h` |
| `host` | 外部插件（VST3/AU）与 MIDI 硬件 | `PluginHost.h` `MidiHub.h` |
| `engine` | 音频图、走带、录音、离线渲染、媒体池 | `Engine.h` `MediaPool.h` |
| `gfx` | 抗锯齿矢量画布、文字、图标、CPU 与 OpenGL 渲染器 | `Canvas.h` |
| `api` | 命令系统与会话；子目录是各自独立的库：`commands/` 歌曲命令，`server/` MCP/HTTP 服务器与应用命令，`boot/` 组装完整会话 | `Command.h` `Session.h` `ApiServer.h` |
| `ui` | 视图树、主题、动画、输入；子目录是各自独立的库：`controls/` 控件，`overlay/` 菜单/对话框/粒子/快捷键，`song/` 各面板共用的歌曲部件（参数绑定、右键菜单、拖放约定），其余每个面板一个，`main/` 主窗口布局 | `View.h` `UiContext.h` `SongWatch.h` `Theme.h` `Overlay.h` `Panels.h` `song/*.h` |
| `app` / `cli` | 桌面程序 / 命令行与 MCP stdio 桥 | |

## 2. 四条贯穿全局的设计

**歌曲是不可变快照。** `Project` 是一棵 `Cow<T>`（写时复制）节点组成的树。所有修改都走 `Document::edit()`：拿到一份私有副本，改完发布为新快照。因此撤销就是换回旧指针，音频引擎、渲染线程、API 线程可以随时拿着快照读，AI 的“提案”就是另一条分支。`Cow::same()` 判断两份状态的某个部分是否同一个对象，找变化只需比指针。

**一切操作都是命令。** 按钮、菜单、快捷键、命令面板、脚本、AI 调用的是同一套 `Command`。命令用数据声明参数，由此生成校验、MCP 工具清单、命令行帮助和文档。人能做的，AI 就能做。拖拽这类高频手势可以直接 `ui.edit(label, mergeKey, fn)`，但同样的能力必须也有对应命令，且两者共用 `core` 里的运算函数。

**引擎跟着快照走。** `Engine` 监听 `Document`，对比新旧快照后只更新变化的部分：建/销毁处理器、推送参数、替换播放事件表。界面从不直接操作处理器。

**界面每帧整体重画，但只在需要时画。** 视图树每帧输出一份 `DrawList`（几千到几万个四边形，一次绘制调用）。没人调用 `requestFrame()` 就不产生新帧，空闲时 CPU/GPU 占用为零。

## 界面风格

参考 `docs/images/main.png`、`mixer.png`（真实界面）、`controls.png`（全部控件，`ui_shot --view gallery` 画出）和 FL Studio 的配色：低饱和石板蓝灰底、柔和的片段与音符色、元素带一点圆角、该圆的地方真圆、平滑文字、细腻阴影。

- 颜色、圆角一律取自 `Theme`，视图里不写死颜色。内容最亮，外壳退后；一屏只有一个主强调色。
- 每个可点的东西都有悬停、按下、松开的动画，80–220 ms，用 `Anim.h`；输入立刻生效，画面随后跟上，动画绝不拖慢操作。
- 像素质感只出现在运动里：删除时碎成小方块（`setDissolve` + `Particles::crumble`）、点击时像素涟漪（`Canvas::ripple`）、切换面板时像素帘（`Canvas::wipe`）、音符触发时迸出小方块（`Particles::sparkle`）。静止画面里没有像素锯齿。
- AI 做的和建议的一律用 `theme().ai` 这个颜色。

## 3. 线程

| 线程 | 能做什么 |
|---|---|
| 消息线程 | 改歌曲、跑命令、创建插件、界面布局与绘制指令。单次任务控制在几毫秒内 |
| 音频线程与其工作线程 | 只读已发布的数据；**禁止**分配/释放内存、加锁、文件与日志、抛异常、无上限循环 |
| OpenGL 线程 | 提交 `DrawList` |
| 服务器线程 | 通过 `Session::callOnMessageThread` 进入消息线程 |
| 后台线程 | 解码、波形概览、离线渲染、插件扫描 |

跨到音频线程用 `dsp/Realtime.h`：`SpscQueue`（事件、参数）、`Handover`（整块不可变数据）、原子变量（电平表）。

## 4. 单位与约定

- 时间：歌曲内部用整数 `Tick`（960/拍），对外 API 用拍（四分音符，可为小数）。换算用 `beatsToTicks` / `ticksToBeats` / `TempoMap`。
- 音高：C4 = MIDI 60。
- 电平：对外 dB，`kSilenceDb`（-96）及以下视为静音；引擎内部线性。
- 参数：内置设备一律用真实单位（Hz、dB、ms），由 `ParamSpec` 负责和 0..1 互转；外部插件用 0..1。
- id：JSON 里带前缀，`t3` 轨道、`c12` 片段、`n841` 音符、`d7` 设备、`a5` 自动化、`m2` 标记、`f4` 媒体。
- 界面坐标：1 单位 = 100% 缩放下的 1 个点，绘制坐标可以是小数。矩形和方框的边默认对齐到物理像素（清晰），滑动中的东西用 `setSnap(false)`（平滑）。
- 界面文字：`ui.tr("English", "中文")`，两种语言写在一起。
- 字符串：`core`/`api` 用 UTF-8 的 `std::string`；与 JUCE 互转用 `toJuce` / `fromJuce`。非 ASCII 字面量直接写在源码里（MSVC 用 `/utf-8` 编译）。

## 5. 代码规则

风格跟随现有文件：4 空格缩进，类型 `PascalCase`，函数与变量 `camelCase`，成员变量结尾 `_`，常量 `kName`，头文件 `#pragma once`，按 `"模块/文件.h"` 引用。头文件开头写清楚这个东西是什么、怎么用；实现里只注释“为什么”。能用简单函数就不要抽象。失败用 `Result<T>`，错误要说明出了什么问题、应该怎么做。

**必须能过 MSVC**（在 Mac 上写代码时尤其注意）：
- 不用 GNU 扩展：语句表达式、变长数组、`__attribute__`、`__builtin_*`、`typeof`、零长数组、指定初始化乱序。
- 单个字符串字面量不超过 16 KB（C2026）；需要更长就放进 `assets/`。
- 包含用到的每个标准头（`<algorithm>` `<array>` `<cstring>` `<numeric>` …），不要依赖间接包含。
- 不用 `ssize_t`、`M_PI`（用 `std::numbers::pi` 或 `juce::MathConstants`）、`strcasecmp`、`usleep`、`<unistd.h>` 等 POSIX 接口；平台相关代码用 `JUCE_WINDOWS` / `JUCE_MAC` 隔开并保证两边都有实现。
- `long` 在 Windows 是 32 位：用 `int`、`std::int64_t`。文件路径走 `juce::File`，不要手拼 `/`。
- lambda 里用到的 `constexpr` 局部变量要显式捕获或声明为 `static constexpr`；模板里依赖名称写全 `typename` / `this->`。
- `<windows.h>` 只允许出现在 `*_win.cpp`；`httplib.h` 必须先于它被包含，并且只在 `.cpp` 里包含。

**编得过但结果不同**（Mac 上测不出来，只能靠写法避免）：
- 单个 `Json` 不要放进花括号：`Json x{o}`、`return {o}`、`f({o})` 在 clang 是单元素数组，在 MSVC 是拷贝。拷贝用 `=` 或 `( )`，列表写 `Json::array({o})`。
- 一次调用的多个参数求值顺序相反（MSVC 从右往左）：不要在同一次调用里取两个随机数、两个新 id，或两次读同一个流。拆成两条语句。
- 不用 `std::uniform_*_distribution`、`std::shuffle`（同一个种子结果不同），用 `dsp::Random`；不要依赖 `unordered_map` 的遍历顺序，排序时用 id 作最后一个比较条件。
- 自己的辅助函数别和标准库重名（`quoted`、`size`、`data` …）：MSVC 的头文件会间接带进更多名字。

## 6. 构建与测试

```
cmake --preset windows            # 或 macos / linux
cmake --build --preset windows
ctest --preset windows
```

- 单测放 `tests/<模块>/*.cpp`，编成 `test_<模块>`（Catch2）。测试要验证行为，不要照抄实现。
- `ui_shot` 不需要窗口和显卡就能把任意面板渲染成 PNG，并能播放输入脚本，做界面时用它看效果：
  `ui_shot --view piano_roll --size 1200x420 --script steps.json --out shot.png`；开发单个面板时编译 `shot_<面板>` 即可，不受其他面板影响。
- `Bitlody --gl-check <目录>` 对比 OpenGL 与软件渲染的画面，应当逐像素一致。
- 音频线程代码的测试要用 `tests/support/` 里的分配检测器，确认 `process()` 内零分配。
