# 流式 RhythmFrame：一手资料与实现边界

日期：2026-11-12。本文按 `research` skill 核对官方文档、原论文和固定版本源码，只提出适合 SpectrumEngine 的 causal 方案，不移植上游代码。源码基线为 `829bf9b0a303de558e411482571f8156226047d9` 的 `Src/Spectrum/Analysis.cpp`；并行开发中的实现不作为本文的已验证结果。已先读取 `docs/agents/domain.md` 和 `CONTEXT.md`。

## 1. 可直接采用的结论

- Rhythm 分支应读取 FFT 之后、显示 `gainDb`、`adapt`、`peakWidth`、band layout 与谱形变换之前的数据。当前 `power[k]` 已是单边、按声道平均的 bin power，可复用，无须为了 rhythm 再执行同样的 FFT。
- `band energy`、连续 `onset strength`、离散 `onset`、`tempo` 与预测的 `beat` 是不同输出。Accent 也不等于每一拍。将预测 beat 回灌为 onset，会制造自我维持的假证据。
- 正向谱差是有一手依据的轻量 ODF；log magnitude 可以压缩动态范围。ODF 仍需要独立的 adaptive threshold、local peak、silence gate 与 refractory，才能成为离散事件。[S3][S4][S5][S8]
- 近期 ODF 的 autocorrelation 适合给出 tempo 候选，但同一节奏会产生倍周期峰；单个最大峰不等于唯一正确的 BPM。phase 需要额外根据近期声音证据估计。[S6][S7][S10]
- 在线输出允许处于“尚未建立 tempo”或“旧 tempo 已失效”的状态。静音和长时间缺乏新证据时，confidence 必须衰退；不能因为仍保存着某个 BPM，就无限预测 beat。[S7][S10]
- 本文建议的是原创轻量组合：原始多频段能量、positive log-magnitude flux、causal 统计阈值、一 hop local peak、有限历史 autocorrelation、候选迟滞、有限 phase 校正与显式失效。它不是 aubio、Essentia 或 Ellis 算法的等价复刻。

## 2. 已核对的一手来源

