# 资源

全部嵌入程序，不需要安装。

| 路径 | 来源 | 许可 |
|---|---|---|
| `fonts/ui-*.ttz` | [资源圆体 Resource Han Rounded CN](https://github.com/CyanoHao/Resource-Han-Rounded) 0.990 的子集，由 `tools/fonts/make_ui_fonts.py` 生成 | OFL 1.1 |
| `icons/phosphor.icons` | [Phosphor Icons](https://github.com/phosphor-icons/core) 2.0.8，由 `tools/icons/make_icons.py` 生成 | MIT |
| `icons/bitlody.icons` | 本项目绘制 | 同本项目 |
| `themes/*.theme.json` | 界面配色 | 同本项目 |
| `icon/*` | 应用、界面和歌曲文件的像素音符，由 `tools/icons/make_app_icon.cjs` 生成 | 同本项目 |
| `lang/zh-Hant.txt` | 简体转繁体（台湾用语）的词表，由 `tools/lang/make_traditional.py` 生成，含 [OpenCC](https://github.com/BYVoid/OpenCC) 词典数据 | 词典数据 Apache-2.0，其余同本项目 |
| `macos/` | macOS 上的文件类型说明和各语言的系统提示，放在程序包里 | 同本项目 |

图标已随仓库提供，编译时不需要 Node。仅在重新绘制时安装 `@resvg/resvg-js@2.6.2`，在仓库根目录运行
`node tools/icons/make_app_icon.cjs assets/icon site/img`，同步生成各尺寸 PNG、歌曲的 ICO 和 ICNS。单色菜单图标为 `icons/bitlody.icons` 中的 `bitlody-note`。
