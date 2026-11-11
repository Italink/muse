# 频率表示与瞬态分工：一手实现核查

日期：2026-11-11。对应本轮基线 `2d80060`；本文只研究频率表示，不修改原型或正式引擎。唯一试听素材仍为 YouTube `cT2nu16IB3g`。以下区分源码事实、公式推导与待验证方案，不能据此推断参照视频的 AE 内部算法。

## 1. 可直接使用的结论

目前的遗漏不只在柱体回落：**哪个声音成为显著谱峰，也受窗长、带内聚合和频率补偿控制。** audioMotion 的带内最大值、CAVA 的多窗长与频率 EQ，均有明确源码依据。但已核查的三个项目没有直接交付“独立短窗重音检测＋长窗谱形＋新音高仍立即出现”的完整模块。后者需要在本项目中作为新实验验证。

| 实现 | 已确认机制 | 对当前项目的启示 | 不能从中推出的结论 |
|---|---|---|---|
| audioMotion | 默认 FFT8192；频带边界插值，取带内最大值；weighting 独立；固定 dB 范围映射 | 比较 band peak 与 band energy，分离 weighting 和显示范围 | 不是独立短窗 onset；不能把它的效果归因于弹簧或节拍检测 |
| CAVA | 44.1 kHz 时 bass FFT8192、其余 FFT4096；约 100 Hz 分界；独立左右声道；magnitude 聚合、EQ、falloff 和 integral | 多个时间尺度可以在频率维度分工；不能忽略频率补偿和带宽 | 不是短窗起跳控制＋长窗谱形；其 EQ 不是物理 PSD 标定 |
| Gist | 时域 RMS/energy difference 与频域 spectral difference 是不同接口；host 传入整帧 | 重音控制可以不经过显示 FFT；host 自行安排不同窗口和 hop | Gist 没有自动替 host 决定重叠、双窗融合、refractory 或柱体动作 |

源码固定版本与定位见后文各节。本文没有增加其他音乐 case，也未用原视频的画面反推逐帧柱高。

## 2. audioMotion：最大值聚合会改变谱峰的存在感

固定版本：`hvianna/audioMotion-analyzer@bd226d1331316319583b9a56207b86c6f3c8fea5`，本地缓存 `build/research/audiomotion-analyzer/`。

其默认参数是 `fftSize=8192`、`frequencyScale=log`、`minDecibels=-85`、`maxDecibels=-25`、`smoothing=.5`、`weightingFilter=none`。[默认参数][am-defaults]

频带并非把落入区间的能量求和：它先根据频带边界找到邻近 FFT bin，在 log frequency 坐标上计算插值比例；拿到 dB 频谱后，对两个边界插值值和带内 bin 值取最大值，再归一化到 `[0,1]`。[边界映射][am-boundaries]、[聚合与 weighting][am-aggregate]

这会保留宽带中的单个强峰。当前的 band power integration 表达带内总能量，而最大值表达最显著分量，二者不能用同一个“正确频谱”标准直接互判。窄峰进入宽频带后，积分和最大值的相对高度可能不同。源码中的插值只细化取样，不能创造原 FFT 窗没有分辨出的低频信息。

weighting 在聚合前以 dB 增益逐 bin 加入；A/B/C/D/468 均是独立选项。`frequencyScale` 则单独支持 log/Bark/Mel/linear。[weighting 公式][am-weighting]、[坐标公式][am-scales]

该库没有靠每帧谱峰重新设定满高：`_normalizedB()` 使用配置的固定 min/max dB，linear amplitude 模式也先转换这两个固定边界。[幅度映射][am-normalize] 因此当前项目移除逐帧最大值分母有一手实现可参照，但不能声称两者输出已经等效。

`smoothing` 直接传入 Web Audio `smoothingTimeConstant`。[setter][am-smoothing] W3C 将其定义为频谱 magnitude 的递推系数，且分析窗是 Blackman；它不是以秒为单位的 release 参数，也不是本项目 Hann＋PSD 的相同处理链。[Web Audio 规范][web-audio]

## 3. CAVA：真实多分辨率，但并非没有时间代价

固定版本：`karlstav/cava@5eb61ec68fbd26e729069e9f14d1e8bb31af1bc4`，本地缓存 `build/research/cava/`。

在 44.1 kHz 下，基础 FFT 为 `512*8=4096`，bass FFT 是它的两倍，即 8192；两个窗均为 Hann。[窗长和加窗][cava-windows] 频带边界以 log 规律计算，约 100 Hz 以下使用 bass FFT；代码还会调整重叠的 bin 边界。[频带映射][cava-bands]

