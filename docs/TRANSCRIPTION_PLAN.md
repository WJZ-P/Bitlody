# Bitlody 本地扒谱：模型评估、按需导入与 CLI 设计

> 设计提案 · 2026-12-27 · 代码参照 `d7c0a01` · 面向接手开发、评测与发布的人
>
> **本文不是已发布命令的说明。** 目前能读写工程、渲染、分析和加载音色；还不能在 Bitlody 里直接调用音频分离、钢琴转录、人声转录或模型管理。本轮只做调研，不把实验脚本、模型或用户音乐放进仓库。

## 1. 先读这页

**目标是减少把一段录音整理成可编辑工程的时间。** 纯钢琴、钢琴伴唱、多人重唱和乐队混音需要的模型不同。先拆开测试每个环节，不用“能生成 MIDI”代替准确率，也不要一次安装所有模型。

| 需求 | 第一选择 | 对照或后续 | 怎么决定 |
| --- | --- | --- | --- |
| 独奏钢琴 → 音符、力度、踏板 | 沿用已在本机跑通的 Kong CRNN ONNX 作基线，跳过分离 | 优先试 Transkun V2 No Ext | 同一批录音，分别测按下、松键、力度、踏板、修改耗时。**尚无本项目的正面对测，不能宣称谁最好** |
| 钢琴 + 人声 → 伴奏与人声 | 先试一个 MDX 模型；保留两种估计方向供复核 | Kim MelBand RoFormer 作高质量组 | 比分离后的钢琴错音、弱音漏检、人声残留；不能只看人声 SDR |
| 人声 → 主旋律 | 分离后先做单声部，基频曲线和音符分段分开 | RMVPE 配分段 / GAME 直接提取歌声 MIDI | 比较滑音是否切碎、同音再发、尾音、八度跳错。重叠和声列候选，不承诺分人 |
| 单独一件非钢琴乐器 | Basic Pitch 预览 | 乐器专用模型 | 比召回与弯音；不作为自动配器工具 |
| 完整乐队 → 多轨 | 第二阶段以后再测，先分轨再逐轨识别 | 直接多轨的 dettato、YourMT3+ | 乐器归属、鼓点、人工修订时间；一首歌里能分出哪些轨取决于实际模型 |

**产品决定：权重不进 Git，不进安装包，不进歌曲文件。** 只维护适配器、参数定义、经审核的来源与校验信息。任务开始先检查本机；缺什么就给 AI 一份结构化清单。AI 在用户允许的范围内协助获取和导入，完成自检后再继续原请求。已有模型且用户离线时不需要访问外网。这个决定控制下载量和再分发范围，**不等于获得使用授权**。具体流程见第 5 节。

**交接顺序：** 公司电脑先完成第 8 节的独立评测，再决定哪个模型值得接入；开发先做“无模型也能测试”的工程取音、时间对齐、结果查看和撤销写回，再接第一条模型链。不要一开始就让安装程序依赖 Python、CUDA 或 PyTorch。

**推荐的首个实验：** 在 30 秒纯钢琴和 30 秒钢琴伴唱上各跑一次基线，先记下错误最多的 5 个时间点。公司机器只能装一个模型时，先选已获准的 Kong ONNX；若目标是验证分离与松键质量，则对同一段伴奏加测 Transkun。仅做钢琴时不必连带下载人声模型。若不能取得某个权重，记为“未测”，不要把缺失记成零分。

### 1.1 让 AI 自己选工具，而不是强制串联一排模型

上次真正调用的本地神经网络只有**两类、三个文件**。分离用了两种 MDX，钢琴识别用了一个 Kong ONNX。钢琴跑四路是用同一个模型看四种输入，不是四种模型。表中其余候选都没有参与当时的成品。没有额外使用人声转 MIDI、节拍、调性、和弦、分手或配器模型。

| 需要判断的问题 | 先给 AI 的证据或操作 | 何时才值得调用模型 |
| --- | --- | --- |
| 开头落在哪一拍，速度是否稳定 | 能量、起音秒数、周期峰、半倍/倍速候选、分段漂移 | 复杂节拍且传统方法无法稳定跟踪时，另测节拍模型 |
| 一个高音是泛音还是独立触键 | 指定音高附近的频带变化、起音前后差值、左右声道、同段其它出现位置 | 复调密集时，取钢琴模型候选来交叉核对 |
| 人声挡住了哪几个琴键 | 原混音、用户已有的伴奏、中央与侧声道；允许单独截取冲突的两小节 | 没有可用分轨且确有遮蔽，再试一次分离。不默认双模型 |
| 主唱是否换音、和声是否独立 | 连续基频、谐波、能量谷、换气、重复乐句的差异 | 持续出现跳八度或错分段，再试专用歌声模型 |
| 两段同样的和弦是否该写成一样的音 | 比较原始事件和波形，保留反复段中的真实差异 | 不用生成模型补齐未听到的声部；不能因和声规则强行删掉经过音 |

提供三条**可选**路径：`models=none` 只导出音频和传统 DSP 证据，始终不要求下载；`models=auto` 只规划当前目标必需的步骤，缺少模型时保留已完成的部分并允许切回证据模式；显式传模型 ID 时只运行该阶段。允许 AI 读取原始候选、分离后的波形和低置信区域，自行编写分析脚本、提交一组修改后的事件或只复查一小节。**不把模型输出当最终谱，也不强制把 AI 的修订再送回模型重写。**

例如，某个弱音只有侧声道检出时，先查同一时间窗的原声、侧声道和起音谱，记录保留/移除的证据；若还不确定，就标为待复核。不要为了一个有争议的音符，重新分离整首歌。评测必须增加“零模型 DSP + AI 复核”和“只用一条识别链”两组，比较新增模型是否真的减少错误及人工时间。

## 2. 已实际跑过的流程

这是一次约 **252.72 秒**的用户提供的钢琴伴唱录音。下面是对当时日志和中间数据的复核，**不是**新模型间的性能排名，不需要原用户的工程就能阅读这份方案。

