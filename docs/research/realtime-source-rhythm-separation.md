# 实时多声部节奏分析：人声、鼓、贝斯与细分事件

日期：2026-11-15。目标是分别驱动人声、鼓、贝斯等可视化；用户补充希望**尽量同时得到可试听的独立音轨，便于调试**。本文核查论文、作者代码与官方产品资料，区分已实现能力、作者测量和本项目建议；未安装模型、未做本机推理 benchmark，也未改动引擎。

后续已实际运行候选，四轨试听、启动等待和本机性能见[HT-Demucs 本机试跑](realtime-source-rhythm-trial.md)。下文保留最初资料调研的证据边界。

## 1. 结论与建议

**可以实时得到不同声部各自的活动和节奏控制量；进一步识别 kick / snare / hi-hat 也有可行路线。** 但要把三个问题分开：谁在发声、何时发生音头/重音、整曲节拍如何推进。低频/中频/高频只能作为声学线索，不能直接对应贝斯/人声/镲片；现有四声部模型已经能够从同一混音估计 `vocals / drums / bass / other`。[HS-TasNet §1、§3][hs-paper]

针对本项目，建议目标是：

| 输出层 | 适合驱动的控制量 | 主要边界 |
|---|---|---|
| 人声 `vocals` | activity、响度 envelope、phrase onset、局部 accent | 不自动等于逐字/逐音节时间，也不要求每个音头都产生一次 Beat |
| 鼓 `drums` | transient strength、onset、accent、密度 | 鼓组与所有打击性声音并不等价；漏入的人声辅音、吉他拨弦会误触发 |
| 贝斯 `bass` | activity、note onset、局部 accent | 与 kick 重叠时需要分源信息；单一低频能量不能区分两者 |
| 其余 `other` | harmonic activity、变化量、可选 pitch/chroma | 四声部数据中的 `other` 不是经过确认的“主旋律” |
| 细鼓事件 | kick / snare / hi-hat 的 activation 或 onset | 可直接检测事件，不必先分别重建三条音轨；跨歌曲泛化需要验证 |
| 全局时间结构 | Beat、Downbeat、Tempo、Beat Phase | 通常共享一套音乐时间参照；各声部可以有休止、切分音和跨拍事件，不应强制各自锁一个 BPM |

该表是基于项目目标的输出设计建议，不是上述某个模型已经提供的统一 API。术语沿用 [CONTEXT.md](../../CONTEXT.md) 中 Onset / Accent / Beat 的区分。

**优先得到四声部音轨及其连续控制曲线，再增加少量事件。** 音轨用于试听和定位串扰，控制曲线用于验证画面驱动。首轮应检验“人声起伏不会让鼓层乱跳、kick 不会支配贝斯层、没有人声时人声层能安静下来”。比先追求每个细节的准确标签更接近本次可视化需求。输出的视觉意义仍需播放评价，不能用音轨分离 SDR 直接代替。

**目前最值得复现实验的是作者公开的 `mss_streaming + HT-Demucs`：已有 pretrained weights 接入、四 stem waveform、低延迟试听和分轨导出脚本。** 它还不是实时采集 SDK；需要对接本项目 PCM 输入、流式状态、队列和 AudioClock。先在目标 GPU 上测预算，再决定是否投入 live adapter，比从只有论文的模型开始更具体。[作者代码][mss-repo]、[试听页面][mss-demo]

## 2. “实时”需要分别检查什么

论文中的 **RTF < 1 / faster than real time** 只说明平均处理速度能追上输入；不能据此判断事件发生后多久可以显示。HS-TasNet 原文明确分别讨论 algorithmic latency 和计算耗时，并要求推理在 hop deadline 内完成。[HS-TasNet §3.1、§5.2][hs-paper]

至少分开记录以下量：

1. **输入积累和模型上下文**：FFT/window、额外 future context、模型 chunk 与有效输出位置。过去数秒的历史本身不等于要等待未来数秒，但反复重算历史会消耗算力。
2. **推理和排队**：每 hop 的 p50/p95/p99 耗时、超过 deadline 的次数、连续运行时 backlog 是否增长。平均速度快仍可能偶发落后。
3. **事件确认**：peak picking 若等待后续帧确认局部最大值，会额外推迟事件；改成只用历史也会改变精度。
4. **画面呈现**：envelope smoothing、传输、渲染和显示刷新均在推理之外。