| 编号 | 来源及固定版本 | 可引用机制与边界 |
| --- | --- | --- |
| S1 | [FFTW：The 1d Real-data DFT](https://fftw.org/doc/The-1d-Real_002ddata-DFT.html) | r2c 只输出 `0…N/2`，DC/Nyquist 为实数，变换未归一化。 |
| S2 | [SciPy：periodogram](https://docs.scipy.org/doc/scipy/reference/generated/scipy.signal.periodogram.html) | 区分 PSD 与 squared magnitude spectrum，说明单边频谱合并负频率功率和 window 标度比。 |
| S3 | [Gist：OnsetDetectionFunction.cpp](https://github.com/adamstark/Gist/blob/d6a921b3cd3a642123767a7c27699ac160fe8fd1/src/OnsetDetectionFunction.cpp#L63-L148) | `energyDifference` 是相邻帧平方和的正差，`spectralDifferenceHWR` 是逐 magnitude bin 的正差和；没有事件选择或 tempo。 |
| S4 | [aubio：specdesc.c](https://github.com/aubio/aubio/blob/ad5cf975aed08cc4562dd008cf9f83b12b82ffb8/src/spectral/specdesc.c#L234-L243)、[onset.c](https://github.com/aubio/aubio/blob/ad5cf975aed08cc4562dd008cf9f83b12b82ffb8/src/onset/onset.c#L55-L109) | `specflux` 只累加正向 magnitude 变化；onset 处理链可先 whitening/log compression，再 ODF/peak picking，并额外检查 silence 与 minimum inter-onset interval。 |
| S5 | [aubio：peakpicker.c](https://github.com/aubio/aubio/blob/ad5cf975aed08cc4562dd008cf9f83b12b82ffb8/src/onset/peakpicker.c#L83-L122) | 有限窗口滤波、median 与 mean 组成阈值，随后在三点缓存中选 local peak。它处理的是延迟后的候选，不能宣称 peak 在声音发生瞬间就已确认。 |
| S6 | [aubio：tempo.c](https://github.com/aubio/aubio/blob/ad5cf975aed08cc4562dd008cf9f83b12b82ffb8/src/tempo/tempo.c#L56-L102)、[历史窗配置](https://github.com/aubio/aubio/blob/ad5cf975aed08cc4562dd008cf9f83b12b82ffb8/src/tempo/tempo.c#L187-L212) | 缓存 thresholded ODF，周期性调用 beat tracker，再于未来的 block 位置输出 `predicted tactus`，并通过 silence 检查；历史窗按约 5.8 秒向上取 power-of-two，step 为窗长四分之一，实际时长并非固定 5.8 秒。 |
| S7 | [aubio：beattracking.c](https://github.com/aubio/aubio/blob/ad5cf975aed08cc4562dd008cf9f83b12b82ffb8/src/tempo/beattracking.c#L125-L267)、[状态与 confidence](https://github.com/aubio/aubio/blob/ad5cf975aed08cc4562dd008cf9f83b12b82ffb8/src/tempo/beattracking.c#L292-L449) | autocorrelation、多谐波 comb、tempo prior、context 状态；按候选 period 折叠近期 ODF 求 phase，再预测 beat。confidence 来自候选峰相对总相关量，并非经过概率标定的正确率。 |
| S8 | [Essentia：OnsetDetection 原始说明与实现](https://github.com/MTG/essentia/blob/23ae7baddecfc3227ba23ad69fa11f73ac5293a4/src/algorithms/rhythm/onsetdetection.cpp#L28-L52)、[melflux 分支](https://github.com/MTG/essentia/blob/23ae7baddecfc3227ba23ad69fa11f73ac5293a4/src/algorithms/rhythm/onsetdetection.cpp#L169-L211) | 明确 ODF 还需后处理；melflux 对 Mel 频带转 dB 后做 half-rectified flux，首次输出置 0 以去掉初始化 click；说明它省略了原方法的 high-pass 与 smoothing，也避免了依赖整段最大值的 dB floor。 |
| S9 | [Essentia：RhythmExtractor2013](https://github.com/MTG/essentia/blob/23ae7baddecfc3227ba23ad69fa11f73ac5293a4/src/algorithms/rhythm/rhythmextractor2013.cpp#L107-L186)、[算法说明](https://github.com/MTG/essentia/blob/23ae7baddecfc3227ba23ad69fa11f73ac5293a4/src/algorithms/rhythm/rhythmextractor2013.cpp#L202-L210) | 组合 MultiFeature 或 Degara，Degara 没有有效 confidence；说明要求 44.1 kHz。`streaming::process()` 等 `shouldStop()` 才汇总输出，namespace 不能证明接口具有低延迟。 |
| S10 | [Daniel P. W. Ellis：Beat Tracking by Dynamic Programming，作者网站 PDF](https://www.ee.columbia.edu/~dpwe/pubs/Ellis07-beattrack.pdf) | §3.1：log Mel 正差 onset envelope；§3.2：autocorrelation 与 log-tempo prior；§2：已知全局 tempo 下的 DP 与末端 backtrace；§5.1：变速限制；§5.2：无声或持续音也会被填入 beat。 |
| S11 | [LedFx：audio.py](https://github.com/LedFx/LedFx/blob/156bcb247ff5a7ff69826c7f6a98837a9a6a9ee0/ledfx/effects/audio.py#L1249-L1299)、[oscillator](https://github.com/LedFx/LedFx/blob/156bcb247ff5a7ff69826c7f6a98837a9a6a9ee0/ledfx/effects/audio.py#L1364-L1395) | 独立提供 aubio onset、BPM beat 与 volume beat；oscillator 根据 period 继续推进，并明确不估计小节第一拍。它展示接口分离，不能证明预测位置就是实际声音 onset。 |
| S12 | [projectM：Loudness.cpp](https://github.com/projectM-visualizer/projectm/blob/eae22de40144ee8ded92f3c04b93a4c2f82adcc0/src/libprojectM/Audio/Loudness.cpp#L29-L60) | 宽频段当前/短期量除以长期平均值，表达相对背景的突出程度；不是 tempo/phase 或完整 onset 检测器。 |

核查方式：Gist、LedFx 与 projectM 使用本机 `build/research/` 的固定 checkout；aubio 与 Essentia 使用官方 GitHub 仓库的固定 commit；Ellis 使用作者网站 PDF。Essentia 文档域名本次 DNS 解析失败，因此引用包含官方算法说明的源码；未把无法读取的网页当作已核对证据。aubio 的[公开 onset API](https://aubio.org/doc/latest/onset_8h.html) 与 [tempo API](https://aubio.org/doc/latest/tempo_8h.html)也已读取，其中 BPM/period/confidence 在未发现一致值时可返回 0；`latest` 页面显示版本 0.4.9，不与表中的源码 commit 混称同一版本。

## 3. 原始 FFT 能量应保留什么含义

令 `X[c,k]` 为声道 `c` 的加窗、未归一化 FFT，真实窗长 `N=2048`，声道数 `C`，window 为 `w`；对内部正频率 `d[k]=2`，DC 与 Nyquist 为 1。当前实现对应：

```text
Q[k] = d[k] * mean_c(|X[c,k]|²) / (N * sum(w²))
PSD[k] = Q[k] / (Fs / N)
E[b] = sum_k(overlap[b,k] * Q[k])
```

这是从 FFTW 定义、单边 periodogram 标度与当前源码推导的 bin power；`sum(Q)` 是 window 加权的均方估计，不等于“最新一 hop 的时域 RMS²”。`PSD` 单位是每 Hz，`Q` 是每 bin，不能把两者在不同 sample rate 下直接混用。[S1][S2]

工程建议：

- 用固定 Hz 的少量宽频段，例如 low/mid/high；具体分界属于本项目设计，不声称来自某个标准算法。用 FFT bin 区间与频段的 overlap 权重，Nyquist 以下的有效部分才参与。DC 应与音乐频带分开。
- 多声道先平均 power，避免先混 mono 导致反相声道互相抵消。这是从平方幅值的数学性质得出的选择，不是识别乐器或空间方位。
- 输出保留 raw `E[b]` 或其 RMS、连续 novelty 与另行归一化的 strength。跨频段的 raw power 可比较，归一化后的 novelty 不能再冒充物理能量。
- rhythm 自己的背景统计与 silence gate 可以存在；它们应由原始输入驱动，与显示端 Input Level Adaptation 分开。
- 若显示 `setConfig()` 会重建整个 analyzer，必须单独保留 rhythm 的历史、计数器和 audio clock。否则修改 band layout 虽未改音频，也会重新触发 startup，仍破坏“rhythm 独立于显示配置”的契约。

projectM 的相对背景量可以作为 strength 的思路，但不能直接替代 ODF：持续响亮的 bass 可保持很高的 energy，却没有新 onset。[S12]

## 4. 从连续 ODF 到可审计的 onset

### 4.1 Positive log-magnitude flux

建议每个原始 bin 保存上一帧压缩 magnitude：

```text
L[n,k] = log1p(lambda * sqrt(max(Q[n,k], 0)))
F[n,b] = sum_k(overlap[b,k] * max(0, L[n,k] - L[n-1,k]))
```

正差与逐 bin 求和来自 spectral flux 的机制。[S3][S4] log 压缩的依据来自 aubio 可选 compression 与 Ellis/Essentia 的 log 频带差。[S4][S8][S10] 这里改为原始 FFT bin、`log1p` 和少量固定 Hz 频段，属于工程简化；它既不是 Ellis 的 40-band Mel 前端，也没有复刻 aubio whitening。`lambda` 是 rhythm 内部的固定尺度，不能读取显示 gain。

先求带内能量再做正差会抵消同一频段中“一部分频率下降、另一部分上升”，与逐 bin 正差不同。应先确定希望保留哪一种 novelty，再命名和测试。多频段求和时，宽高频段包含更多 bin；若需要防止它主导全局 ODF，可用固定带权或各带历史尺度平衡，但这也属于本项目选择，不能自动声称是知觉最优。

接近零时，纯 `log(Q / previousQ)` 会放大数值噪声。固定 floor、`log1p`、silence gate 和阈值下限需要共同处理；不得通过“每帧除以当帧谱峰”建立 ODF，否则谱形重排和持续音也可能形成额外事件。Essentia 明确避开了依赖整段最大值的 floor，因为它需要后处理。[S8]

### 4.2 Causal threshold 与 local peak

最小实现可用过去 ODF 的 EWMA mean/variance：用更新前的 `mu[n-1]`、`sigma[n-1]` 形成 `threshold=max(floor, mu+k*sigma+offset)`，先计算候选，再更新统计；系数统一从真实 `dt=hop/Fs` 和以秒表示的 time constant 推导。该 EWMA 公式是本项目的轻量替代，并非 aubio 的 median+mean 窗口实现。[S5]

保存最近三帧候选，在收到第 `n` 帧后，确认 `n-1` 是否高于左邻、至少不低于右邻、超过自己的阈值，并满足 silence 与 refractory；plateau 使用固定的单次选择规则。事件时间写候选时刻，发出时刻写当前 audio time：二者相差一个 hop，且都只依赖已收到的数据。这里的“一 hop”仅指 local peak 的确认等待，不包括 FFT window 对瞬态的模糊。[S5]

refractory 应按 sample/audio time 的秒数比较，而不是 UI 更新次数。aubio 默认 minimum inter-onset interval 为 50 ms；这是其默认参数，不是本项目所有音乐必须使用的值。[S4 的 onset.c L283–325] 可把约 50–80 ms 作为通用起点，评估密集事件的漏检/重复检出，不能为某一首歌曲反复调参。全局事件可由同一时刻的多个频段候选合并；否则跨频段同时起音会被计算成多次全局 onset。

### 4.3 Startup、静音与复位

- 第一份有效频谱只初始化 previous magnitude，ODF=0；等待至少另一份有效谱，才有可解释的时间差。Essentia 的 melflux/rms 分支显式抑制首次输出；aubio 另有对开头非静音的特殊 onset 行为，二者并不相同。[S8][S4]
- 当前引擎已在收到完整 FFT window 后才首次分析。保留这个边界；不要用补零窗口逐渐装满造成的能量上升伪造“检测到 startup beat”。若将来允许 partial window，应明确有效样本数和不同的可信度。
- 全零输入仍要推进 rhythm 的 audio clock、阈值状态与 confidence 衰退；不能借频谱端的 silence fast path 冻结旧 beat grid。
- `reset`、seek、换 source 或 sample rate/channel 变化必须清理 previous spectrum、ODF history、pending peak、tempo/phase 和事件序号，并建立新的 stream epoch。单纯修改显示参数应保留这些状态。

## 5. 近期 tempo 与 phase：建议的固定预算方案

### 5.1 历史 envelope 与 autocorrelation

tempo 应使用连续、经过背景抑制的 onset envelope，而非只用少量二值事件；aubio 缓存的是 thresholded ODF，Ellis 的 autocorrelation 输入也是连续 envelope。[S6][S10] 离散 onset 数量可另外作为证据门槛。

建议最多保存 8 秒历史，每约 250 ms 更新一次候选。为避免 sample rate 越高历史越大，可采用整数合并：

```text
D = max(1, ceil(Fs / (hop * 100)))
envelopeRate = Fs / (hop * D)
```

对每 `D` 个 ODF 取均值后加入 ring buffer，使 envelopeRate 不超过 100 Hz；实际 rate 必须用于 lag→BPM。8 kHz 时本来只有 31.25 个 hop/s，不能插值出额外的声音证据。此 decimation、8 秒和更新周期均为工程预算选择，没有从上游抄取。

对有效历史去 mean 后计算 overlap-normalized autocorrelation：

```text
r[L] = sum_i(z[i] * z[i-L]) /
       sqrt(sum_i(z[i]²) * sum_i(z[i-L]²))
BPM[L] = 60 * envelopeRate / L
```

两段能量太小则候选无效。去 mean 和 overlap normalization 是此方案的工程选择，目的是不让持续常量 envelope 获得很高的“节奏 confidence”，并改善不同 lag 的尺度；不应宣称与 aubio/Ellis 的原始相关值相同。窗口过短时相关峰仍不可靠，normalization 本身不会增加观察到的周期数。

### 5.2 倍速/半速与锁定

autocorrelation 在真实周期的整数倍也会出现峰。Ellis 在 log-tempo 轴上施加 prior；aubio 使用多谐波 comb 和 context 状态，二者都不是简单 `argmax(rawACF)`。[S7][S10 §3.2]

本项目建议保留少量 local maxima，并显式比较 `T/2`、`T`、`2T`（在产品 BPM 范围内）。可以小权重累加 `r[2L]`、`r[3L]`，但只使用已经计算且有效的 lag，超出范围则跳过，再加宽松的 tempo prior 和对既有候选的连续性偏好。权重、BPM 范围及迟滞是工程参数；prior 能稳定选择，却不能证明选择了听者感知的 metrical level。

建议同时满足“至少约 3 秒有效历史、候选至少 3 个周期、至少 4 次实际 onset、连续数次更新支持”才进入已建立状态。它们是可检验的保守起点，不是文献承诺的普适启动时长。单个鼓点不能产生 tempo。半速与原速同样合理时，允许低 confidence 的假设，而不是伪造唯一答案；快速变速时，允许先失锁再重建。

confidence 至少应覆盖：周期峰强度、次优候选差距、有效周期数、近期实际 onset、phase 一致性与证据年龄。若映射到 `[0,1]`，应注明是工程 score，不是“BPM 正确概率”；不同上游的 confidence 也不可互换。Essentia Degara 的固定 0 并不表示它每次都检测失败。[S7][S9]

### 5.3 Phase 与 beat grid

只有 period 不能决定 beat 在哪里。aubio 明确在 period 之外，按 period 折叠近期 ODF，加入近期性/phase 偏好后选 phase。[S7] 轻量替代可以在候选 period 上累计近期实际 onset 的加权 circular phase，或对连续 envelope 进行固定大小的折叠打分，再选最有支持的 phase。

锁定后，按样本时间推进 phase；实际 onset 接近预测 beat 时，才进行有限的 phase/period 校正。远离预测的 onset 可能是 offbeat 或细分，不能每次把整个 beat grid 瞬移到最新 onset。校正应有上限和迟滞，并避免相位校正使同一拍被重复计数。这些是本项目的在线控制简化，不是 Ellis DP。

`beat` 表示 audio clock 跨过一个有效 grid 位置；`onset` 表示 peak picker 实际接受声音证据。二者可以同时发生，也可以各自发生。beat 的 pulse strength 不应复制成“检测到新的声音”。LedFx 的独立 API 和 aubio 的 `predicted tactus` 均支持这种接口区分。[S6][S11]

### 5.4 Silence 与 stale confidence

silence gate 负责禁止无声中的新 onset；tempo confidence 还需要处理“音频仍响，但只剩持续音、近期没有支持此网格的新 onset”的情况。仅检查 RMS 无法覆盖后者。

建议从最后一次实际支持 onset 的 sample time 计算 evidence age，连续衰退 confidence；允许短暂跨过缺音拍，但到期后撤销有效 tempo/phase，停止 beat count。可从 2–4 个 period、并带绝对秒数上限的 grace window 起步，再验证行为；具体常数属于产品选择。raw BPM 的历史值若保留为诊断值，必须同时标为 invalid，不能继续让消费者认为网格仍有效。

预测 beat 不能更新 last evidence time、补写 onset envelope 或增加实际 onset 数。否则 tracker 在静音中会为自己制造新证据。Ellis §5.2 直接讨论了 DP 在无声/非节奏区间继续填拍的问题；其整曲首尾裁剪法依赖全局信息，不能照搬为在线 grace window。[S10]

所有持续时间使用输入样本时钟。停止提供音频时，单纯调用 `snapshot()` 不应凭 UI wall clock 产生新 beat；source 停止/关闭由生命周期明确失效，恢复输入时再按 stream epoch 处理。

## 6. 固定 FFT2048/hop256 的延迟与分辨率

以下由 `windowSeconds=N/Fs`、`hopSeconds=hop/Fs`、`binWidth=Fs/N` 直接计算，不是测量的 end-to-end latency：

| Sample rate | Window 跨度 | Hop | Bin 间隔 |
| --- | ---: | ---: | ---: |
| 8 kHz | 256.00 ms | 32.00 ms | 3.906 Hz |
| 44.1 kHz | 46.44 ms | 5.805 ms | 21.533 Hz |
| 48 kHz | 42.67 ms | 5.333 ms | 23.438 Hz |
| 192 kHz | 10.67 ms | 1.333 ms | 93.750 Hz |

一 hop peak confirmation 在 8 kHz 就增加 32 ms；完整 startup window 需 256 ms。192 kHz 虽窗口短，低频 bin 很粗，不能把很窄的 bass 分区标榜为独立频率测量。Nyquist 截断也使不同 sample rate 的有效高频范围不同。

causal 仅说明不读取未来输入，不保证零延迟。Hann 窗会对瞬态产生随位置变化的加权与时间扩展；不能将窗口长度直接当作每种声音都相同的检测延迟，也不能一律减 `N/2` 就宣称真实 onset 已还原。应同时给出分析时刻、事件候选时刻及已知的确认等待。aubio 自身把报告时间的 delay compensation 作为单独参数处理。[S4 的 API]

Ellis 的参考前端是重采样到 8 kHz 后使用 32 ms 窗/4 ms hop，不是将 FFT2048 直接放在所有 sample rate 上。因此在 8–192 kHz 下复用当前 FFT 是明确的成本取舍，不能引用 Ellis 就声称达到了同样的时间分辨率。[S10 §3.1]

## 7. 内存、计算与输出契约

建议的额外状态上限：1025 个 previous log magnitude、最多 800 个 envelope samples、约 128 个 lag scores、少量频段统计/候选/phase 状态。全部用 `double` 时这三组数组约 15.3 KiB；用固定数组与现有 power buffer 复用，可将新增状态控制在约 24 KiB 内。此数字是设计预算，不是已编译对象的实测值；不能遗漏容器/对齐/实例数量。

若 BPM 下界为 50 且 envelopeRate≤100 Hz，最大相关 lag 约 120；800×120、每秒 4 次更新约 38.4 万次相关乘加，另有 normalization 和候选处理。它是额外 tempo 分支的量级，不包括已有 FFT、log 和频段运算。高 sample rate 下 FFT 每秒调用次数仍随 `Fs/hop` 增长。不得在音频路径中每帧分配历史、执行全曲重算或随播放时长扩展内存；若单次相关计算超过 deadline，可把固定工作分摊到多个 hop。

`RhythmFrame` 至少需要让消费者区分：

- `audioTime/samples/epoch`：音频时钟与复位边界。
- `bandEnergy`、连续 `onsetStrength` 与 discrete onset 的时间/序号：可见强度与一次事件分开。
- `tempoBpm`、`tempoConfidence`、`tempoValid`：候选数值与有效性分开。
- `beatPhase` 与 beat 时间/序号：phase 是网格位置，beat 是网格跨越事件。

事件序号/累计计数可以使低帧率消费者识别 snapshot 间发生过事件；只暴露“本 hop 为 true”会漏掉短事件。一次 `snapshot()` 只读取状态，不再运行 detector 或递增计数。多次读取相同 sample position 应得到一致事件信息。

## 8. 实现验证应覆盖的通用情形

本次仅研究资料，没有运行新算法、收集额外歌曲或给出准确率承诺。实现后的验证应使用可解释的合成信号与流式输入契约：

1. Startup silence、单个 impulse、持续正弦、稳定噪声：没有多次实际声音证据时不得宣称已锁定 tempo；稳态不能持续制造 onset。
2. 若干通用速度的 click train、强弱交替与 subdivision：能解释 octave 候选；不只验证“BPM 非零”。目标范围外的 tempo 不应被当作可靠范围内答案。
3. 稳定节奏后切到 silence 或持续音：confidence 按 audio time 衰退、有限 bridge 后停止 beat，预测 beat 不增加 onset 数。
4. 节奏改变、短暂漏音、离网格 onset：确认有限校正、迟滞与失锁重建，不用未来输入修订已发事件。
5. 同一 PCM 按不同 chunk 大小 push：所有事件时间/计数与最终 frame 一致；多次 snapshot 不改变 detector。
6. 同一输入切换显示 gain/adapt/peakWidth/band layout：rhythm 的 raw energy、事件、tempo/phase 轨迹和计数保持一致；显式 reset 则进入新 epoch。
7. 8、44.1、48、192 kHz 和多声道反相输入：覆盖物理时间换算、Nyquist、低频分辨率与声道功率合并；不能只在 48 kHz 通过后声称全范围等效。
8. 长时间 push、silence fast path 与 reset/source 切换：检查固定容量、无 stale confidence 和无遗留 pending peak。

资料中的源码许可分别包含 Gist/aubio 的 GPL、Essentia 的 AGPL、LedFx 的 GPL 与 projectM 的 LGPL。本文只引用机制和事实，不复制实现代码；新增代码应依据这里明确描述的数学关系和本项目契约独立实现。若将来决定引入某个库或代码片段，应单独核对该固定版本及其依赖的许可，不能把“研究参考”自动当作“可直接移植”。
