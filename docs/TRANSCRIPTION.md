# 把一段录音写到新 MIDI 轨

在音频编辑器里拖选一段波形，右键打开「选区扒谱」，选「单旋律（无需模型）」。不划选区时，右键的「片段扒谱」处理当前片段。点一行候选音符，调整音高、力度或移除它。取消会保留原工程。点「写入新 MIDI 轨」才会创建带 FM 音源的乐器轨，一次撤销即可移除。

原音频轨的静音、独奏和效果器设置保持原样。试听时可独奏新轨，避免重复听到原音频。单旋律检测适合一次只响一个音的素材。人声滑音、叠唱、和弦、重混响和强泛音都可能产生错音，请先核对预览。

## CLI 和 MCP

先打开 Bitlody 和测试工程，用 `song_read` 确定一个音频片段。下面以 `c45` 为例。执行每一步时，把示例里的 `tr-…` 换成上一步返回的实际编号。MCP 用 `command_run` 调用同名高级命令，参数放进 `params`，逐个执行。

```sh
bitlody-cli call transcribe --op inspect --clip c45 --start_s 0.5 --end_s 2.5 --channel mid
bitlody-cli call transcribe --op run --clip c45 --start_s 0.5 --end_s 2.5 --models none
bitlody-cli call transcribe --op read --result_id tr-… --frame_cursor 50 --sample_start 8000 --sample_count 64
bitlody-cli call transcribe --op revise --result_id tr-… --changes '[{"id":1,"velocity":82}]'
bitlody-cli call transcription_apply --result_id tr-…
```

- `clip` 取工程的干声，沿用试听的渲染路径，包含裁剪、反向、偏移、拉伸、移调、增益与淡化。排除其他片段、轨道效果、发送和母带。可用绝对拍数 `from`、`to` 指定半开区间，或用 `bars` 指定小节。以秒为单位时，`start_s`、`end_s` 从此片段开头算。
- `file` 可替代 `clip`，用 `--file=/绝对路径/录音.wav`，秒数从原文件开头算。`at` 是写入位置的绝对拍数，默认 0。不导入原文件。单次最长 300 秒，外部文件最多 1440 万个源采样帧。
- `channel` 可选 `left`、`right`、`mid`（默认，左右均值）、`side`（左右半差）。`inspect` 提供能量、频谱峰、基频候选、起音和速度估计。每帧 10 毫秒，`frame_cursor` 从 0 起。设置 `sample_start` 才会返回选定声道的 16 kHz PCM 浮点数，每次至多 1024 点。
- `run` 附加逐音候选。结果的起止秒数从所选范围起点计算，`from`、`to` 为工程绝对拍数。换算时分别通过工程速度图计算起点和终点。默认不量化。单旋律的力度根据能量估计。频谱峰突出程度或模型起音峰值没有校准成正确率，`confidence` 留空，不影响 MIDI 触发概率。
- `read` 用 `cursor` 和 `limit` 翻页，默认 64 条，最多 256 条。`revise` 接收 `changes` 数组。有 `id` 时可以改 `pitch`、`velocity`、`start_s`、`end_s`，也可以用 `remove=true` 删除。省略 `id` 并给出音高和起止秒数即可插入。每次修订产生新的 `result_id`，可用 `parent_id` 回查原候选。不能把事件移出选区。
- 结果只保存在本次会话中，保留至多 12 份、约 48 MiB，30 分钟后失效，切换工程时清空。提交前会检查片段播放设置、媒体路径、字节数、修改时间、拍号与速度图。若源文件被替换但大小和修改时间都未变，需主动重新分析。修改无关轨道音量不影响结果。重试同一 `result_id` 时，如结果轨与片段仍存在，会返回原编号。
- 任务可通过 `activity_list`、`activity_result`、`activity_cancel` 查询、取回和取消。写入后可使用已有 `midi_export`，指定新轨，并按需关掉摇摆。

## 可选的本地钢琴模型

默认只做单旋律预览，`models=none` 不需要安装运行时或提供模型。`target=melody` 使用 DSP，`target=piano` 默认使用可选模型。当前只支持 CPU。切换为 `auto` 会尝试已登记的钢琴模型，缺失时返回 `model_info`，保留单旋律候选。指定 `piano.kong.fp32` 时只允许该模型，缺失、损坏或运行时不可用都会明确报错。检查模型和写入工程是独立操作。