这些是工程测量项，不应把不同实现的 window span、look-ahead 和结果可用时刻简单相加成一个通用公式。对于只输出控制量的算法，还应区分“该量对应的音频时间”和“该量现在才可用的时间”。

**系统 loopback 是本项目的重要约束。** 外部播放器的音频通常已经播放，晚到的控制量即使带有正确历史 timestamp，也不能让已过去的画面重新同步。自有播放器可以主动 buffer 音频来对齐；纯 loopback 可视化只能降低分析延迟，或使用快重音路径配合较慢的语义权重。后者有助于体验，不代表消除了延迟。这是时间因果关系与现有输入方式的工程推论。[项目输入与时钟说明](../design/realtime-core.md)

## 3. 适合直接输出控制量的轻量路线

### 3.1 FluCoMa NMFMatch：已经有实时 kick / snare / hi-hat 曲线的范例

FluCoMa 官方 `NMFMatch` 使用用户提供的 spectral bases，与实时输入频谱匹配，连续输出每个 component 的 activation。官方示例正是 kick / snare / hi-hat 三条曲线，并展示了换一首混音后的结果。[NMFMatch 官方说明][nmf-doc]

这是本次最贴近“只取控制量”的现成机制：源码声明 `AudioIn, ControlOut`，输出标签为 `activation amount for each component`；通过 `processInput` 获取 magnitude 并计算 NMF activation，没有 iSTFT 音轨重建。该版本 `latency()` 返回 FFT window size；它仍有输入窗口与 host 更新成本。[NMFMatch C++][nmf-code]

如果希望试听模板对应的成分，FluCoMa 官方示例另用 `NMFFilter` 重建声音；这不是 `NMFMatch` 自身输出三条音轨。就用户新增的分轨调试需求而言，NMFMatch 应作为控制量 baseline，不能独自替代四声部音源分离。[NMFMatch 与 NMFFilter 示例][nmf-doc]

但其语义来自模板。官方文档也明确指出：使用 drum-loop bases 匹配另一段 ensemble 时，component 会混入其他声音。它适合已知鼓音色、用户提供模板、低成本原型，**不能据此承诺任意系统歌曲都能稳定分出人声、贝斯与鼓**。activation 也不是校准过的存在概率。[NMFMatch 官方说明][nmf-doc]

FluCoMa core 为 C++，采用 BSD-3-Clause；当前核查固定版本为 `2770434b8e93acfa4fc798367ba67184fd8146c8`。[LICENSE][flucoma-license] 移植仍需处理其依赖、buffer adapter、stereo 输入约定和本项目实时线程要求；本文未做构建验证。

### 3.2 HPSS：适合区分瞬态与持续成分，不能直接命名乐器

HPSS 根据 spectrogram 中纵向 percussive ridges 与横向 harmonic ridges 分离成分。FluCoMa 官方示例用的是同一把吉他的拨弦攻击与持续谐波，恰好说明它分的是声学结构，而不是“鼓和人声”。它适合作为 percussive onset 的增强路径，也可给 pitch/chroma 分析提供 harmonic 分量。[HPSS 官方说明及原论文入口][hpss-doc]

FluCoMa 确有 realtime `HPSSClient`，不过其公开延迟公式是：

```text
latencySamples = (harmFilterSize - 1) * hopSize + windowSize
```

因此“实时 HPSS”也不能直接理解成几毫秒。应核对所选实现和参数；将时间 median 改成纯历史估计会改变结果，不能照搬离线 HPSS 的表现。[HPSS C++ `latency()`][hpss-code]

**选型建议**：HPSS / NMFMatch 可作为低成本对照，检验“更分层的控制曲线是否值得”，但人声与伴奏的通用语义区分仍应评估学习型模型。

## 4. 实时四声部模型：有明确可行证据，交付成熟度有差别

