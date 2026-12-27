<div align="center">

<img src="assets/icon/icon-1024.png" width="112" height="112" alt="">

# Bitlody

**A music studio you share with an AI**

Write the first half and let it answer with the second. You can see, hear and undo everything it changes.

[![build](https://github.com/WJZ-P/Bitlody/actions/workflows/build.yml/badge.svg?branch=main)](https://github.com/WJZ-P/Bitlody/actions/workflows/build.yml)
[![nightly](https://img.shields.io/badge/nightly-Windows%20%7C%20macOS-ffb36b?labelColor=333f48)](https://github.com/WJZ-P/Bitlody/releases/tag/nightly)
![C++20](https://img.shields.io/badge/C%2B%2B20-JUCE%209-9da5eb?labelColor=333f48)
[![AGPLv3](https://img.shields.io/badge/license-AGPLv3-8fcf9f?labelColor=333f48)](LICENSE)

[**Web page**](https://wjz-p.github.io/Bitlody/en/) · [**Download**](#download) · [User guide](docs/USER_GUIDE.en.md)

[简体中文](README.md) · [繁體中文](README.zh-TW.md) · English · [日本語](README.ja.md)

</div>

![Arrangement and piano roll](site/img/roll-en.webp)

## Download

[**Download v0.2.0**](https://github.com/WJZ-P/Bitlody/releases/tag/v0.2.0) for multi-track note editing, [audio joins and time anchors](docs/AUDIO_EDITING.md#audio-editing), melody transcription previews, recovery points, instrument previews and track freezing. The table below links to the latest nightly builds.

| System | File |
|---|---|
| Windows 10 / 11 (64-bit) | [Installer](https://github.com/WJZ-P/Bitlody/releases/download/nightly/Bitlody-windows-x64-setup.exe) · [Portable .zip](https://github.com/WJZ-P/Bitlody/releases/download/nightly/Bitlody-windows-x64.zip) |
| macOS 12 or later (Apple silicon) | [.dmg](https://github.com/WJZ-P/Bitlody/releases/download/nightly/Bitlody-macos-arm64.dmg) |

Every change to `main` is built, tested and packaged automatically. These links always lead to the newest build.

The packages are not signed yet, so the system stops the first start:

- **Windows**: in “Windows protected your PC”, choose “More info”, then “Run anyway”.
- **macOS**: try to open it once, then choose “Open Anyway” in System Settings → Privacy & Security.

The app speaks English, Simplified Chinese and Traditional Chinese, and follows your system the first time it starts.

## What it does

| Mixer | Step grid |
|---|---|
| ![Mixer](site/img/mixer-en.webp) | ![Step grid](site/img/steps-en.webp) |

- **Write**: arrangement, piano roll, step grid, automation, pitch bends, linked clips.
- **Sound**: seven built-in instruments (chip, FM and poly synths, drum machine, sampler, SoundFont player, plucked strings), effects such as EQ, compressor, reverb, delay and saturation, plus arpeggios, chords and scales. You can finish a song without a single plug-in.
- **Extend**: VST3 plug-ins, and Audio Units on macOS. Scanning runs in its own process, so a crashing plug-in does not take your song with it.
- **Play**: plug in a MIDI keyboard and go. Knobs and faders can control any parameter, and the computer keyboard plays notes too.
- **Record and export**: WAV, FLAC or OGG, as a mix or as stems, with a loudness and peak report.
- **One song, one file**: a `.bitlody` file holds the notes, the mix, the state of plug-ins and the recordings, so it is all you need to back up or send. It is an ordinary ZIP archive in an [open format](docs/SONG_FORMAT.md#bitlody-song-files-bitlody).
- **Light**: every control reacts when you point at it and press it. When nothing moves, the graphics card rests.

## Making music with an AI

Whatever you can do in the window, an AI can do through the same commands. It reads the whole song, writes notes, picks sounds, draws automation and mixes, then checks its own work with loudness and spectrum measurements.

**Ask inside the app.** Select a passage and say what you want in the AI panel on the right.

**Ask from the AI tool you already use.** Claude Code, Claude Desktop, Codex, Gemini CLI, Cursor and VS Code are supported:

```bash
bitlody-cli setup claude --write
```

Replace `claude` with `claude-desktop`, `codex`, `gemini`, `cursor` or `vscode`, or copy the command from Settings → AI.

**Write a script.** `bitlody-cli call track_add --name Bass`, or use the local HTTP / MCP interface. `bitlody-cli list` shows every command.

You stay in charge:

- One request is one undo step. You can also take back only the AI's changes and keep what you did afterwards.
- Changes it is unsure about arrive as **proposals**: look at the preview, compare before and after, then decide.
- It cannot touch locked tracks.
- The interface only listens on your computer and asks for a token. You can switch it off.

## First steps

1. Choose a theme and a language on the welcome page and check that you hear something. On Windows, ASIO works best; without a dedicated driver use WASAPI.
2. Press `T` to add a track, or drag an instrument from the browser on the left into the arrangement.
3. Double-click the track to create a clip, double-click the clip to open the piano roll, draw some notes and press space.
4. `Ctrl+K` opens the command palette, where you can search for everything; `F1` lists all shortcuts.

## Building from source

<details>
<summary><b>Windows</b></summary>

You need [Visual Studio](https://visualstudio.microsoft.com/) with “Desktop development with C++” (it brings CMake and Ninja) and Git. JUCE is downloaded the first time you configure. In a Developer PowerShell:

```powershell
cmake --preset windows-ninja
cmake --build --preset windows-ninja
.\build\windows-ninja\Bitlody_artefacts\RelWithDebInfo\Bitlody.exe
```

To work in Visual Studio, use `windows` (VS 2022) or `windows-vs2026` instead of `windows-ninja`.

Package with `cmake --build --preset windows-ninja --target package`; the installer needs [NSIS](https://nsis.sourceforge.io/).

</details>

<details>
<summary><b>macOS</b></summary>

You need the Xcode command line tools, CMake 3.24 or later and Ninja.

```bash
cmake --preset macos
cmake --build --preset macos
open build/macos/Bitlody_artefacts/RelWithDebInfo/Bitlody.app
```

</details>

## Contributing

- Start with [the architecture and conventions](docs/ARCHITECTURE.md) (Chinese): layers, threads, style, notes for MSVC.
- Run the tests with `ctest --preset windows-ninja` (or `macos`). They need no sound card, window or graphics card.
- See the interface without opening a window: `ui_shot --view main --out main.png`. It accepts scripted input.
- The web page lives in `site/`: `python3 site/build.py` writes it to `build/site`, its text is in `site/text/`.
- To publish a version, push a tag that starts with `v`. The pipeline packages it and creates the release.

## Third-party components

[JUCE](https://juce.com) · [nlohmann/json](https://github.com/nlohmann/json) · [cpp-httplib](https://github.com/yhirose/cpp-httplib) · [Signalsmith Stretch](https://github.com/Signalsmith-Audio/signalsmith-stretch) · [TinySoundFont](https://github.com/schellingb/TinySoundFont) · [Catch2](https://github.com/catchorg/Catch2) · [Phosphor Icons](https://phosphoricons.com) · [Resource Han Rounded](https://github.com/CyanoHao/Resource-Han-Rounded)

Their licences are listed in [third_party/README.md](third_party/README.md).

## License

Bitlody is free software under the [GNU AGPLv3](LICENSE). You may use, change and share it for free. If you share a changed version, or let people use one over a network, publish its source code under the same licence.

**The music you make with Bitlody is entirely yours.** The licence does not apply to it, and you may sell it.

© 2026 WJZ-P