1. **解码和对齐。** 44.1 kHz 双声道；对这首歌测得 130 BPM、4/4、B 小调。按实际起音去掉开头 40 ms（1,764 帧）对齐工程起点。文件的第 1.886 秒附近落在第 2 小节。以上都是个案参数，不能成为新文件的默认值。
2. **分离。** 两次 MDX 推理各给出一对人声/伴奏。一次优先识别伴奏，一次优先识别人声；不是把两个模型顺次作用在同一条人声上。最终试听的人声来自第一对，另一路作检查。雨声和过门另用重复结构和相位对齐辅助提取，不是模型自带的第三个输出。
3. **钢琴。** 分别对两版伴奏、原混音和伴奏侧声道做四遍检测。先按时间与音高对候选，再检查邻近音的起音证据、基频/泛音、误判的高八度、残响和弱音。侧声道来自左右差分，帮助找到混成单声道时抵消的音，不能当作一件独立乐器。
4. **人声。** 从分离的人声估计基频、强弱和有声区，观察和声峰和左右差分，按乐句核实起点、时长与声部重叠。分离器没有直接给出主唱/和声 MIDI。钢琴分手、段落强弱和人声旋律都有针对该录音的人工规则与复核，不是一次模型调用的原始输出。
5. **编辑与复听。** 这首歌起音高度贴近网格，才有理由按十六分网格整理钢琴；音长、重触键和声部力度另外调整。实验版把部分延音体现在音长里，不能再套一份未经处理的踏板事件。成品为 1,850 个钢琴音符（左 957、右 893）、主唱 506、和声 232。**2,588 是编辑后数量，不是真值或准确率**。工程内钢琴合在一条 Kontakt 轨；单独的 MIDI 文件保留左右手分轨。
6. **Bitlody 的作用。** `song_read` 看工程与速度；`track_add`、`clip_add`、`notes_write`、`media_import` 写分段、逐音力度、分离人声和原曲对照；`command_run` / `history` 分组；`analyze`、`export_audio` 做电平和出声检查。回读工程核对音高/力度与写入数据一致、起止误差小于 0.001 拍。这只证明写入正确，不证明识别逐音正确。Kontakt 是回放音源，不是扒谱模型。

### 2.1 本机性能记录和文件指纹

- Ryzen 7 9800X3D；机器有 RTX 5070 Ti，但原脚本明确指定 `CPUExecutionProvider`。钢琴 算子内线程数为 5，分离 6 个；Python 3.12.15、ONNX Runtime 1.32.0、NumPy 1.26.4、SciPy 1.17.1、SoundFile 0.14.0、soxr 1.2.0。仅记现场版本，不要求另一台机器依次复刻。
- 同一录音四路钢琴各自到最后一个 250 秒起始窗口的日志耗时：伴奏一 52.6 s、伴奏二 46.2 s、混音 62.5 s、侧声道 41.1 s。约 0.16–0.25 倍音频时长**每遍**。两次分离接近结束的进度分别为 98.68 s（72/73，从 0 编号）和 123.53 s（72/74）。都不是冷启动、下载、后处理、人工修正、导出全算在内的总耗时；不能据此许诺公司电脑性能。
- 三个 ONNX 合计 **287,732,635 字节，约 287.7 MB / 274.4 MiB**，不含运行库、分轨音频、临时张量。纯钢琴只需第一个模型。原记录见工作区之外的 `pt.log`、`pt2.log`、`side.log`、`mdx.log`、`v2.log`；这些日志不是构建依赖。

| 本地别名 / 上游文件 | 字节数 | 本机复核 SHA-256 |
| --- | ---: | --- |
| `piano.onnx` / `bytedance_fp32.onnx` | 154214207 | `db9d83e1cc1bfc5dacd8ceea325150bb8dd83ace7674040e4cd2f3376c116144` |
| `mdx.onnx` / `UVR-MDX-NET-Inst_HQ_3.onnx` | 66759214 | `317554b07fe1ea5279a77f2b1520a41ea4b93432560c4ffd08792c30fddf9adc` |
| `v2.onnx` / `Kim_Vocal_2.onnx` | 66759214 | `ce74ef3b6a6024ce44211a07be9cf8bc6d87728cc852a68ab34eb8e58cde9c8b` |