| 方案 | 一手来源确认的能力 | 已核查的时间/规模条件 | 当前可用性与用途 |
|---|---|---|---|
| **`mss_streaming + HT-Demucs`，2026-09 preprint** | 作者公开代码，直接加载已发布 `htdemucs` weights；四声部 waveform 与分轨导出 | 作者给出 23 / 46 / 93 / 186 / 3060 ms operating points 的四声部试听；论文摘要指出 HT-Demucs 在 GPU 上快于实时。模型输入 context 与输出读取位置分开控制 | **首选复现实验候选**。MIT 代码；现有推理入口主要用文件 tensor 模拟滑窗，无 WASAPI / live PCM callback，需另做 adapter；本机 RT 和端到端延迟未测。[代码][mss-repo]、[试听][mss-demo]、[论文摘要][offline-stream] |
| **HS-TasNet / Small，ICASSP 2024** | causal 四声部 `vocals / drums / bass / other` | 44.1 kHz stereo、1024-sample window、512-sample hop；作者称 algorithmic latency 23 ms。Small 为 16M parameters；i7-12850HX 作者测试单核 3.98 ms、四核 1.83 ms / 每次1024 samples，1000次平均 | 论文证明低延迟可行；本次在作者论文及试听页未核实到作者发布的完整模型与 pretrained weights，不能当即装即用 SDK。[论文 §3–5][hs-paper]、[试听页][hs-demo] |
| **RT-STT，ICME 2025** | causal 四声部，面向小模型和量化 | 383K parameters；同为 1024/512 samples @44.1 kHz、23 ms。作者 RTX 3080Ti 测得 5.80 ms，FP16 ONNX/TensorRT 后 1.01 ms；不是 Windows CPU 实测 | 官方 GitHub README 仍写 `The code will be released soon.`。有论文价值，尚不能作为本项目已可下载的交付依赖。[论文 §III–V][rtstt-paper]、[官方 repo][rtstt-repo] |
| **Analog Devices DSP 工作，2026-09 preprint** | 四声部、连续状态推理及真实低功耗 DSP 验证 | 作者报告 131K parameters 的部署模型在 SHARC-FX 上 10.43 ms / 11.6 ms hop。该配置含未来 deep-filter taps，不能把它称为严格零 look-ahead；论文也提供 causal ablation | profiler/runtime 写明将发布；仅作为最新可行性证据。评价的 cSDR 定义与常见 BSSEval-v4 不同，不能直接按跨论文 SDR 排名。[论文 §3–6][dsp-paper] |
| **Neutone FX `Demucs.StemSeparation`** | 官方产品中的实时四声部混合控制，Windows VST3/Standalone 可体验 | 官方说明是重新训练的较小 `hdemucs_mmi`、short segments 和 overlap-add；页面没有承诺本项目所需的端到端延迟 | 当前标记 Experimental。单实例只输出一个 stereo，四 stems 同时取出需四实例。适合先体验分层效果；不能直接当作有公开低延迟 benchmark / weights 再分发许可的 C++ 模块。[官方产品与模型说明][neutone] |

HS-TasNet 原文中，23 ms 是 algorithmic latency，不包括本项目 capture、队列、事件确认和渲染。512-sample hop 约为 11.6 ms，推理需要持续跟上该 hop；不能拿 23 ms frame span 当成每轮可用的全部计算预算。[HS-TasNet §3.1、§5.2][hs-paper]

HS-TasNet 论文的平均 SDR 是 4.65 dB，增加作者内部训练数据后为 5.55 dB；这证明声部估计有用，也说明低延迟并不保证离线最佳模型的保真度。可视化是否能容忍残留声部，需要检查残留有没有生成错误控制事件。[HS-TasNet §5][hs-paper]

`mss_streaming` 已提供“作者代码 + released weights + 低延迟四声部实验”的可复现起点；仍需把“论文算法能滑窗运行”推进到“本机能持续跟上 live input”。HS-TasNet / RT-STT 则不宜直接写成已经解决的交付依赖。社区复现的 README 和模型名也不能替代作者结果、weights license 与持续推理测试。

### 4.1 首选复现：作者 `mss_streaming` 与已发布 HT-Demucs weights

固定核查版本为 `dylansechet/mss_streaming@2f8ab68714dec929d5bb6a9456c230d7d4d5cb05`，代码 MIT。`demucs.py` 通过 `pretrained.get_model("htdemucs")` 加载原 Demucs weights，输出四声部 waveform；可从已有模型开始，不必先重训论文网络。[README 与许可][mss-repo]、[模型实现][mss-demucs]

