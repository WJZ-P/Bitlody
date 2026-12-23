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

JUCE 自带的 VST3 SDK（MIT）与 ASIO SDK（GPLv3）随 JUCE 一起使用。因为 JUCE 采用 AGPLv3，公开分发 Bitlody 的二进制时需要遵守 AGPLv3，或者购买/申请 JUCE 的商业许可。