第一项可与 [Hugging Face 文件页](https://huggingface.co/felixliao617/piano-transcription-onnx/blob/main/bytedance_fp32.onnx)核对，现场模型仓库 revision 为 `30f5e4a605cbd6ad01fd43df3dac7b61fba7488c`。后两项来自 [UVR 的模型发布页](https://github.com/TRvlvr/model_repo/releases/tag/all_public_uvr_models)。表中指纹用于复现实验，**不是可信来源签名或自动下载许可**。发布目录要另外核查来源、内容与条款。

## 3. 输入输出：音频、模型和工程之间

### 3.1 钢琴：Kong 高分辨率模型的这一个 ONNX 导出

基于 [ByteDance 原始项目](https://github.com/bytedance/piano_transcription)、[推理及回归后处理](https://github.com/qiuqiangkong/piano_transcription_inference)和 [felixliao617 的第三方导出](https://huggingface.co/felixliao617/piano-transcription-onnx)。这个导出吃的是**波形**，不是 MP3 字节、频谱图片或 MIDI。不能假设别的同名模型也有以下接口。

| 名称 | float32 形状 | 如何使用 |
| --- | --- | --- |
| `waveform` | `[B,160000]` | 每个样本为 16 kHz 单声道 10 秒信号；B 是批量大小 |
| `reg_onset_output` | `[B,1001,88]` | 每键起音回归峰，峰周围可做亚帧定位 |
| `reg_offset_output` | 同上 | 每键松键候选，配合帧活动与下一次触键判定 |
| `frame_output` | 同上 | 每帧各键活动强度；按列 0–87 对应 MIDI 21–108 |
| `velocity_output` | 同上 | 在起音处取力度估计，按后处理尺度约 ×128，再限制在 MIDI 1–127 |
| `reg_pedal_onset_output`、`reg_pedal_offset_output`、`pedal_frame_output` | 各 `[B,1001,1]` | 延音踏板按下、抬起、持续状态；不是三种踏板 |

每秒 100 帧，10 秒窗口含右端点。现场每次推进 5 秒；首窗取前 750 帧，中间窗取 `[250,750)`，末窗取 `[250,1000)`；只有一个窗时取 `[0,1000)`。先拼连续帧再解码，末尾补零只供推理，输出按真实采样数裁掉；避免重复起音和跨窗长音被截断。现场的 `0.81` 输入增益和检测阈值均为实验参数，不作为所有模型常数。

先生成带原始时间的事件，再做分手、去重、量化、力度曲线。**音符置信度不是按键力度，更不是 Bitlody 的随机触发概率。** 如果输出分数没校准，保留 `score_kind` 和原始分数；缺失则用 `null`，不凭空标成 99%。

### 3.2 人声分离：这次实际使用的两条 MDX 路径

两者输入都是 44.1 kHz 立体声。先分块，用 Hann 窗做 STFT，hop 1024；将左右声道的复数频谱按 `L实、L虚、R实、R虚` 打包，截取低 3072 个频点，现场预处理清零最低 3 个频点。ONNX 的 `input` 和 `output` 均为 float32 `[B,4,3072,256]`。**4 是复数通道数，不是四个乐器。**

| 具体文件 | FFT 长度 | 增益补偿 | 模型先给出的波形 | 同步残差 |
| --- | ---: | ---: | --- | --- |
| Inst HQ 3 | 6144 | 1.022 | 伴奏 A | 人声 V = 原混音 X − A |
| Kim Vocal 2 | 7680 | 1.009 | 人声 V | 伴奏 A = X − V |

逆变换时补回频谱维度，iSTFT，去掉块边缘；有效块约 40% 重叠、加权拼接，再按模型配置补偿。两路需**逐采样对齐、长度相等、左右顺序一致**，用浮点做减法；不要先对各轨单独归一化或做有损编码。`A+V≈X` 能排查时间错位、削顶和错误增益，却不能证明两条轨分得干净。听残留、看钢琴误检才有意义。切换模型前必须匹配相应 FFT、张量、目标声部与补偿参数。

### 3.3 从人声到音符，另有一步

这次用 12 kHz 分析副本，5 ms 步长的自相关基频候选，结合多阶谐波、能量、起音和声道差异复核。单基频在二人重唱会跳声部；主唱与和声只是音乐角色，不是人物身份。先区分有声/无声，保留连续音高，利用新起音、能量谷和稳定音高区间切音，颤音、滑音别拆成一串短音。需要时保留音高曲线，另导出离散音符。可对照 [RMVPE](https://github.com/Dream-High/RMVPE)（F0，不是现成的音符序列）和 [OpenVPI GAME](https://github.com/openvpi/GAME)（歌声到 MIDI，可利用已知边界；[前代 SOME](https://github.com/openvpi/SOME)）。须逐项确认检查点条款、语言和输入要求，双声部另测。

## 4. 模型选型与适用边界

**先测 Transkun V2 No Ext，Kong CRNN 作对照，Basic Pitch 做预览。** 下表是上游公开结果，不是我们在同一台电脑上的对比。独奏 F1 不能外推到混音或分离伴奏。

### 4.1 为什么先看音符结束时间

Bitlody 需要分开编辑松键和延音踏板，避免回放时重复延长音符。按[Transkun 作者模型卡](https://github.com/Yujia-Yan/Transkun#model-cards)，MAESTRO v3 的 F1（%）如下：

| 权重与标注口径 | 起音 | 起音＋结束 | 起音＋结束＋力度 |
| --- | ---: | ---: | ---: |
| V2 No Ext（默认，按松键） | 98.33 | 81.49 | 81.09 |
| V2（按踏板延长） | 98.32 | 93.49 | 92.96 |

两行的结束时间定义不同，不能直接比高低。在存在对齐偏差的 MAPS No Ext 上，默认权重只有 92.20、54.69、43.45。

[Transkun 2.0.1](https://pypi.org/project/transkun/2.0.1/) 的 50.8 MB 是含权重的安装包，不含 PyTorch 等依赖。[推理入口](https://github.com/Yujia-Yan/Transkun/blob/main/transkun/transcribe.py)默认 CPU，可选 CUDA；[配置](https://github.com/Yujia-Yan/Transkun/blob/main/transkun/pretrained/2.0.conf)为 44.1 kHz、16 秒窗、8 秒步长，适合后台离线任务。[模型输出](https://github.com/Yujia-Yan/Transkun/blob/main/transkun/ModelTransformer.py#L87)覆盖 88 键、力度、延音 CC64 和柔音 CC67，不含 CC66。

### 4.2 其他钢琴和单乐器候选

- [SFT-CRNN（2026，表 1）](https://arxiv.org/html/2605.17405v1)：起音 98.36，略高于同表 Transkun 的 98.32，但起止联合分数为 90.78 对 93.48。未核实可分发的官方权重。
- [Kong 旧版 CRNN](https://github.com/qiuqiangkong/piano_transcription_inference/blob/master/piano_transcription_inference/inference.py) 支持 CPU/CUDA、力度及独立踏板事件。推理包 MIT；[原始 .pth 记录](https://doi.org/10.5281/zenodo.4034264)现场元数据标为 CC BY 4.0；这不自动覆盖第三方 ONNX 文件。[新版 Conformer2D](https://github.com/qiuqiangkong/piano_transcription/blob/kqq/inference.py) 代码及[模型页](https://huggingface.co/qiuqiangkong/piano_transcription/tree/main)标注 MIT，但 628 MB 检查点的示例脚本写死 CUDA 和力度 100，未输出独立踏板。
- [Spotify Basic Pitch](https://github.com/spotify/basic-pitch) 仓库为 Apache-2.0，随包提供 ONNX、Core ML 和 TFLite 模型，适合单乐器多音预览。[力度由帧激活均值换算](https://github.com/spotify/basic-pitch/blob/main/basic_pitch/note_creation.py)，不直接估计琴键力度和踏板。

**分发前**：分别核对代码、权重及运行时许可。Transkun 仓库和包标注 MIT，[MAESTRO 数据集](https://magenta.withgoogle.com/datasets/maestro)另有 CC BY-NC-SA 4.0 条款；不能仅凭任一标签推断训练权重的商用权限。授权未确认不打包。

### 4.3 端侧分离与多乐器转录

分离模型输出音频，转录模型输出音符。钢琴加人声的歌曲建议先比较分离质量，再把较干净的伴奏和人声分别交给专用转录器。人声轨可能同时含主唱、和声及混响，不能把“人声分离”当作“按歌手分轨”。

#### 音频分离

- **MDX-Net（既有基线）**：`UVR-MDX-NET-Inst_HQ_3.onnx` 估计伴奏，`Kim_Vocal_2.onnx` 估计人声。保持采样对齐后用混音减去估计轨可得另一轨。两者不是下述 MelBand 的不同精度版本，不能套用其许可或评测结果；未单独核清权重许可前不随包分发。[UVR 模型清单](https://raw.githubusercontent.com/TRvlvr/application_data/main/filelists/download_checks.json) · [Kim Vocal 2 权重许可讨论](https://github.com/KimberleyJensen/kmdx-net_music-source-separation/issues/3)
- **Kim MelBand RoFormer（优先对照）**：约 913 MB 的 PyTorch 权重，模型卡标为 MIT。官方配置为 44.1 kHz 立体声、8 秒切块、步长 441 采样的短时傅里叶变换，单目标为人声。需配套推理代码与配置，不能直接替换 MDX 的 ONNX 文件。[权重](https://huggingface.co/KimberleyJSN/melbandroformer/tree/main) · [配置](https://github.com/KimberleyJensen/Mel-Band-Roformer-Vocal-Model/blob/main/configs/config_vocals_mel_band_roformer.yaml) · [本地推理](https://github.com/KimberleyJensen/Mel-Band-Roformer-Vocal-Model)
- **BS-RoFormer / Demucs**：乐队混音可比较四轨版的人声、鼓、贝斯和其他伴奏。BS-RoFormer 的 MIT 声明针对具体权重；Demucs 官方提示六轨版钢琴串音和伪影较多，不作钢琴默认方案。[BS-RoFormer ep17 许可](https://github.com/ZFTurbo/Music-Source-Separation-Training/issues/254) · [Demucs](https://github.com/facebookresearch/demucs)

#### 混音直接转多轨 MIDI

- **dettato**：约 2810 万参数，输出音高、起止、力度及乐器分组，可在本地 CPU 或 CUDA 推理。优先试作草稿；乐器归属易错，鼓模型要求源采样率至少 40 kHz。作者标注代码及权重为 Apache-2.0，同时披露部分训练集有非商用条款，使用前需复核。[源码及限制](https://github.com/kobimusic/dettato) · [四套权重](https://huggingface.co/collections/kobimusic/dettato)
- **MuScriptor**：可指定乐器，纯 CPU 可试 small；不预测力度，鼓仅含起音。代码 MIT，但权重为 CC BY-NC 4.0 且有附加条款，不列入默认分发。[源码](https://github.com/muscriptor/muscriptor) · [模型卡](https://huggingface.co/MuScriptor/muscriptor-medium)
- **YourMT3+**：保留作多乐器基线；官方实现标注预发布，代码与权重许可证不同，接入前分开核查。[源码 GPL-3.0](https://github.com/mimbres/YourMT3) · [权重 Apache-2.0](https://huggingface.co/mimbres/YourMT3)

复测时固定同一段有授权的录音、相同起点和转录器参数，对比弱音漏检、串音误触、音符起止、力度与乐器归属，并记录耗时、峰值内存和显存。公开分离指标不能直接代表本曲的音符准确率。

[MSST 的 Multisong 同表结果](https://github.com/ZFTurbo/Music-Source-Separation-Training/blob/main/docs/pretrained_models.md)中，Kim MelBand 的人声 SDR 为 10.98 dB，MDX23C 为 10.17 dB。**MDX23C 不是这里跑过的两个 MDX 文件**；不能据此宣布升级后本曲必然更准。分离器排序应优先看后续转录和修订的结果。

## 5. 模型按需发现、下载、导入和离线复用

### 5.1 仓库里放什么

- **入库：** 适配器、协议版本、受审核的模型目录（包含模型 ID、版本、来源页、固定 revision、字节数、SHA-256、输入/输出布局、预处理、许可页和获取策略）、不依赖真实权重的测试替身。目录可指向源站，不托管镜像。
- **不入库：** 模型权重、带权重的 wheel 或 LFS 指针、Python 环境、驱动、下载分片、私人录音、工程、音色库、访问凭据、推理缓存。CI 在打包清单和最终产物都要检查，包括内嵌资源、压缩包和安装程序。不把模型塞进 CMake 的 binary data。
- **工程内：** 经用户应用的 MIDI、控制器、必要的分轨音频和可选生成信息（模型 ID、版本、参数与时间基准）；不保存机器路径、下载 URL 的临时参数或凭据。换一台电脑播放已写入音符不需要模型，重跑识别才需要。回放音源如 Kontakt 仍须单独可用。
- **缓存：** 建议用户级独立目录，Windows 为 `%LOCALAPPDATA%\Bitlody\Models`，macOS 为 `~/Library/Application Support/Bitlody/Models`。允许用户通过设置指定目录、通过 `BITLODY_MODEL_DIR` 指向公司批准的只读模型库。独立测试配置必须显式给模型根目录，不能落入生产缓存。删除项目或清理中间结果不删模型。

### 5.2 一次调用的判定顺序

1. 解析目标（纯钢琴、人声、伴唱等），只为需要的阶段规划依赖。仅报分析信息不需要推理模型；已有独立伴奏不再索取人声分离器。
2. 先查会话明确指定的位置，再查用户已登记文件、批准的本地模型目录、默认缓存。对显式指定的模型失败就报原因，不擅自换模型。**不递归扫整盘，不用文件名判断可用。**
3. 区分模型、适配器配置和运行时：分别校验大小/摘要、采样率、输入输出名称/类型/维数、外置张量、版本兼容与可用设备。可按文件标识、大小和 mtime 缓存校验结果；首次登记、文件变化和用户要求时全量重验。模型已在但缺运行时，不要重新下载模型。
4. 返回 `ready`、`missing`、`partial`、`corrupt`、`incompatible`、`license_required`、`runtime_missing`、`device_unavailable` 等，并给出**机器可读的下一步**。设备自动选择时允许报告后回落 CPU；若指定必须 GPU，就报错而不是悄悄换成 CPU。
5. 缺失时默认只报告。AI 汇总一次：缺哪些文件、分别多大、还有多少要下载、运行时另需多少、来源、授权信息、落盘位置、是否可用现有本地文件代替。授权不清、需登录或需接受条款时，不自动拉取，提示用户从官方渠道提供已获准的文件。用户或组织可为审核过的来源设置明确的持续授权。
6. 经授权时，**由 AI 调用 Bitlody 的受控获取或导入命令**。优先按审核清单中的模型 ID + 版本获取，不执行模型卡中的脚本、不让陌生工程指定任意下载地址。没有网络时用本地文件导入。导入允许复制到缓存或只读引用；默认不移动、不覆盖、不删除用户原文件。
7. 下载用独立暂存文件、进度、取消、磁盘预检、同版本互斥、有限重试和可靠时才续传；整包验完再原子登记。中断不得标为就绪。出错保留原可用版本，更新失败可回滚。校验和能验证文件一致性，不能代替来源审核。
8. 用短静音验证张量契约与有限数值；再用项目自有或测试生成的短音验证实际可识别。首次真机兼容性测试在独立工作进程执行。安装和验证成功后按原始请求标识**最多自动续跑一次**，先重查输入版本；绝不自动提交编辑或重复建轨。
9. 首次成功后，断网重启再执行，要求模型目录命中且没有网络请求。若用户要求清理，只允许移除由 Bitlody 管理的指定版本；共享路径仅解除登记，正在使用的版本不得删除。

### 5.3 政策与安全边界

| 清单策略（建议） | AI 允许做的事 |
| --- | --- |
| `approved_fetch` | 用户或管理员已允许该条款与来源后，按固定版本下载并导入；首次仍展示体积和来源 |
| `user_import_only` | 只解释来源并导入用户已获准、主动选定的文件。没有明确授权依据的第三方转换默认在这档，不能把手动导入理解为自动取得许可 |
| `approval_required` | 必须由用户完成上游登录或同意步骤；AI 不代签。未满足时保留明确状态 |
| `blocked` | 组织禁用或已知与目标用途冲突。不得获取、导入或运行；给出允许的备选 |

代码仓库、权重、训练数据、模型导出的衍生文件、推理运行库与输入录音分开记录。模型不随应用发布只能避免把权重直接打进安装包，不能解决所有使用或商用限制。公司用途还要核对组织的模型准入、外网和素材政策。参照 [Hugging Face 许可元数据](https://huggingface.co/docs/hub/repositories-licenses)、[受限模型](https://huggingface.co/docs/hub/models-gated)、[固定下载版本](https://huggingface.co/docs/huggingface_hub/en/guides/download)。模型源若变更条款，重新审核，不悄悄更新。

默认禁用加载来源不明的 Pickle 检查点、远程自定义代码和外部算子；ONNX 有[外置数据文件](https://github.com/onnx/onnx/blob/main/docs/ExternalData.md)时需逐个登记、限定在模型包内。参考 [Pickle 风险说明](https://huggingface.co/docs/hub/security-pickle)。工作进程离线推理，不得读取 AI 服务凭据或上传用户音频。模型检测和转录都不应令 UI、音频回调阻塞。

## 6. 建议的 CLI / MCP 协议（尚未实现）

### 6.1 一个入口，不让 AI 背十几个新工具

优先做一个主工具 `transcribe`，用 `op` 选择操作；单项命令按需注册为 advanced，CLI 可直接调，MCP 用 `command_run` 访问。只读、下载和写工程要分开授权；不要因为入口同名就把写文件或编辑动作声明为查询。若框架不支持动态命令种类，主工具只提供只读计划/分析，下载和写入作为独立 advanced 命令，复用原权限校验。先以 [工具契约测试](../tests/ui_song/ContractTests.cpp)核查上限（24 项、少于 60,000 字节），**放不下就只暴露 advanced 子命令**，同步更新 `guide`，不要放宽测试。

| 建议操作 | 参数与职责 | 副作用 |
| --- | --- | --- |
| `transcribe op=plan` | `source`、`target`、质量档、设备、离线策略 | 只读；估算范围、执行链、缺失项、总体积 |
| `transcribe op=inspect` | 秒区间或小节、声道 L/R/Mid/Side、起音、能量、频谱峰、F0、节拍候选；可输出本机短音频引用 | 不依赖神经网络，默认只给稀疏摘要。即使没有下载任何模型也能使用 |
| `transcription_model op=list/check` | 列模型、设备和可用性，检查指定 ID | 只读，不联网探测更新 |
| `transcription_model op=fetch/import` | 版本、批准引用或本地文件；校验、登记、自检 | 独立文件操作，不改工程 |
| `transcribe op=run` | `plan_id` 与可选覆盖参数，异步分析；`target=stems` 只分离 | 仅写受管暂存区，返回活动与结果引用 |
| `transcribe op=read` | `result_id`、声部、时间范围、最低分、页大小及游标 | 只读；默认摘要，按需查看事件 |
| `transcribe op=revise` | 按事件 ID 保留、删除、移动、拆并或修改力度；允许外部脚本提交符合契约的候选事件 | 产生派生结果，保留原始事件、差异和理由，不改歌曲；已有 `notes_write` 仍可独立使用 |
| `transcription_apply` | `result_id`、声部、原位/指定位置、量化、力度、踏板、去重键 | 显式编辑，新建轨道，一次撤销 |
| `transcription_export` | 导出 MIDI、JSON、WAV/FLAC 及报告到指定位置 | 文件操作，不覆盖现有文件 |
| 现有 `activity_list / activity_result / activity_cancel` | 看进度、取回异步响应、取消 | 复用现有任务生命周期，不再造一套调度器 |

`source` 互斥：本地 `file`、工程音频 `clip`、明确定义的 `track+bars` 或 `selection`。默认 **dry_clip**：只分析所选片段，保留裁剪、反向、移调、拉伸、淡入淡出和时间偏移，不把母带处理、其他轨或混响尾巴混进来。`post_fx` / `mix` 必须显式选用。多选未明确合并或逐段时先要求消歧。波形编辑器内部小选区和编排区时间选区不是同一个状态，MVP 只支持明确的 clip 和文件。

### 6.2 AI 应如何处理“缺模型”

**示意请求与回包，不是可直接运行的命令。** 以用户指定单一钢琴模型、运行时已就绪、当前无权重为例。模型 ID、JSON 字段和路径均为拟定协议。

```json
{
  "op": "plan", "source": {"clip": "c42", "render": "dry_clip"},
  "target": "piano", "model": "piano.kong.fp32", "device": "auto"
}
```

```json
{
  "status": "needs_models", "plan_id": "plan-72", "project_changed": false,
  "required_bytes": 154214207, "runtime": {"onnxruntime": "ready"},
  "missing": [{
    "id": "piano.kong.fp32", "file": "bytedance_fp32.onnx",
    "bytes": 154214207, "source_page": "https://huggingface.co/felixliao617/piano-transcription-onnx",
    "revision": "30f5e4a605cbd6ad01fd43df3dac7b61fba7488c",
    "sha256": "db9d83e1cc1bfc5dacd8ceea325150bb8dd83ace7674040e4cd2f3376c116144",
    "license_status": "review_required", "acquisition": "user_import_only",
    "allowed_next_actions": ["show_source", "import_local_file"]
  }]
}
```

- **受限示例：**“还缺 154.2 MB 的钢琴模型。这个转换版尚未核清权重条款；如果你已有获准的本地文件，请选它。我会校验后继续。”
- **已审核示例：**“需要下载一个 154.2 MB 的钢琴模型，已安装的分离器会复用。只下载模型，不上传录音。允许下载并导入吗？”确认后走 `fetch → check → run`。如果已经授权同一版本，则不重复询问。
- 直接调用 `run` 时也做预检。缺失时返回同一结构和稳定错误码 `model_missing`；无权限用 `license_required`，网络关闭用 `offline`，摘要不符用 `digest_mismatch`。不可把下载失败包装成“没有识别到音符”。

### 6.3 输出契约与时间对齐

- **原始层**：源采样率、起始帧、有效长度、时间原点、模型和配置摘要、分离/重采样延迟、事件序列、踏板、F0 曲线、分轨音频引用。保留原始秒值；模型具体输出由各自适配器解析。
- **编辑层**：分轨、分手、时值、量化强度、弱音过滤、力度曲线和踏板策略是可逆变换。变更阈值、力度和量化时，能重用帧预测或原始事件就不重新推理。默认不量化、不改全局速度、不覆盖现有轨。
- **示意事件**（一枚测试音，非项目内容）：

```json
{
  "schema": 1, "result_id": "tr-9", "timebase": "seconds_from_render_start",
  "part": "piano", "note_off_mode": "key_release", "pitch": 60,
  "start_s": 0.125, "end_s": 0.625, "velocity": 76,
  "score": 0.84, "score_kind": "onset_peak", "confidence": null,
  "flags": ["review_offset"], "source_window": 0
}
```

用 `TempoMap` 对**起止点分别换算**：令 `T0` 为时间线分析起点 tick，`S0 = ticksToSeconds(T0)`，`s` 为去掉模型延迟、已裁剪的相对秒。`tick(s) = round(secondsToTicks(S0 + s))`。写入片段的起点为 `tick(start_s) − clip_start_tick`，长度为 `max(1, tick(end_s) − tick(start_s))`。不要分别取整每段时长再累加。遇变速、拍号变化、项目中途开始的片段必须能跨边界。已渲染过片段偏移/拉伸就不能再补偿一次。若从外部文件裁掉 40 ms，要记录这个原点，不能在回填时再减一次。

默认 `pedal=separate`：物理按键时长与 CC64/CC67 分存。若模型只提供踏板延长后的音长，用 `note_off_mode=sounding_end`，禁止再叠加同一延长。片段开头踏板已按下须补状态，末端释放；不能跨片段挂音。人声弯音使用音高曲线或分声部控制器，不能把两个同时发声的独立弯音写到同一 MIDI 通道。分手与分声部都应允许“不确定”。

### 6.4 事务和重跑

1. `plan` 快照包含文档身份、源媒体摘要及片段参数、速度图、选区与输出锚点；`run` 各阶段报告进度、可取消。取消清除本任务暂存物，不影响已安装模型和其他任务。
2. `result_id` 是独立的只读结果索引。按阶段缓存（源 + 渲染参数 + 模型/适配器/前后处理版本 + 推理参数），可分页读、多次比较，按容量与过期时间清理；不要把 `activity_result` 当数据库。导出与用户选择保留的文件不参与自动清理。
3. `apply` 重新核对文档及相关源数据。无关轨道音量变化不应使结果失效；源被替换、速度图修改或切换工程则报 `source_changed`，由用户决定重新对齐或重跑。结果、授权与模型来源不从歌曲内不可信文本自动执行。
4. 默认只向新轨写入；选择输出的声部若有对应的音频和 MIDI，避免双响。保留原文件、静音、独奏及现有音源设置。整组操作一次撤销；失败整组回退；同一个请求重试返回已有 ID，不重复新建。应用和调整混音分开提交。

## 7. Bitlody 已有能力与改造位置

| 层 | 可复用的实际入口 | 缺口或注意点 |
| --- | --- | --- |
| 工程读写 | [Session](../src/api/Session.h)、[编辑器状态](../src/api/EditorState.h)、[文件命令](../src/api/server/SongFileCommands.cpp) | 任务在固定快照上分析；提交时通过 `CommandContext.doc`，不要从后台持有裸 UI 指针 |
| 音频取样 | [Analyze.cpp](../src/api/commands/Analyze.cpp)、[MediaPool](../src/engine/MediaPool.h)、[单片段试听](../src/ui/audioclip/ClipAudition.cpp) | 把 `songWith` 的干声取音逻辑下沉到 engine 供两边共用。只指定轨道的整轨导出不等于原始片段 |
| 音乐分析 | [dsp/Analysis.h](../src/dsp/Analysis.h) 的起音、速度候选、调性、调谐、chroma | `analyze` 已有响度、峰值、BPM 与调性置信等，但不是逐音转录器；切片器也不是复调识别器 |
| 推理 | 新增独立工作进程；复用 [后台 Worker](../src/api/commands/support/Worker.h) 和 [任务控制](../src/api/ApiServer.h) | 原型用独立 Python 环境；产品先测可选 ONNX Runtime CPU 包，再看实际硬件选 [执行后端](https://onnxruntime.ai/docs/execution-providers/)。对 PyTorch 特有模型保留独立适配器，不强迫所有人装 GPU 依赖 |
| 时间和写回 | [TempoMap](../src/core/TempoMap.h)、[控制器数据](../src/core/Model.h)、[Edit](../src/core/Edit.h)、[MIDI 文件](../src/core/MidiFile.cpp) | `edit::addTrack/addMidiClip/editNotes/addNotes/replaceControls`，已有 `ControlPoint`；区分对 CC 的存储、导出与具体音源是否响应。第一版不必改歌曲文件格式 |
| 命令与撤销 | [命令注册](../src/api/commands/All.cpp)、[编辑事务](../src/api/commands/support/Operations.cpp)、[逐音列表](../src/api/commands/support/NoteWriting.cpp) | 原型可用 `notes_write` 的 `p/t/len/v`，其中 `t` 相对片段/范围起点，`len` 是拍，`dt` 是毫秒，`prob` 是触发概率。正式版别让几十万事件绕一圈模型上下文 |
| 任务和缓存 | [Core](../src/api/server/Core.cpp)、[AppState](../src/api/server/AppState.cpp)、[ActivityCommands](../src/api/server/ActivityCommands.cpp) | 现有服务等待默认 45 秒，超时后的结果最多 10 份、保留 900 秒；取走的结果会被消费。另设受限结果缓存；任务进度用 `currentCall()->report`，取消传到工作进程 |

**进程边界建议。** 主进程负责解析授权范围、取工程快照、准备临时音频、检查和应用事件。工作进程接收任务 ID、输入音频句柄或只读路径、模型版本、推理选项及指定的临时输出目录。用 UTF-8 JSONL 传进度、完成、失败，音频/密集矩阵走本机文件。不要通过 stdout 传几百 MB 浮点数组，也不要提供任意 shell 命令入口。先用受限并发（同一 GPU 先串行）和可取消的小块工作，按负载实测再调。工作进程退出、OOM、取消、异常文件、NaN、超时均不可留下半个工程或把播放拖死。音频回调内不做推理、I/O、分配、加锁或日志。

## 8. 公司电脑交接与对照实验

### 8.1 先确认能复现什么

只带这份文件也能完成模型选型和独立实验。要开发 CLI，再准备 Bitlody 源码、[架构约定](ARCHITECTURE.md)、C++20/JUCE 工具链。**本文不附带任何模型、原曲、用户工程、密码或现成的批处理工具。** 本地曾使用的临时脚本不是仓库组件，换机器后不能假定存在。原录音非必需，可使用公司允许的本地测试音频，带真值最好。

1. 记录 OS、CPU、内存、GPU、驱动、剩余磁盘、能否联网、是否允许安装 PyTorch/ONNX Runtime。先做 CPU 小样，实际检测到执行后端且跑过验证再标 GPU 可用。设备没有独显时暂缓 913 MB 的增强分离器。
2. 在仓库外准备 `inputs/`、`models/`、`runs/<日期-机器-模型>/`。使用公司批准的软件源、隔离的虚拟环境和独立 Bitlody 配置；缓存和素材目录不要加入版本控制。不要让测试读取生产服务凭据或改动正在编辑的歌曲。
3. 先选 3–5 段各约 20–30 秒的音频，至少覆盖：无伴唱的钢琴、带人声的钢琴、两声部叠唱、低音强和高音弱的片段、延音与同音重击。再跑一首 3–5 分钟的长文件做接缝和内存检查。只有混音时先标出若干秒人工真值，不要把某模型的输出当标签。
4. 先固定同一段干钢琴和第一版伴奏，比较两个钢琴模型；然后固定钢琴模型比较分离器。最后只组合胜出的两条路径。**不要同时换分离器、转录器和量化规则**，否则难以归因。

### 8.2 今天就能做的手动检查（不是 Bitlody 新命令）

已取得合规测试文件、已安装相应运行时后，可按以下 PowerShell 示例执行。路径为占位符，按自己的目录替换。不要把开发机路径当默认值；导出到新目录，不覆盖原文件。

```powershell
# 只检查本地文件，不触发模型下载
$audio = 'D:\AMT\inputs\piano.wav'
$model = 'D:\AMT\models\bytedance_fp32.onnx'
Get-Item -LiteralPath $audio, $model | Select-Object Name, Length
Get-FileHash -Algorithm SHA256 -LiteralPath $model

# 在已装 onnxruntime 的实验环境里核对提供商、输入和输出契约
python -c "import sys,onnxruntime as o; print(o.get_available_providers()); s=o.InferenceSession(sys.argv[1],providers=['CPUExecutionProvider']); print([(x.name,x.type,x.shape) for x in s.get_inputs()+s.get_outputs()])" $model

# 以下是 Transkun 自己的 CLI，不是 bitlody-cli。先按上游安装说明准备好独立环境。
transkun --help
transkun $audio 'D:\AMT\runs\piano-v2.mid' --device cpu
```

[Transkun 官方使用说明](https://github.com/Yujia-Yan/Transkun#usage)。检查实际版本；其工具包可能已经含默认 checkpoint，不应再下载一遍。第三方 ONNX 需配合第 3 节的分窗及后处理，**不能将该 ONNX 文件直接传进 Transkun**，也不能假定原 PyTorch 推理包自动读取它。原始推理包可能自行拉取默认权重，离线评测应先确认路径和调用方式。

若要用现有 Bitlody 验证，先开**独立测试工程**，用 `bitlody-cli describe analyze`、`bitlody-cli describe midi_import` 查看本机版本；用 `analyze` 分析文件，用 `midi_import` 把候选 MIDI 放进空白工程，保留源录音作静音对照，给各候选使用同一个钢琴音源。比对时检查 MIDI 自带的速度图，不能直接把不同速度的文件按小节贴在一起。CLI 的 `--file params.json` 是读取请求参数的形式；若唯一参数名也叫 `file`，可以采用 `--file=绝对路径` 的形式避免歧义。

### 8.3 评测表与上线条件

| 实验 | 固定项 | 变量 | 判据 |
| --- | --- | --- | --- |
| P1：纯钢琴 | 同一录音、禁用量化 | Kong CPU / Transkun No Ext CPU，能用再加 GPU | Onset F1、Onset+Offset F1、力度误差、踏板事件质量、修订分钟数 |
| P2：带人声 | 同一混音、同一钢琴转录器 | 不分离 / HQ3 / Kim Vocal 2 / 经批准的 MelBand | 人声串到琴轨的假音、弱音召回、误八度、边界错音、额外耗时 |
| P3：人声 | 同一条分离人声 | F0 + 分段 / GAME | 有声区漏检、同音再发、滑音碎片、八度错误、叠唱错配 |
| P4：工程回填 | 已知拍点、速度图、同一批事件 | 变速、裁剪、反向、循环、跨窗延音、重试和撤销 | 时间不漂、音高/力度不变、不重复建轨、撤销后与原工程一致 |
| P5：模型管理 | 测试目录和本地模拟源 | 缺失、断网、拒绝、损坏、磁盘不足、旧版本、并发导入、取消 | 不偷下、不重复下载、不污染工程、坏文件不激活、旧版可恢复 |

**事先约定指标**：按 MIDI 音高做一对一匹配，起音差 ≤50 ms；结束容差取 50 ms 与真值音长 20% 的较大者。分别计算物理松键和踏板延音后的指标，力度 MAE 仅统计匹配到的音符。踏板报告按下/抬起事件及区间重叠。有干净参考分轨再报分离 SDR，无参考就做盲听与后级错误统计。这是项目验收口径，并不等同于每篇论文的评分脚本。

**建议的第一版门槛**（待小样后确定）：不量化时导出的时间点按同一时间原点回读，误差 ≤1 tick；音高/力度一致；零重复粘贴；失败或取消零工程修改。计时分冷启动、温启动、解码、分离、转录、写回，记录峰值 RAM/显存、下载总量与缓存命中。实时因子 RTF = 处理秒数 ÷ 输入秒数；每个候选至少三次温运行取中位数。相对基线，若增强链没有减少可复核的错音或修订时间，就不应成为默认下载。

提交一份表格，每一行写明：`case_id, source_id, model_id, revision, provider, note_off_mode, RTF, peak_RAM, peak_VRAM, onset_F1, offset_F1, velocity_MAE, pedal_F1, edit_minutes, observations`。缺真值的列留空；不要用主观“听起来好”冒充 F1。

## 9. 实施顺序与交接指令

| 阶段 | 交付 | 明确不做 |
| --- | --- | --- |
| M0 模型对照 | 工程外实验、版本/授权矩阵、误差与耗时表 | 不动产品，不把候选都塞进宿主 |
| M1 契约与离线闭环 | 模型发现和本地导入、自检、假模型、干声片段、结果预览、单步撤销写回 | 不联网、不捆绑权重、不修改原轨 |
| M2 钢琴 | 接入一个验收过的钢琴模型；支持速度图、CC64、力度、核对和 MIDI 导出 | 不硬编码歌曲规则、不承诺自动分手准确 |
| M3 按需安装与分离 | 审核目录、AI 缺失提示、授权后下载、恢复和缓存，接入一套二分离适配器 | 不在主宿主加载未知检查点，不默认下载全部模型 |
| M4 人声和多轨 | 单旋律、F0、可疑区间，再试分声部、鼓与多乐器 | 不承诺按人名分轨，不将模型猜测标成正确答案 |

### 可直接交给公司电脑上的开发助手

> 阅读本文件及项目的 CLAUDE.md、docs/ARCHITECTURE.md。先执行 M0：只读确认本机 OS、硬件、运行时、网络策略及批准的本地素材和模型目录。输出缺失项、来源、条款、体积与下一步；没获准不下载，不上传录音，不扫描整盘。优先对比 Kong ONNX 与 Transkun V2 No Ext；固定转录器后再对比分离器。没有已批准素材或权重时，仅列出准备步骤和可用替代项，不声称跑过。把实际测试表和推荐默认值交给我确认，再开始 M1。所有权重、用户原曲、临时分轨和运行时留在仓库之外。