该方案说明较长的模型输入不等于同样长的算法延迟：默认 segment 7.8 s 是输入上下文配置，实际可输出时刻由滑窗与输出读取位置共同决定。论文提出每次推进一个 STFT hop，选定一个输出 hop，最小算法延迟可达 23 ms。历史 context 重复推理的成本仍在，作者摘要也明确指出 streamed offline models 比专门实时模型计算低效。[推理实现][mss-inference]、[论文摘要][offline-stream]

当前 `predict_realtime` / `predict_realtime_multi` 使用完整文件 tensor 作为可访问输入，再逐 hop 截取已有窗口模拟输入；它们没有负责 WASAPI、无限 PCM 流接入、队列或事件发布。`predict_ola` 的 full-track normalization 属于 offline 对照入口，不能搬进 causal adapter；不能因为文件在内存里，就让实时路径读取未来样本。[推理实现][mss-inference]

作者 `run_rtf.py` 在 GPU 上使用 `torch.compile`，25 次 warmup 后测 50 次 sample 的 median forward 时间，以 GPU events 计算 RTF。这个结果不包含本项目完整的采集、host-device transfer、rhythm analysis 与画面显示，复现时要补测。[RTF 脚本][mss-rtf]

`export_stems.py` 已有分轨 FLAC 导出，并与 offline / ground-truth 对照；官方网页也能直接试听四 stems 的不同 latency。它很适合本次“先听到分离音轨、再看各轨节奏”的调试目标。Windows 环境、所需 GPU 预算和长时间 streaming 状态仍需在本机验证。[分轨导出脚本][mss-export]、[官方试听][mss-demo]

### 4.2 Demucs / Spleeter 的普通文件接口不证明低延迟

Demucs 官方提供四声部 pretrained models；其 `--two-stems=vocals` 是完成全部分离后再合成，并不会更省计算或内存。实验性六声部再增加 guitar/piano，作者也注明 piano 有明显 bleeding/artifacts。[Demucs README][demucs]

Spleeter 官方提供 2/4/5 stems 和 pretrained models，并宣称 GPU 文件处理可比实时快 100 倍。这个数字表达文件吞吐，不是 10 ms 的 algorithmic latency，也不是流式输入的保证。[Spleeter README][spleeter]

它们很适合先回答“得到粗四声部后，控制曲线是否更有意义”，尤其在有源文件的诊断实验中。但整曲预分析不得混称为当前系统声音的 Real-time Analysis。两者 README 声明代码 MIT；模型与部署依赖仍需按最终采用的 checkpoint 单独核对。[Demucs][demucs]、[Spleeter][spleeter]

前节的 2026-09 研究已经给出 offline 模型的低延迟滑窗改造，所以不能绝对说“Demucs 无法 streaming”；准确边界是现成 CLI、文件吞吐和普通 chunking 不能自动证明低延迟，适配的质量与计算预算都要验证。本次核查了作者代码、试听资料与预印本摘要，未复现其 benchmark。[Sechet 等，2026-09][offline-stream]、[作者代码][mss-repo]

## 5. 可视化路径的可选优化，与调试音轨的关系

用户希望用独立音轨调试，因此首个原型应保留 `vocals / drums / bass / other` 的 waveform 输出和试听能力。确认效果后，可为日常可视化增加只输出少量控制量的优化模式。对于**能够直接取得 source spectral estimate 或 mask 的模型**，可在 source spectrogram 上计算强度、频带变化和 onset，不必先 iSTFT 成 waveform 再 FFT 回来；调试模式仍需 iSTFT / waveform。RT-STT 与上述 DSP 论文均是 source spectrum / complex mask 类型；FluCoMa NMFMatch 则直接输出 activation。[RT-STT §III][rtstt-paper]、[DSP §3][dsp-paper]、[NMFMatch C++][nmf-code]

例如，若模型输出是对 complex STFT 的幅度 mask `M_s[k,t]`，一个候选控制量可以是：

```text
sourcePower_s[t] = sum_k(weight[k] * abs(M_s[k,t] * X[k,t])^2)
sourceNovelty_s[t] = positiveChange(logSourceMagnitude_s[t], history_s)
```

这是适配建议，不是现成模型的等价 API。需要沿用原模型的输入 normalization、window、hop 和 spectrum 标度；也不能把任意 mask 值当作 source probability。功率 mask 和幅度 mask 定义不同：幅度 mask 用于功率计算时要平方；soft masks 相加等于 1 也不代表各路功率严格相加等于混音功率。