每次调用都从收到的样本更新历史 buffer，再分别提取最新的长、短窗口执行 FFT，没有读未来音频。[输入和 FFT][cava-input] 因此这是一种因果的多分辨率实现；它并没有使长窗 bass 获得短窗的瞬态响应。

linear scaling 路径的基本流程是：

```text
band magnitude = sum(hypot(real, imag))
band value = band magnitude * EQ
EQ ∝ upperBandFrequency^0.85 / log2(FFTSize) / binCount
```

完整 EQ 还含 `1/2^28` 标度。[EQ][cava-eq]、[聚合][cava-aggregate] 这相当于带内 magnitude 平均后加经验频率补偿，不是功率积分，也不是按 Hz 平均的 PSD。代码的 decibel scaling 走另一分支，不能把上述 EQ 公式泛化到所有配置。[聚合][cava-aggregate]

所以直接把 CAVA 参数整包搬进来，会同时改变窗长、聚合定义、频率平衡和响应，无法说明哪一项改善了动感。可借鉴其分工，但不能把 `1/log2(N)` 当作本项目不同 FFT 大小间的能量标定。

falloff 采用平方时间下降，之后还有历史输出递推；autosens 由是否超过满高来慢调灵敏度。[响应与 autosens][cava-response] 这些作用在柱体输出上，应与频率分辨率实验分开。它们也不等于用户已认可的轻微弹性回落。

## 4. Gist：检测接口与显示频谱可以分开

固定版本：`adamstark/Gist@d6a921b3cd3a642123767a7c27699ac160fe8fd1`，本地缓存 `build/research/gist/`。

`processAudioFrame()` 要求整帧长度等于实例的 frame size，复制后执行 FFT；它没有替 host 维护一个可配置 hop 的滑窗队列。[帧处理][gist-frame]

`rootMeanSquare()` 直接使用时域 audio frame，`energyDifference()` 是相邻调用的平方和正差；`spectralDifferenceHWR()` 则对当前与上次 magnitude spectrum 的正差求和。[RMS][gist-rms]、[检测器接口][gist-accessors]、[差分公式][gist-onsets] 因此“时间域快速能量控制”和“频域音色/谱形”可以由 host 用不同帧长安排。不过这只是可用原件，没有隐含的 beat truth、触发阈值或视觉事件模型。

Gist 输出的 magnitude 是未经本项目功率标定的 `sqrt(real²+imag²)`。[magnitude][gist-magnitude] 改 frame size 还会重建 FFT 并重置 onset 状态；不要每一帧切换同一个实例的尺寸，应该保持并行的稳定实例或本项目自己的分析分支。[frame size][gist-size]

## 5. 窗长变化必须先统一单位

以下为 FFT 定义和 periodogram 标度的推导，不是对某个音乐素材的测量。FFTW 的 r2c 输出未归一化，实信号只返回非负频率；DC 与 Nyquist 不应再乘二。[FFTW][fftw] SciPy 官方文档明确区分 PSD 的 `V²/Hz` 与 spectrum 的 `V²`，并给出两者的窗标度比。[periodogram][periodogram]

令 `X[c,k]` 为声道 `c` 加窗后的原始 FFT，声道数 `C`，真实窗长 `N`，采样率 `Fs`，`df=Fs/N`；`d[k]` 对内部正频率为 2，对 DC/Nyquist 为 1。

```text
S[k] = d[k] * mean_c(abs(X[c,k])^2) / (Fs * sum(w^2))
Q[k] = S[k] * df
T[k] = d[k] * mean_c(abs(X[c,k])^2) / abs(sum(w))^2
```

- `S` 是单边 PSD；`Q` 是每 bin 功率，当前原型的公式对应 `Q`。
- `T` 是 coherent-gain 标定的 squared magnitude spectrum；孤立、落在 bin 中心且远离 DC/Nyquist 的音调，峰值可近似其 RMS²。离 bin 中心的 scalloping 与窗主瓣仍需记录。
- `T/S = Fs*sum(w²)/abs(sum(w))²`，即等效噪声带宽 ENBW。对大 N Hann，约为 `1.5*df`。

这三者不能混用。直接比较不同 N 的 `max(S)`，音调会受频率分辨率影响；对 `T` 在整个带内求和，也不能再直接称为 band power。若采用 band peak，须把聚合名称、单位及固定显示参考一起写进记录。

