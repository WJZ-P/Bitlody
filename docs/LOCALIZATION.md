# 桌面界面语言

[desktop.txt](../assets/lang/desktop.txt) 使用 UTF-8，每行用制表符分隔资源键、英文、简体中文和繁体中文。界面通过 `ui.label("track.freeze")` 取词。首批提取了工程恢复、音频编辑、扒谱、轨道冻结和联合编辑。其余控件继续使用现有的 `ui.tr` 和 `Caption`，修改时按模块迁移。

- 英文是基准。繁中优先用独立译文，缺失时用已有词表转换简中。中文都缺失时回到英文。未知语言回退英文，未知键显示键名以便定位。
- 用户的轨道名、片段名、文件名和插件名要保留原文。绘制时用 `gfx::ScopedVerbatim`，下拉框、菜单和列表用 `verbatim`。测量和省略必须走同样的路径。编辑框写回原值。
- 新增资源应检查三语、窄窗口和高 DPI。长文件名可省略，完整路径要能通过悬停或文件选择器查看。优先缩短操作文字，确保关键操作在窄窗口仍可从菜单找到。
- 回归覆盖 `tests/ui_base/StringsTests.cpp`、`tests/gfx/WordsTests.cpp`、`tests/ui_pianoroll/MultiClipMenuTests.cpp`。截图用 `ui_shot --language en`、`zh`、`zh-Hant`。

## 日语桌面版评估

网页和 README 已经有日语翻译。桌面版还存在散落的双语文字、设备说明、快捷键和错误提示。现有网页日语版用系统字体，桌面自绘字体仍需测试假名、标点和常用汉字。当前暂不显示日语选项。下一步先逐模块提取其余资源，在 Windows 与 macOS 核对字体回退、日文输入、搜索和对话框宽度，再开放语言切换。