省去重建主要省 iSTFT、再次 FFT、音轨 buffer 与导出。**它不会自动省掉 separator 的 encoder / recurrent / Transformer 主干，也不会消除获取当前语义所需的上下文。** HS-TasNet 有 waveform 与 spectral 两路，最终估计还涉及两路融合；只取其中间某个 mask 不等于论文的完整输出。若采用 waveform-only 模型，仍要从输出 waveform 提取所需特征，不能统一声称“所有模型都可以只拿 mask”。[HS-TasNet §3.3][hs-paper]

另一条路线是训练小型 causal multi-label event/activity detector，直接从 mixture 输出 `vocalActivity / bassActivity / kick / snare / hiHat`。ADTOF 已证明混音到鼓事件的建模目标成立，NMFMatch 已提供 template-to-activation 实例；但通用、低延迟、多声部控制模型的结构、训练资料和 checkpoint 仍是新工作，本文没有发现可直接替代全部分离步骤的现成统一模型。[ADTOF][adtof]、[NMFMatch][nmf-doc]

## 6. 鼓细分与音乐时间结构

### 6.1 kick / snare / hi-hat：先考虑事件，避免无必要地再做三路音轨分离

FluCoMa NMFMatch 可以作为模板法基线；通用的 Automatic Drum Transcription 则可以直接预测混音里的多类鼓音头。ADTOF 官方模型提供五类鼓的转录，仓库包含 pretrained weights；标签映射涵盖 kick、snare、hi-hat、toms、cymbals。[官方 README][adtof]、[标签映射][adtof-mapping]

但当前官方 CRNN 在源码中使用 `Bidirectional(GRU(...))`，依赖未来上下文，不能因为转录运行得快就称为因果低延迟。将其改成单向网络、窗口末端预测或 distillation，需要重新验证，通常还涉及重训。ADTOF 仓库内容声明 CC BY-NC-SA 4.0，不能未经检查就并入可商用 SDK。[模型源码 L90–155][adtof-model]、[官方许可说明][adtof]

比较“直接从 mixture 检测”与“先估计 drums 再检测”时，两条都值得保留：前者可能避免四声部分离成本，后者可能减少非鼓干扰；级联也可能把分离伪影变成假 onset。它们是待测替代方案，不保证后者一定更准。

### 6.2 Beat / Downbeat / subdivision：共享参照，不强迫各声部同一动作

BeatNet 的官方实现确有 streaming / online causal CRNN + Particle Filtering 模式和 pretrained models，适合单独评估全局 Beat / Downbeat。它不输出 vocals/drums/bass stems，也不识别 kick / snare 类别。[BeatNet README][beatnet]

需要注意版本差异：当前核查源码 `81cedd4beeb7235262db80969a0c9ce9a48a0ed4` 使用 22050 Hz、20 ms hop、64 ms window；streaming 代码还明确注释存在相对训练 centered 输入的 `0.084 seconds delay` 并标为待修。不能只因网络是 unidirectional 就称它零延迟，也不能把论文另一组前端参数混进当前源码配置。[BeatNet.py L60–65、L156–157][beatnet-code]

本项目更合适的是：全局共享 Beat Phase / Tempo / Downbeat，声部分别输出 Onset / Accent / activity。若在已跟踪拍内均分生成八分、十六分等网格，应标记为**预测/派生 subdivision**；只有相应声音真的出现，才发布检测到的 onset。swing、tuplets、syncopation 或 tempo 变化都可能让机械均分与实际事件错开。该设计遵循现有 Beat 与 Onset 的领域区分，不是 BeatNet 的额外保证。[CONTEXT.md](../../CONTEXT.md)

## 7. 对 muse 的接入建议

现有 `RhythmFrame` 表达混音的三频段 power、全局 Onset / Accent / Beat；公共 realtime 事件未带 per-source 分类。当前内核 `HopSize=256`、`FftSize=2048`，因此不能把外部模型的 1024/512 输入直接等同于引擎现有的 Analysis Tick。[Rhythm.h](../../include/spectrum/Rhythm.h)、[Analysis.h](../../include/spectrum/Analysis.h)、[Realtime.h](../../include/spectrum/Realtime.h)