带内能量使用物理频带与 FFT bin 频率单元的交叠比例 `a[b,k]`：

```text
Pband[b] = sum_k(a[b,k] * Q[k])
meanPSD[b] = Pband[b] / (highHz[b] - lowHz[b])
tonePeak[b] = max calibrated/interpolated T within the band
```

前两者分别回答“这段频率里有多少能量”和“单位带宽平均能量有多大”；最后一个回答“最强音调分量多突出”。不存在一个标量能让三者对所有音调和噪声同时相等。公平对照应固定定义和显示参考，报告相对变化，不能给每种方法分别按整曲最高值归一化。

比较窗长时保持每声道 FFT 后功率平均；不能顺便换为先 `(L+R)/2` 再 FFT。做前者时，等幅反相声道仍保留能量；后者会相消。这是输入定义变化，应另做实验。audioMotion 的 Web Audio 分析还涉及规范要求的 mono down-mix，不能把其 FFT 数值直接对齐当前的 stereo power。[Web Audio down-mix][web-audio-mix]

frequency weighting 如给定幅度增益 `g(f)`，对功率应乘 `g²`；如给定 `W(f)` dB，对 PSD/功率乘 `10^(W/10)`。不要将 amplitude gain 原样乘入功率，导致补偿只有一半的 dB 值。

## 6. 长窗不能由快起跳自动补偿

在 44.1 kHz 下，仅由 N/Fs 推导：

| 真实窗长 | bin 间隔 | 窗跨度 | 半窗跨度 |
|---|---:|---:|---:|
| 2048 | 21.53 Hz | 46.44 ms | 23.22 ms |
| 4096 | 10.77 Hz | 92.88 ms | 46.44 ms |
| 8192 | 5.38 Hz | 185.76 ms | 92.88 ms |

对历史滑窗中的 Hann，一个刚到达窗尾的瞬态会被很小的窗权重压低；孤立脉冲走到窗中部时权重才最大。因此半窗跨度是解释瞬态响应的一项尺度，**不能称为所有音乐信号统一的固定延迟**。新音高、短鼓声和持续音的响应会不同。

即使共同重音检测保留短包络，`fastAccent * longShape` 也只能及时抬起当前已经知道的谱形。如果新音符的频率还没进入长窗的显著部分，抬起的可能是上一音符的谱形。只确认 trigger 轨迹不变，尚不足以宣称整体响应不变。

现有 64 个 40–12000 Hz log bands 在 55 Hz 附近宽约 4.9 Hz；8192 的 bin 间隔仍约 5.4 Hz，而且 Hann 还有主瓣宽度。增加真实窗长有用，但不能承诺每个低频柱因此独立；zero-padding 或边界插值更不能做此保证。

## 7. 可实施的实验接口与顺序

以下为基于上述事实提出的本项目实验方案，尚无“已证实更好”的结论。

```cpp
struct SpectrumPlane {
    int fftSize;
    double endTimeSeconds;
    double validHistorySeconds;
    BandPower power;
};

struct MotionControl {
    double endTimeSeconds;
    double shortEnergy;
    double lowEnergy;
    double accent;
    double continuousLevel;
};
```

分析数据与控制轨迹按同一个已收到的 sample counter 标记窗尾时间。启动期使用一致的零填充策略并记录有效历史；不要用每帧有效样本数重新放大长窗，也不要把长窗输出回填到窗中心时间。

1. **先只换真实窗长。** 同步运行 2048/4096/8192，保持物理 band 边界、功率定义、空间核、输入适应、共同控制、动作和显示参考一致。共同控制必须由同一份短包络计算一次，传给所有分支；不要让新分析器按长 FFT 的 RMS 重新控制它。先观察主峰分布、低频重复柱和新音高起跳的代价。
2. **再单独换聚合。** 在选定 N 下比较 band energy、mean PSD、tone peak。频率范围、坐标、weighting 与空间核不变；如需不同单位的参考常量，使用明确的固定换算并记录，不按片段峰高自动调齐。
3. **最后做双谱形融合。** 保留短谱形以展示新到达的频带，长谱形用于稳定低频音调。可先尝试只在低频交叉渐变的静态多分辨率，或 onset 后以短谱形起步、因果地渐变到长谱形。后者仍可能带来旧音残留、重复放大或谱峰移动，必须逐 hop 比较；不能将两路直接相加而不处理同一持续音被重复计入的问题。

