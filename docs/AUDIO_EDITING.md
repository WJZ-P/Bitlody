# 音频剪辑

[English below](#audio-editing)

## 拼接录音

在编曲区框选同一条音频轨上的片段，按 `Ctrl+J`（Mac 上用 `⌘J`）。Bitlody 按时间顺序合并片段，在相接处做约 8 毫秒的等功率交叉淡化。按空格试听，按 `Ctrl+Z` 可一次恢复所有原片段、位置、增益和淡化。

- **需要卡准原时间**时，右键选“合并并保留原时长”。交叉淡化会把后一段往前移，结果缩短重叠的时长。两段之间有空白时，后一段仍从原位置开始。
- **想保留两个片段**时，选中相接的两段，右键选“交叉淡化并保留切点”，再选 5、20、50、100 或 250 毫秒。新切点在重叠区中央。交叉淡化替换接缝处原有的淡化，两端的淡化保留。重叠最长为较短片段的一半，且要给外侧淡化留出空间。
- 合并会在工程中增加一个 32 位浮点 WAV 文件，原录音保留。新文件包含片段本身的处理，轨道效果器和混音台仍可实时调整。运行期间如果工程又被修改，请重新选择片段后再试。合并只能在打开的工程中执行。

## 循环与局部变速

拖动编曲区片段右边缘的下半部来循环，拖动第一条循环分界线调整周期。右键“循环音频”可关掉循环。循环沿用同一份录音。

双击音频片段打开编辑器。在目标位置点时间尺，再右键点击波形上要移动的声音，选“时间锚点（变速）→ 将此处移至播放头”。也可对齐到最近网格线。用“固定此处”保护邻近的拍点。“重置时间锚点”可恢复原速。这个操作像磁带变速一样会改变音高。循环中的所有轮次共用一套锚点。

## 命令示例 / CLI examples

使用 `song_read` 查询片段 ID。以下命令可独立使用。锚点中的 `source` 和 `at` 分别为原始位置和目标位置，都从片段内容起点算起，单位为四分音符。最多 1024 个点，两列都必须递增，局部速度限于原速的 1/8 到 8 倍。起点和终点自动固定。

Each example stands alone. Replace the example IDs with those returned by `song_read`.

```sh
bitlody-cli call --json song_read '{"include":["clips"]}'
bitlody-cli call audio_join '{"clip":["c4","c5"],"crossfade_ms":20,"keep_cut":true}'
bitlody-cli call clip_loop '{"clip":"c4","length":"1 bar","end":"5:1"}'
bitlody-cli call clip_warp '{"clip":"c4","anchors":[{"source":0.5,"at":0.75},{"source":1,"at":1}]}'
bitlody-cli call clip_warp '{"clip":"c4","anchors":[]}'
```

# Audio editing

Select audio clips on one track in the arrangement. Press `Ctrl+J` (`⌘J` on Mac) to join them in time order, with about 8 ms of equal-power overlap at each touching boundary. Press Space to listen. Undo restores the original clips, positions, gains and fades in one step.

- An overlap moves the next take earlier and shortens the result. After a gap the next take starts at its original position. Right-click and choose **Join without overlap** to keep the original timing.
- For two touching takes, choose **Crossfade and keep the cut** and pick a duration from 5 to 250 ms. The cut sits halfway through the overlap. The crossfade replaces the inside fades. The outside fades stay intact and the overlap is limited to half the shorter take or less.
- Joining writes a new 32-bit float WAV to the open project and preserves the source recordings. Clip processing is included. Track effects and mixing remain live. If the song changes during the render, select the clips again and retry.

Drag the lower-right edge of an audio clip to repeat it. Drag the first loop boundary to change the period. Toggle **Loop audio** in the context menu to stop repeating.

Double-click a recording, click the ruler at the desired beat and right-click the transient in the waveform. Under **Time anchors (tape speed)**, move it to the playhead or to the nearest grid line. Pin neighbouring beats to hold them still. Tape speed changes pitch. Each loop pass follows the same anchors.

For `clip_warp`, supply up to 1024 anchors in increasing order on both axes. Each maps an original `source` position to a playback position `at`, measured in quarter notes from the content origin. The endpoints stay fixed. The local speed must be between 1/8 and 8 times the original. Sending an empty list clears all anchors.