以下仅是实验结构建议，不构成已决定的公共 API：

```mermaid
flowchart LR
    A[PCM / AudioClock] --> B[现有 Spectrum / RhythmTracker]
    A --> C[有界队列 / 独立推理 worker]
    C --> D[四 stem waveform / 可选 source spectrum]
    D --> E[每声部 envelope / onset / accent]
    D --> F[可选细鼓事件]
    D --> I[各轨试听 / 录制]
    A --> G[可选全局 Beat / Downbeat]
    B --> H[同一时间轴上的可视化]
    E --> H
    F --> H
    G --> H
```

推理和模型格式转换放在独立 worker，采集与原分析路径维持有界行为。adapter 独立处理 sample-rate conversion、模型 hop、warmup、模型状态和切流 reset。队列满时明确报告丢弃/失效，不能靠无界积累维持表面连续；这些建议与现有有界 reader / stream-scoped clock 的决定一致。[ADR 0001](../adr/0001-bounded-realtime-readers.md)、[ADR 0003](../adr/0003-stream-scoped-analysis-clock.md)

建议输出至少携带：

| 字段 | 用途 |
|---|---|
| `streamId`、`source` | 区分切流及 source 语义；允许 `unknown`，不把频段冒充乐器 |
| `eventTime` / `featureTime` | 对应原音频流中的样本位置 |
| `publishTime` / 实际 wall-clock availability | 测量什么时候真的拿到结果，避免回填时间掩盖迟到 |
| `activity`、`envelope`、`onsetStrength`、`accent` | 主要连续控制量；用固定定义和单位记录 |
| `confidence`、`ready`、`stale` | 区分证据不足、warmup 与推理落后；confidence 是否校准必须说明 |
| `detected` / `predicted` | 将声音事件与 Beat/subdivision 的时间预测区分 |

原 `RhythmTracker` 可作为快路径；较慢的 source 信息调节颜色、区域或响应权重。若语义路径晚于真实声音，需要诚实记录这个代价；不能用它回填过去时刻的 accent，宣称实际画面零延迟。

### 7.1 用独立音轨定位问题

建议调试界面包含原 mixture 与四 stems 的电平/控制曲线，支持各轨 `solo / mute` 和切换试听。这样可以区分“鼓已经漏入 vocal stem”与“vocal stem 较干净但 onset detector 仍误触发”两类问题。若来源是系统 loopback，分轨试听应走受控调试播放/录制通道，避免把试听输出重新采回同一输入造成反馈。

录制可使用多轨 WAV 或同起点的多份 WAV，同时导出 streamId、sample position、eventTime、publishTime、model version 和控制量日志。各 stem 不单独做未知的自动增益；例如 Demucs CLI 默认防 clipping rescale 可能破坏 stems 之间的相对音量，做强度比较时必须明确导出配置。[Demucs 输出说明][demucs]

可以提供 `mixture - sum(stems)` 的差值试听，但只将其标作 **residual / reconstruction error**，不强制视为第五种乐器，也不承诺必须为零；需要看模型是否保证 mixture consistency、各轨是否经过 rescale/后处理，以及 sample alignment 是否一致。分离质量对照、实时延迟测量和调试录音都使用同一音频时间轴。

## 8. 下一步验证顺序

1. **先做带试听的效果上限诊断对照**：有 source 文件时，用 Demucs/Spleeter 或真实 stems，保留四条音轨并提取 envelope / onset，与 mixture 联合试听/观察。目的仅是确认多声部控制对画面有价值、暴露分离串扰；明确标注 offline reference，不计入实时成绩。没有源文件时可用 Neutone 的成品模型先体验分层，但需实际测延迟。
2. **同时建立轻量 baseline**：以 mixture 多频段 novelty 为现有基线，比较 HPSS 的 transient / sustain 和固定模板 NMFMatch 的 drum activations。模板必须冻结后再测其他曲目，不能每首重新看完整答案调模板。
3. **优先复现 `mss_streaming + HT-Demucs` 的流式预算**：使用已发布 weights，先复现作者的低延迟 waveform 输出与四 stem 导出，再测目标 GPU 的连续推理与数据传输。明确 sample rate、可持续状态、look-ahead 和导出格式；通过后才做本项目 live PCM adapter。HS-TasNet / RT-STT 作为小延迟模型研究备选，不替代 checkpoint 与实现核验。不能只测离线 chunk 推理再宣称 causal streaming。
4. **评估控制量本身**：跨歌曲分别标注少量 vocal phrase onsets、drum hits、bass note attacks；统计漏检、误检、timing error，加入无对应声部的片段和相互干扰的片段。四条曲线的差别不能只来自各自归一化。
5. **测实际输入到画面的延迟与稳定性**：记录 eventTime 和真实发布时刻，报告分位数、queue age、deadline misses、CPU/GPU 和内存。持续播放、暂停、切歌、静音、重连都要观察，不只跑十秒 synthetic chunk。
6. **再决定细分**：优先 kick / snare / hi-hat activation；如果对画面收益有限，保留 drum transient 与 shared Beat 即可。人声逐字/逐音节和主旋律转录属于额外目标，不应由本次研究默认承诺。

