# 第三方代码

| 目录 | 项目 | 版本 | 许可 |
|---|---|---|---|
| `JUCE/`（不入库，配置时自动下载） | [JUCE](https://github.com/juce-framework/JUCE) | 9.0.7 | AGPLv3 或 JUCE 商业许可 |
| `httplib/` | [cpp-httplib](https://github.com/yhirose/cpp-httplib) | 0.72.0 | MIT |
| `json/` | [nlohmann/json](https://github.com/nlohmann/json) | 3.12.0 | MIT |
| `catch2/`（仅测试） | [Catch2](https://github.com/catchorg/Catch2) | 3.16.1 | BSL-1.0 |
| `signalsmith/` | [signalsmith-stretch](https://github.com/Signalsmith-Audio/signalsmith-stretch) `88061fd` + [linear](https://github.com/Signalsmith-Audio/linear) `7bb1c8f` | | MIT |
| `tsf/` | [TinySoundFont](https://github.com/schellingb/TinySoundFont) `a3621a1` | | MIT |
| `../assets/lang/zh-Hant.txt`（简繁词表） | [OpenCC](https://github.com/BYVoid/OpenCC) 的词典数据 | | Apache-2.0 |

Bitlody 本身采用 [AGPLv3](../LICENSE)，因此按 AGPLv3 使用 JUCE。JUCE 自带的 VST3 SDK（MIT）、ASIO SDK（仅 Windows，GPLv3）和编解码库随它一起使用。

安装包里的 `THIRD-PARTY-LICENSES.txt` 由 `cmake/BitlodyLicences.cmake` 生成：先是上面的清单，再是各许可证的原文。新增第三方代码时，两处都要加。

VST2 SDK 的条款与 AGPLv3 不兼容：用 `BITLODY_VST2_SDK_DIR` 编译出来的程序只能自己用，不能分发。