1. 先运行 `bitlody-cli call transcription_model`。程序只查已登记的路径、`BITLODY_MODEL_DIR` 指向的目录或设置目录下的 `Models`，不扫描整盘。未登记时只识别 `bytedance_fp32.onnx` 文件名和大小，需确认授权后再校验并登记。
2. [该 ONNX 导出的来源](https://huggingface.co/felixliao617/piano-transcription-onnx/tree/30f5e4a605cbd6ad01fd43df3dac7b61fba7488c)与[第 3 节张量说明](TRANSCRIPTION_PLAN.md#31-钢琴kong-高分辨率模型的这一个-onnx-导出)对应。大小 154,214,207 字节。权重授权仍需自行核对，程序不下载、不复制、不分发权重。如有已获准的本地文件，将 `BITLODY_MODEL_PYTHON` 设为已安装 NumPy、ONNX Runtime 的可信独立 Python 可执行文件绝对路径，在同一环境启动 Bitlody。仅此模型路径需要这些依赖。
3. 经用户确认可用后，运行 `bitlody-cli call transcription_import --file=/绝对路径/bytedance_fp32.onnx --approved true`。独立进程按固定 SHA-256 校验内容，使用 CPU 运行静音自检，检查输入名、七个输出、类型、形状和有限值。通过后才登记引用。每次运行重新校验，不读取外置权重。
4. 运行 `bitlody-cli call transcribe --op plan --clip c45 --models piano.kong.fp32`，按返回的 `plan_id` 执行 `bitlody-cli call transcribe --op run --plan_id plan-…`。程序把本次选区的 16 kHz 单声道传给本机进程，10 秒窗推进 5 秒，先拼帧再解码起音、松键、力度和 CC64。选区结束时释放踏板，写回时可设置 `pedal=false` 排除 CC64。临时音频与进程结果随任务清除。

## 本次独立评测

2026-12-27 在 macOS 27.2、Apple M4 Pro、48 GiB 内存、20 核 GPU、剩余约 75 GiB 磁盘上离线测量。仅用 CPU，Python 3.9.6 隔离环境未发现 NumPy、ONNX Runtime、PyTorch、Transkun，也没有获准用于本次测试的权重或真实录音。未安装上述依赖，未检查外网下载能力，下载量为零。

先在仓库外生成五段各 20 秒和一段 180 秒的合成测试信号。采样率 8 kHz，每秒重复独立探针，正弦叠加 12% 二次谐波和指数衰减。先跑单声部过零周期估计，再用相同输入测本版原生 DSP。按 MIDI 音高一对一匹配，起音容差 50 毫秒，结束容差取 50 毫秒和标注音长 20% 的较大值。表中的 F1 均为 0 到 1，结束列要求起止都满足。RTF 为分析耗时与音频时长之比，预热后取三次中位数。峰值内存是原生探针进程的最大驻留内存，不含完整工作站和解码。

| 探针 | 真值数 | 原生候选 | 过零起音 / 起止 F1 | 原生起音 / 起止 F1 | 原生冷 / 热 RTF | 峰值 MiB |
| --- | ---: | ---: | --- | --- | --- | ---: |
| 单音，440 Hz，持续 700 ms | 20 | 20 | 1 / 1 | 1 / 1 | 0.00108 / 0.00110 | 5.80 |
| 叠加较晚进入的干扰音 | 40 | 60 | 0.8 / 0.4 | 0.8 / 0.4 | 0.00116 / 0.00124 | 7.66 |
| 两个同强度同时起音 | 40 | 20 | 0.25 / 0 | 0.667 / 0.667 | 0.00124 / 0.00120 | 9.17 |
| 强低音与弱高音 | 40 | 20 | 0.667 / 0.667 | 0.667 / 0.667 | 0.00162 / 0.00113 | 8.58 |
| 同音无间隔重击 | 40 | 40 | 0.667 / 0 | 1 / 1 | 0.00161 / 0.00124 | 6.13 |
| 180 秒重复单音 | 180 | 180 | 1 / 1 | 1 / 1 | 0.00129 / 0.00132 | 31.98 |

这些数字只描述合成信号。叠音和强弱悬殊场景中，单旋律检测会丢声部。没有真实钢琴、人声、踏板、力度和人工修订时间的真值。Kong 和 Transkun 的实权重转录、分离器对照、GPU、长曲内存与听感均未测。模型适配器的分窗、拼接、踏板、重击与跨窗持续音用合成张量验证，可运行 `python3 -I -B tests/transcription/worker_tests.py`。分离、人声分轨、联网安装和多声部自动配器仍在[专项计划](TRANSCRIPTION_PLAN.md)中。