上述流程是研究后的实施建议，没有创建 spec、Issue 或 ADR。当前交付是这份调研笔记；没有本机测量结果，也没有将任何候选加入生产依赖。

## 一手来源

[hs-paper]: https://arxiv.org/html/2402.17701v1
[hs-demo]: https://l-acoustics.github.io/demix.github.io/
[rtstt-paper]: https://arxiv.org/html/2511.13146v1
[rtstt-repo]: https://github.com/Jundo26/RT-STT
[dsp-paper]: https://arxiv.org/html/2609.12201v1
[offline-stream]: https://arxiv.org/abs/2609.35397v1
[mss-repo]: https://github.com/dylansechet/mss_streaming/tree/2f8ab68714dec929d5bb6a9456c230d7d4d5cb05
[mss-demo]: https://dylansechet.com/papers/mss-streaming
[mss-demucs]: https://github.com/dylansechet/mss_streaming/blob/2f8ab68714dec929d5bb6a9456c230d7d4d5cb05/src/mss_streaming/demucs.py
[mss-inference]: https://github.com/dylansechet/mss_streaming/blob/2f8ab68714dec929d5bb6a9456c230d7d4d5cb05/src/mss_streaming/inference.py
[mss-rtf]: https://github.com/dylansechet/mss_streaming/blob/2f8ab68714dec929d5bb6a9456c230d7d4d5cb05/scripts/run_rtf.py
[mss-export]: https://github.com/dylansechet/mss_streaming/blob/2f8ab68714dec929d5bb6a9456c230d7d4d5cb05/scripts/export_stems.py
[neutone]: https://neutone.jp/fx/
[demucs]: https://github.com/facebookresearch/demucs/blob/main/README.md
[spleeter]: https://github.com/deezer/spleeter/blob/master/README.md
[nmf-doc]: https://learn.flucoma.org/reference/nmfmatch/
[nmf-code]: https://github.com/flucoma/flucoma-core/blob/2770434b8e93acfa4fc798367ba67184fd8146c8/include/flucoma/clients/rt/NMFMatchClient.hpp
[hpss-doc]: https://learn.flucoma.org/reference/hpss/
[hpss-code]: https://github.com/flucoma/flucoma-core/blob/2770434b8e93acfa4fc798367ba67184fd8146c8/include/flucoma/clients/rt/HPSSClient.hpp
[flucoma-license]: https://github.com/flucoma/flucoma-core/blob/2770434b8e93acfa4fc798367ba67184fd8146c8/LICENSE.md
[adtof]: https://github.com/MZehren/ADTOF/blob/b3968fb332f69b65ee07c089fc62f436503755db/README.md
[adtof-model]: https://github.com/MZehren/ADTOF/blob/b3968fb332f69b65ee07c089fc62f436503755db/adtof/model/model.py#L90-L155
[adtof-mapping]: https://github.com/MZehren/ADTOF/blob/b3968fb332f69b65ee07c089fc62f436503755db/adtof/ressources/instrumentsMapping.py#L85-L113
[beatnet]: https://github.com/mjhydri/BeatNet/blob/81cedd4beeb7235262db80969a0c9ce9a48a0ed4/README.md
[beatnet-code]: https://github.com/mjhydri/BeatNet/blob/81cedd4beeb7235262db80969a0c9ce9a48a0ed4/src/BeatNet/BeatNet.py