每次至少记录原始短/长 band power、融合权重、共同控制、最终谱形与输出柱高。使用当前视频的同一段音乐，比较新峰首次出现、达峰和回落的时间以及峰间分离。若长窗的清晰度收益只出现在静态图，而实际重音变钝，应在对照页直接保留这个结果，不用平移视频或音轨消除代价。

## 一手来源

[am-defaults]: https://github.com/hvianna/audioMotion-analyzer/blob/bd226d1331316319583b9a56207b86c6f3c8fea5/src/audioMotion-analyzer.js#L83-L138
[am-boundaries]: https://github.com/hvianna/audioMotion-analyzer/blob/bd226d1331316319583b9a56207b86c6f3c8fea5/src/audioMotion-analyzer.js#L1333-L1362
[am-aggregate]: https://github.com/hvianna/audioMotion-analyzer/blob/bd226d1331316319583b9a56207b86c6f3c8fea5/src/audioMotion-analyzer.js#L2155-L2188
[am-weighting]: https://github.com/hvianna/audioMotion-analyzer/blob/bd226d1331316319583b9a56207b86c6f3c8fea5/src/audioMotion-analyzer.js#L1897-L1933
[am-scales]: https://github.com/hvianna/audioMotion-analyzer/blob/bd226d1331316319583b9a56207b86c6f3c8fea5/src/audioMotion-analyzer.js#L2473-L2495
[am-normalize]: https://github.com/hvianna/audioMotion-analyzer/blob/bd226d1331316319583b9a56207b86c6f3c8fea5/src/audioMotion-analyzer.js#L2577-L2596
[am-smoothing]: https://github.com/hvianna/audioMotion-analyzer/blob/bd226d1331316319583b9a56207b86c6f3c8fea5/src/audioMotion-analyzer.js#L715-L721
[cava-windows]: https://github.com/karlstav/cava/blob/5eb61ec68fbd26e729069e9f14d1e8bb31af1bc4/cavacore.c#L43-L140
[cava-bands]: https://github.com/karlstav/cava/blob/5eb61ec68fbd26e729069e9f14d1e8bb31af1bc4/cavacore.c#L192-L290
[cava-input]: https://github.com/karlstav/cava/blob/5eb61ec68fbd26e729069e9f14d1e8bb31af1bc4/cavacore.c#L316-L389
[cava-eq]: https://github.com/karlstav/cava/blob/5eb61ec68fbd26e729069e9f14d1e8bb31af1bc4/cavacore.c#L292-L309
[cava-aggregate]: https://github.com/karlstav/cava/blob/5eb61ec68fbd26e729069e9f14d1e8bb31af1bc4/cavacore.c#L391-L435
[cava-response]: https://github.com/karlstav/cava/blob/5eb61ec68fbd26e729069e9f14d1e8bb31af1bc4/cavacore.c#L439-L491
[gist-frame]: https://github.com/adamstark/Gist/blob/d6a921b3cd3a642123767a7c27699ac160fe8fd1/src/Gist.cpp#L95-L117
[gist-size]: https://github.com/adamstark/Gist/blob/d6a921b3cd3a642123767a7c27699ac160fe8fd1/src/Gist.cpp#L52-L68
[gist-rms]: https://github.com/adamstark/Gist/blob/d6a921b3cd3a642123767a7c27699ac160fe8fd1/src/CoreTimeDomainFeatures.cpp#L33-L46
[gist-accessors]: https://github.com/adamstark/Gist/blob/d6a921b3cd3a642123767a7c27699ac160fe8fd1/src/Gist.cpp#L128-L130
[gist-onsets]: https://github.com/adamstark/Gist/blob/d6a921b3cd3a642123767a7c27699ac160fe8fd1/src/OnsetDetectionFunction.cpp#L63-L133
[gist-magnitude]: https://github.com/adamstark/Gist/blob/d6a921b3cd3a642123767a7c27699ac160fe8fd1/src/Gist.cpp#L357-L361
[web-audio]: https://www.w3.org/TR/webaudio-1.0/#fft-windowing-and-smoothing-over-time
[web-audio-mix]: https://www.w3.org/TR/webaudio-1.0/#time-domain-down-mixing
[fftw]: https://www.fftw.org/fftw3_doc/The-1d-Real_002ddata-DFT.html
[periodogram]: https://docs.scipy.org/doc/scipy/reference/generated/scipy.signal.periodogram.html
