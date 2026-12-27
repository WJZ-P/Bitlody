<div align="center">

<img src="assets/icon/icon-1024.png" width="112" height="112" alt="">

# Bitlody

**AIと一緒に手を動かせる作曲ソフト**

前半を書いたら、続きはAIに。変更された場所は目で見て、耳で確かめて、いつでも元に戻せます。

[![build](https://github.com/WJZ-P/Bitlody/actions/workflows/build.yml/badge.svg?branch=main)](https://github.com/WJZ-P/Bitlody/actions/workflows/build.yml)
[![nightly](https://img.shields.io/badge/nightly-Windows%20%7C%20macOS-ffb36b?labelColor=333f48)](https://github.com/WJZ-P/Bitlody/releases/tag/nightly)
![C++20](https://img.shields.io/badge/C%2B%2B20-JUCE%209-9da5eb?labelColor=333f48)
[![AGPLv3](https://img.shields.io/badge/license-AGPLv3-8fcf9f?labelColor=333f48)](LICENSE)

[**ウェブページ**](https://wjz-p.github.io/Bitlody/ja/) · [**ダウンロード**](#ダウンロード) · [ユーザーガイド（英語）](docs/USER_GUIDE.en.md)

[简体中文](README.md) · [繁體中文](README.zh-TW.md) · [English](README.en.md) · 日本語

</div>

![アレンジとピアノロール](site/img/roll-en.webp)

## ダウンロード

[**正式版 v0.2.0 をダウンロード**](https://github.com/WJZ-P/Bitlody/releases/tag/v0.2.0) · 複数トラックのノート編集、録音の結合と部分的な速度調整、単旋律の採譜プレビュー、複数の復元ポイント、音色の試聴、トラックのフリーズに対応しました。下の表は最新のナイトリービルドです。

| システム | ファイル |
|---|---|
| Windows 10 / 11（64ビット） | [インストーラー](https://github.com/WJZ-P/Bitlody/releases/download/nightly/Bitlody-windows-x64-setup.exe) · [インストール不要の.zip](https://github.com/WJZ-P/Bitlody/releases/download/nightly/Bitlody-windows-x64.zip) |
| macOS 12以降（Appleシリコン） | [.dmg](https://github.com/WJZ-P/Bitlody/releases/download/nightly/Bitlody-macos-arm64.dmg) |

`main`が更新されるたびに自動でビルド、テスト、パッケージ化されます。リンクは常に最新のビルドを指します。

まだ署名されていないため、最初の起動はシステムに止められます。

- **Windows**：「WindowsによってPCが保護されました」で「詳細情報」→「実行」を選びます。
- **macOS**：一度開いたあと、「システム設定 → プライバシーとセキュリティ」で「このまま開く」を選びます。

表示言語は英語、簡体字中国語、繁体字中国語です。初回起動時はシステムの言語に合わせます。

## できること

| ミキサー | ステップグリッド |
|---|---|
| ![ミキサー](site/img/mixer-en.webp) | ![ステップグリッド](site/img/steps-en.webp) |

- **書く**：アレンジ、ピアノロール、ステップグリッド、オートメーション、ピッチベンド、リンクしたクリップ。
- **鳴らす**：7つの内蔵音源（チップ、FM、ポリシンセ、ドラムマシン、サンプラー、SoundFont、撥弦）と、EQ、コンプレッサー、リバーブ、ディレイ、サチュレーションなどのエフェクト。アルペジオ、コード、スケールも。プラグインなしで一曲仕上がります。
- **広げる**：VST3プラグイン、macOSではAudio Unitも。スキャンは別プロセスなので、プラグインが落ちても曲は無事です。
- **弾く**：MIDIキーボードはつなぐだけ。ノブやフェーダーはどのパラメーターにも割り当てられます。パソコンのキーボードでも弾けます。
- **録音と書き出し**：WAV / FLAC / OGG、ミックスまたはトラック別。ラウドネスとピークのレポート付き。
- **一曲が一つのファイル**：`.bitlody`には音符、ミックス、プラグインの状態、録音がすべて入っています。バックアップも受け渡しもこれだけで済みます。中身は標準的なZIPで、[形式は公開](docs/SONG_FORMAT.md#bitlody-song-files-bitlody)しています。
- **軽い**：どの部品も動きで応えますが、画面が止まっている間、グラフィックスカードは休みます。

## AIと音楽を作る

画面でできることは、AIも同じコマンドで行えます。曲全体を読み、音符を書き、音色を選び、オートメーションを描き、ミックスし、ラウドネスと周波数の測定で自分の仕事を確かめます。

**アプリの中で頼む。** フレーズを選び、右側のAIパネルでしてほしいことを伝えます。

**使い慣れたAIツールから頼む。** Claude Code、Claude Desktop、Codex、Gemini CLI、Cursor、VS Codeに対応しています。

```bash
bitlody-cli setup claude --write
```

`claude`の代わりに`claude-desktop`、`codex`、`gemini`、`cursor`、`vscode`も使えます。「設定 → AI」からコマンドをコピーすることもできます。

**スクリプトを書く。** `bitlody-cli call track_add --name Bass`、またはローカルのHTTP / MCPインターフェース。`bitlody-cli list`で全コマンドを表示します。

安心して任せられます。

- 一回の依頼は一度で元に戻せます。AIの変更だけを取り消し、その後の自分の作業を残すこともできます。
- 迷う変更はまず**提案**として届きます。プレビューを見て、前後を聴き比べてから決められます。
- ロックしたトラックには触れません。
- 接続できるのはこのコンピューターの中だけで、トークンが必要です。使わないときは切れます。

## はじめの一歩

1. ようこそ画面でテーマと言語を選び、音が出ることを確かめます。WindowsではASIOがおすすめです。専用ドライバーがなければWASAPIを使います。
2. `T`でトラックを追加するか、左のブラウザーから音源をアレンジへドラッグします。
3. トラックをダブルクリックしてクリップを作り、クリップをダブルクリックしてピアノロールを開き、音符を描いてスペースキーで再生します。
4. `Ctrl+K`でコマンドパレットが開き、何でも検索できます。`F1`でショートカット一覧を表示します。

## ソースからビルド

<details>
<summary><b>Windows</b></summary>

[Visual Studio](https://visualstudio.microsoft.com/)（「C++によるデスクトップ開発」を選択。CMakeとNinjaを含みます）とGitが必要です。JUCEは最初の構成時に自動でダウンロードされます。Developer PowerShellで実行します。

```powershell
cmake --preset windows-ninja
cmake --build --preset windows-ninja
.\build\windows-ninja\Bitlody_artefacts\RelWithDebInfo\Bitlody.exe
```

Visual Studioで開く場合は、`windows-ninja`の代わりに`windows`（VS 2022）または`windows-vs2026`を使います。

パッケージ化は`cmake --build --preset windows-ninja --target package`。インストーラーには[NSIS](https://nsis.sourceforge.io/)が必要です。

</details>

<details>
<summary><b>macOS</b></summary>

Xcodeのコマンドラインツール、CMake 3.24以降、Ninjaが必要です。

```bash
cmake --preset macos
cmake --build --preset macos
open build/macos/Bitlody_artefacts/RelWithDebInfo/Bitlody.app
```

</details>

開発の進め方は[英語版](README.en.md#contributing)をご覧ください。

## サードパーティー

[JUCE](https://juce.com) · [nlohmann/json](https://github.com/nlohmann/json) · [cpp-httplib](https://github.com/yhirose/cpp-httplib) · [Signalsmith Stretch](https://github.com/Signalsmith-Audio/signalsmith-stretch) · [TinySoundFont](https://github.com/schellingb/TinySoundFont) · [Catch2](https://github.com/catchorg/Catch2) · [Phosphor Icons](https://phosphoricons.com) · [Resource Han Rounded](https://github.com/CyanoHao/Resource-Han-Rounded)

ライセンスは[third_party/README.md](third_party/README.md)にまとめています。

## ライセンス

Bitlodyは[GNU AGPLv3](LICENSE)のフリーソフトウェアです。無料で使用、改変、配布できます。改変版を配布する場合や、ネットワーク越しに使ってもらう場合は、同じライセンスでソースコードを公開してください。

**Bitlodyで作った音楽はすべてあなたのものです。** このライセンスは適用されず、商用利用もできます。

© 2026 WJZ-P
