# Bitlody

AI 原生的数字音频工作站：C++20 + JUCE 9，自绘 OpenGL 界面，主力平台 Windows（MSVC），同时支持 macOS。

动手前先读 `docs/ARCHITECTURE.md`：分层、线程规则、单位约定、界面风格、MSVC 注意事项都在那里，且必须遵守。

## 常用命令

```
cmake --preset windows-ninja            # 或 windows（VS 工程）/ macos
cmake --build --preset windows-ninja
ctest --preset windows-ninja            # 全部测试，不需要声卡、窗口和显卡
```

只改了一个模块时，编译并运行它自己的测试最快，例如 `cmake --build build/macos --target test_core`。

- 看界面：`shot_<面板>`（单个面板）或 `ui_shot --view main` 直接渲染成 PNG，可带输入脚本，用法见 `tools/ui_shot/main.cpp` 开头。
- 核对显卡渲染：`Bitlody --gl-check <目录>`，报告应为 0 个可见差异。
- 在 Mac 上检查 Windows 能否编过：`scripts/wincheck/`。

## 容易踩的坑

- 改歌曲只能走 `Document::edit()` 或命令；`Cow::edit()` 拿到的引用在列表结构变化后失效。
- 新增操作先想“AI 怎么调用它”：界面能做的必须有对应命令，运算放 `core/Edit.h`，两边共用。
- `process()` 里不许分配内存、加锁、写日志；测试用 `tests/support/NoAlloc.h` 检查。
- 界面颜色只取自 `Theme`；画面有变化要 `requestFrame()`，否则不会刷新。
- 在 Mac 上写的代码最终要过 MSVC：别用 GNU 扩展，标准头文件要包含全。
