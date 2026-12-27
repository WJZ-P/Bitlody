<div align="center">

<img src="assets/icon/icon-1024.png" width="112" height="112" alt="">

# Bitlody

**能和 AI 一起動手的編曲軟體**

你寫前半段，它接後半段。它改過的地方看得見、聽得到，也能復原。

[![build](https://github.com/WJZ-P/Bitlody/actions/workflows/build.yml/badge.svg?branch=main)](https://github.com/WJZ-P/Bitlody/actions/workflows/build.yml)
[![nightly](https://img.shields.io/badge/nightly-Windows%20%7C%20macOS-ffb36b?labelColor=333f48)](https://github.com/WJZ-P/Bitlody/releases/tag/nightly)
![C++20](https://img.shields.io/badge/C%2B%2B20-JUCE%209-9da5eb?labelColor=333f48)
[![AGPLv3](https://img.shields.io/badge/license-AGPLv3-8fcf9f?labelColor=333f48)](LICENSE)

[**網頁**](https://wjz-p.github.io/Bitlody/zh-tw/) · [**下載**](#下載) · [使用手冊](docs/USER_GUIDE.zh-TW.md)

[简体中文](README.md) · 繁體中文 · [English](README.en.md) · [日本語](README.ja.md)

</div>

![編曲與鋼琴捲軸](site/img/roll-hant.webp)

## 下載

[**下載正式版 v0.2.1**](https://github.com/WJZ-P/Bitlody/releases/tag/v0.2.1) · 新增跨音軌編輯音符、錄音合併與局部變速、單旋律辨識預覽、多個復原點、音色試聽和音軌凍結。下表是持續更新的 nightly 版本。

| 系統 | 檔案 |
|---|---|
| Windows 10 / 11（64 位元） | [安裝程式](https://github.com/WJZ-P/Bitlody/releases/download/nightly/Bitlody-windows-x64-setup.exe) · [免安裝壓縮檔](https://github.com/WJZ-P/Bitlody/releases/download/nightly/Bitlody-windows-x64.zip) |
| macOS 12 以上（Apple 晶片） | [.dmg](https://github.com/WJZ-P/Bitlody/releases/download/nightly/Bitlody-macos-arm64.dmg) |

每次合入 `main` 都會自動編譯、測試和打包，連結始終指向最新的一次。

安裝檔還沒有簽章，第一次開啟會被系統擋一下：

- **Windows**：在「Windows 已保護您的電腦」裡點「其他資訊」，再點「仍要執行」。
- **macOS**：開啟一次之後，到「系統設定 → 隱私權與安全性」裡點「強制打開」。

介面有繁體中文、簡體中文和英文，第一次啟動時跟隨系統語言。

## 能做什麼

| 混音台 | 步進格 |
|---|---|
| ![混音台](site/img/mixer-hant.webp) | ![步進格](site/img/steps-hant.webp) |

- **寫**：編曲、鋼琴捲軸、步進格、自動化、彎音、連結片段。
- **響**：7 件內建樂器（晶片、FM、複音合成器、鼓機、取樣器、SoundFont、撥弦），等化、壓縮、殘響、延遲、失真等效果器，還有琶音、和弦、音階。不裝外掛也能做完一首歌。
- **接**：VST3 外掛，macOS 上還有 Audio Unit。掃描在獨立的程序裡，外掛當機不會帶走專案。
- **彈**：MIDI 鍵盤插上就能用，旋鈕和推桿可以綁到任何參數；沒有鍵盤就用電腦鍵盤。
- **錄與匯出**：錄音，匯出 WAV / FLAC / OGG，混音或分軌，附響度與峰值報告。
- **一首歌一個檔案**：`.bitlody` 裡裝著樂譜、混音、外掛狀態和錄音，備份或傳給別人只要帶上它。它是標準 ZIP，[格式公開](docs/SONG_FORMAT.md)。
- **輕**：每個控制項都有停留和按下的動畫，畫面不動時不占顯示卡。

## 和 AI 一起做音樂

介面裡能做的每件事，AI 都能透過同一套指令做到。它能讀懂整首歌，寫音符、換音色、畫自動化、調混音，再用響度和頻段數據檢查自己寫的東西。

**在軟體裡說。** 選取一段音樂，在右側的 AI 面板裡直接講你想要什麼。

**從你常用的 AI 工具裡說。** 支援 Claude Code、Claude Desktop、Codex、Gemini CLI、Cursor 和 VS Code：

```bash
bitlody-cli setup claude --write
```

把 `claude` 換成 `claude-desktop`、`codex`、`gemini`、`cursor` 或 `vscode` 即可，也可以在「設定 → AI」裡複製連線指令。

**自己寫腳本。** `bitlody-cli call track_add --name Bass`，或者存取本機的 HTTP / MCP 介面。`bitlody-cli list` 列出全部指令。

放心讓它動手：

- 一輪對話只需復原一步；也可以只撤掉它的修改，保留你後來的工作。
- 拿不準的改動先給**提案**：看預覽，聽前後對比，再決定要不要。
- 鎖定的音軌它碰不了。
- 連線只開在本機，並且需要權杖，不用時可以關掉。

## 第一次開啟

1. 在歡迎頁選好主題和語言，確認聲音裝置能響。Windows 上推薦 ASIO，沒有專用驅動程式就用 WASAPI。
2. 按 `T` 加一條音軌，或者從左邊的瀏覽器拖一件樂器到編曲區。
3. 在音軌上按兩下新增片段，再按兩下片段開啟鋼琴捲軸，畫幾個音符，按空白鍵聽。
4. `Ctrl+K` 開啟指令面板，什麼功能都能搜尋；`F1` 查看全部快速鍵。

## 從原始碼編譯

<details>
<summary><b>Windows</b></summary>

需要 [Visual Studio](https://visualstudio.microsoft.com/)（勾選「使用 C++ 的桌面開發」，內含 CMake 和 Ninja）和 Git。第一次設定會自動下載 JUCE。在 Developer PowerShell 裡執行：

```powershell
cmake --preset windows-ninja
cmake --build --preset windows-ninja
.\build\windows-ninja\Bitlody_artefacts\RelWithDebInfo\Bitlody.exe
```

想在 Visual Studio 裡開啟專案，就把 `windows-ninja` 換成 `windows`（VS 2022）或 `windows-vs2026`。

打包用 `cmake --build --preset windows-ninja --target package`；安裝程式需要 [NSIS](https://nsis.sourceforge.io/)。

</details>

<details>
<summary><b>macOS</b></summary>

需要 Xcode 命令列工具、CMake 3.24 以上和 Ninja。

```bash
cmake --preset macos
cmake --build --preset macos
open build/macos/Bitlody_artefacts/RelWithDebInfo/Bitlody.app
```

</details>

開發約定、測試和發布方式見[簡體版說明](README.md#参与开发)。

## 第三方元件

[JUCE](https://juce.com) · [nlohmann/json](https://github.com/nlohmann/json) · [cpp-httplib](https://github.com/yhirose/cpp-httplib) · [Signalsmith Stretch](https://github.com/Signalsmith-Audio/signalsmith-stretch) · [TinySoundFont](https://github.com/schellingb/TinySoundFont) · [Catch2](https://github.com/catchorg/Catch2) · [Phosphor Icons](https://phosphoricons.com) · [Resource Han Rounded](https://github.com/CyanoHao/Resource-Han-Rounded)

各自的授權條款見[第三方元件說明](third_party/README.md)。

## 授權條款

Bitlody 是自由軟體，採用 [GNU AGPLv3](LICENSE)：可以免費使用、修改和散布；散布修改版，或把它放在網路上供人使用時，要以同樣的授權條款公開原始碼。

**你用 Bitlody 做的音樂完全屬於你**，不受這個授權條款約束，可以商用。

© 2026 WJZ-P
