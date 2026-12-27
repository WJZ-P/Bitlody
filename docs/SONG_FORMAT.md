# Bitlody 工程文件（.bitlody）

[English below](#bitlody-song-files-bitlody)

一首歌就是一个文件：曲谱、混音、插件状态和录音都在里面，复制、备份、发给别人都只要带上它。

它是标准的 ZIP 压缩包（超过 4 GB 时用 ZIP64）。把后缀改成 `.zip`，或者直接 `unzip 歌名.bitlody`，就能看到：

| 名字 | 内容 |
|---|---|
| `mimetype` | 固定为 `application/x-bitlody-song`，不压缩，放在最前面，别的程序看文件开头就能认出来 |
| `info.json` | 摘要：歌名、作者、速度、调、长度、轨道数、保存时间、软件版本。列表只需要读它 |
| `song.json` | 整首歌，见下文 |
| `media/…` | 录音和采样，原样存放，不压缩 |

`info.json` 里的 `container` 是格式版本，现在是 1。版本比软件认识的更新时，软件会提示升级，不会硬读。读取时忽略不认识的条目，以后可以放心地往里加东西。

## song.json

UTF-8、带缩进的 JSON，方便人和 AI 直接阅读，也方便比较两个版本。时间单位是 tick，一拍 960（`ticksPerBeat`）；音符写成 `[开始, 长度, 音高, 力度]`，开始位置从片段起点算。主要字段：

- `tempo`、`meters`、`key`、`swing`、`loop`、`markers`：速度、拍号、调、摇摆、循环和标记
- `media`：用到的音频，`file` 是 `media/` 里的文件名
- 乐器轨道可有 `frozenMedia`，指向推子前的冻结录音。原始 MIDI、设备和自动化保留。没有该字段时按原方式实时播放。打开工程时如果找不到冻结录音，自动恢复实时轨。旁路打开的状态只在当前会话有效。
- 音频片段也可设置 `loop`、`loopLength` 和内容偏移 `offset`，单位为 tick。`audio.offset` 表示内容起点在录音中的秒数。可选的 `audio.warp` 由 `[播放位置, 原位置]` 数对组成，两个位置都从内容起点算起，单位为 tick。起点 `[0,0]` 隐含，终点固定，两个坐标都严格递增。
- `tracks`：轨道，各有 `devices`（设备和参数，插件状态也在里面）、`clips`（片段）、`sends` 和自动化

读写都在 `src/core/ProjectJson.cpp`，有往返测试。

## 保存时发生什么

- **小工程**：先在旁边写好完整的新文件，再一次性替换旧文件。
- **音频超过 48 MB 的工程**：已有的录音留在原处，只把新增的录音、`song.json` 和新的目录追加到文件末尾，所以保存很快。没用的旧内容超过四分之一时，会自动整理一次。
- **保存中途断电或崩溃**：两种方式下，上一次保存的内容都完好。追加到一半的文件，打开时会自动退回到上一次完整的状态。
- **打开期间**：音频解到设置文件夹旁的临时目录里使用，关闭歌曲时删除。

SoundFont（.sf2）和插件本身不放进工程，只记录它们在哪里：它们通常很大，而且多半不允许随歌分发。

## 旧工程

早期开发版的工程是一个 JSON 文件加旁边的 `Media` 文件夹。照样能打开，下次保存就变成新格式；原来的 `Media` 文件夹不会被动到，确认没问题后可以自己删掉。

---

# Bitlody song files (.bitlody)

A song is one file. The notes, the mix, the state of plug-ins and all recordings are inside, so copying, backing up or sending a song means copying this file.

It is an ordinary ZIP archive (ZIP64 beyond 4 GB). Rename it to `.zip`, or run `unzip Song.bitlody`, to see:

| Name | Content |
|---|---|
| `mimetype` | Always `application/x-bitlody-song`, not compressed and first, so that programs recognise the file by its start |
| `info.json` | Summary: name, author, tempo, key, length, number of tracks, time of saving, version of the program |
| `song.json` | The song |
| `media/…` | Recordings and samples as they are, not compressed |

`container` in `info.json` is the version of the format, now 1. A program that only knows older versions must not try to read a newer one. Entries with unknown names are to be ignored.

`song.json` is indented UTF-8 JSON. Times are in ticks, 960 to a beat (`ticksPerBeat`). Notes are `[start, length, pitch, velocity]`, counted from the start of the clip. `media[].file` is a name inside `media/`.

An instrument track may have a `frozenMedia` id referring to its pre-fader recording. Original MIDI, devices and automation remain in the track. If the recording is missing on open, playback falls back to the original instrument. Safe opening is session-only.

Audio clips support `loop`, `loopLength` and content `offset` in ticks. The file position of the content origin is `audio.offset` in seconds. Optional `audio.warp` entries are `[playback tick, source tick]` relative to that origin. Both coordinates increase strictly. The origin `[0,0]` is implicit and the last entry fixes the end of the map.

Small songs are written completely and then replace the old file. Songs with more than 48 MB of audio keep their recordings in place: new recordings, `song.json` and a new directory are added at the end, and the file is tidied up once more than a quarter of it is no longer needed. If saving is interrupted, the state of the previous save is still complete and is what opens next time.

SoundFonts and plug-ins are not part of the file; only their location is stored.
