# 频谱本体的流动：audioMotion 与连续滤波器组核查

原型与实验脚本已从当前构建移除；本页相关源码和命令对应[清理前快照](https://github.com/Italink/SpectrumEngine/tree/a38de3ce71ef12f4610f02fe5b1fd16cb4b4a45e)。当前入口与迁移见[仓库清理](../design/repository-cleanup.md)。

日期：2026-11-12。问题是谱峰、峰簇怎样随音乐生长、消退并产生位置变化；不把峰值标记、背景反馈或画布横移统称为频谱本体流动。本文只核查一手源码并提出实验，不修改算法，不按当前歌曲的音高、BPM、时间点或画面柱高调参。

## 1. 维护状态与固定版本

| 项目 | 本次核查版本与近期证据 | 维护状态的解释 |
|---|---|---|
| [audioMotion-analyzer][am-repo] | `bd226d1331316319583b9a56207b86c6f3c8fea5`，2026-01-09；release 4.5.4 同日；默认分支最新记录仍是该 commit | GitHub API 的 `archived=false`；`pushed_at=2026-07-19`，但不能把 push 元数据当作 7 月有分析代码更新。它是成熟、当年仍有 release 的实现，不能称为最近一个月高频开发 |
| [foo_vis_spectrum_analyzer][foo-repo] | `69d221d32772a5d07270230e9163c623fc5f930e`，2026-10-11；latest release 跳转 `v0.13.0.0`；非 merge 的 [a68ecb1][foo-recent] 在同日改动 Analysis、UIElementRendering、Graph 等实际代码 | 仓库页面嵌入元数据 `isArchived=false`，近一个月有实质代码变更，适合作为仍在维护的原生实现样本 |

audioMotion 的日期来自公开 API 与本地 git；foo_vis 的 API 查询遇到限流，改用公开仓库页面、release 跳转和 git 历史核对。所有后文源码链接固定到以上版本。源码缓存位于 ignored 的 `build/research/`，本文没有编译或主观评价这两个库的实际音乐效果。

## 2. 首先区分四种运动

1. **真实峰位变化**：声音中的频率随时间变化，分析能分辨并显示这种变化。
2. **局部峰簇消长**：不同声部、谐波或相邻频带在不同时间增长、衰减，使视觉重心迁移；频带中心本身可以完全固定。
3. **历史图形移动**：将旧帧按时间平移、旋转或反馈；有流动外观，但显示位置不再只表示当前频率。
4. **峰值标记运动**：柱顶帽或包络保持后下落；它可以很活跃，而当前柱体仍只是局部频谱响应。

本次两个谱体实现没有显示必须先估计 BPM 或建立跨帧 peak identity 才能获得前两类变化的证据。在所核查的谱体路径中，频带坐标固定，局部分析值连续变化。它们说明值得研究“每个频带怎样听和怎样记忆”，不能据此认定参照 AE 视频采用了同一个算法。

## 3. audioMotion：局部频谱响应与峰帽严格分工

### 3.1 当前柱体来自当前局部值

`_calcBars()` 给每条柱保存固定 `posX`、频率边界及 FFT bin 的插值比例。`_draw()` 每帧读取 `getFloatFrequencyData()`，对边界插值及带内 FFT bins 取最大值，映射高度后直接写入 `bar.value[channel]`。[频带边界][am-bands]、[柱体与峰帽][am-body]

```text
bandDb = max(interpolatedLowEdge, interpolatedHighEdge, interiorBins)
height = normalizeUsingFixedDbRange(bandDb)
```

频率坐标支持 log、Bark、Mel、linear；这影响各物理频率在屏幕上的间距，不会替音频创造滑音。[坐标][am-scales] 图形模式用当前点连线，所读路径没有跨帧追踪峰的位置，也没有让峰沿横轴自由运动的状态变量。[绘制][am-lines]

`_normalizedB()` 默认使用固定 min/max dB；linear amplitude 模式另有幂函数 boost。默认值为 FFT8192、`smoothing=.5`、`minDecibels=-85`、`maxDecibels=-25`、weighting none。[默认值][am-defaults]、[幅度映射][am-normalize] 显示映射会决定小峰是否可见及强峰是否饱和，但它与横向峰移动是不同职责。

### 3.2 gravity 主要作用于峰值标记

代码先更新当前 `bar.value`，再独立维护 `bar.peak`、`hold`、`alpha`。保持结束后，peak 根据带重力项的递推下落或淡出；遇到新的更高柱体时再抬起峰帽。[柱体与峰帽][am-body] 因而“audioMotion 有 gravity”不能推出其全部谱体用了弹性动力学。

`smoothing` 直接设置 Web Audio `smoothingTimeConstant`。[setter][am-smoothing] 它属于 AnalyserNode 的谱幅递推，不能把系数 .5 直接解释成 0.5 秒 release，也不是音频 hop 独立的 attack/release 参数。该库在 rAF 中读谱，主机并未在源码中暴露与本项目 `MotionHop=256` 相同的自定义分析调度；比较时需要规范层面的窗和更新时间边界，不能仅对齐 `fftSize`。

单声道布局直接进入一个 AnalyserNode，双声道布局经 splitter 分别分析；这与“先分别算各声道功率再平均”不是统一的输入定义。[声道路由][am-channels] 不应把立体声聚合变化混入流动实验。

**启示**：先检查每个频带是否保留了自己的生长与消退。一个没有独立 onset detector 的局部谱体实现仍能显示声部交替；增加共同节奏事件，并不能保证增强这种空间变化。

## 4. foo_vis：更值得验证的是不同频带拥有不同分析时标

该组件同时实现 FFT、CQT、SWIFT 和 Analog-style，并把分析、幅度映射、时间平滑、峰帽和几何绘制分开。[分析分派][foo-dispatch] 默认是 FFT，不是默认就打开下述所有特殊路线。[参数][foo-state]

### 4.1 SWIFT 是逐样本、跨调用保存状态的复数谐振器组

`swift_analyzer_t::Initialize()` 为每个固定频带生成角频率和衰减；`AnalyzeSamples()` 对每个新样本更新复数状态，并可级联多个相同阶段。`Values[]` 保存于 analyzer 对象中，不是每次调用清空。[SWIFT][foo-swift]

令 `B_b=abs(Hi_b-Lo_b)`（Hz），`eta=IIRBandwidth`，`T=TimeResolution`（ms）：

```text
omega_b = 2*pi*f_b/Fs
r_b = exp(-(4*B_b*eta + 2000/T)/Fs)
z_b[n] = r_b*exp(i*omega_b)*z_b[n-1] + (1-r_b)*u_b[n]
```

第一级的 `u=x`，后续级的 `u` 是前一级复数输出。源码以 x/y 分量实现上述旋转。每个调用块内取最后一级状态模平方的最大值，最后开平方；因此它输出的是**块内峰值**，不只是块末状态模。[SWIFT][foo-swift]

这条 SWIFT 初始化公式始终包含 T 项；不能把 Analog-style 分支中 `ConstantQ` 开关取消 T 项的行为误套到它身上。

由公式直接推导，单级自由衰减的时间常数为：

```text
tau_b = 1 / (4*B_b*eta + 2000/T) seconds
```

log 或 octave bands 的带宽通常随中心频率增长，因此较高频带可以有更短记忆，较低频带保留更长状态。多个频带接收到新的音符时，其建立与退出时间不完全相同；这与把每个 band 都过同一条 6 ms attack / 160 ms release 有结构性差别。它提供一种有声学依据的局部时空消长机制，**不代表峰中心被人为平移，也不保证主观上更有节奏**。

代价同样明确：带宽越窄，状态建立和消退越慢；增加级联阶数还会进一步延迟响应。用一个与歌曲无关的 12 bands/octave 例子，100 Hz 与 1 kHz 的 band 宽约为 5.78 Hz 和 57.77 Hz；取源码中存在的 `eta=1`、`T=600ms` 时，单级 tau 约为 37.8 ms 和 4.27 ms。四级复数 pole 在共振附近的群延迟约为 151 ms 和 17 ms。这是根据 pole 推导的尺度，不是用户素材的端到端测量，不能当作实时播放延迟保证。

### 4.2 Analog-style 是级联 biquad bandpass

`analog_style_analyzer_t` 逐样本更新每个 band 的 biquad 延迟状态。每级系数相同，源码明确指出它并非 Butterworth/Bessel，而是这种特定级联方式。[Analog-style][foo-analog]

```text
BW_b = abs(Hi_b-Lo_b)*eta + 1000/T_ms
Q_b = f_b/BW_b * prewarpFactor / bandwidthCompensation
```

`ConstantQ=true` 时令 `T=infinity`，去掉额外带宽项；可选 `bandwidthCompensation=sqrt(order)` 和预畸变补偿。默认参数包含 order4、IIRBandwidth1、TimeResolution600、ConstantQ true、bandwidth compensation true，但这些只是该组件的工程默认值。[参数][foo-state]

每个 band 的输出同样取调用块内的最大绝对值；滤波器状态跨块保留。分析器自己的 poles 已经带有频率相关的建立、衰减与振铃，再额外叠加统一长 release，可能把局部变化重新拖慢。这应单独验证，不能直接把另一库的整包参数搬来。

### 4.3 CQT 在这里是变窗 Goertzel bank，不是以上持续 IIR

`cqt_analyzer_t::AnalyzeSamples()` 在每次提供的输入窗中，按各 band 的带宽选择不同观察长度，逐 band 重算加窗 Goertzel 系数；f1/f2 每个 band 重置。[CQT][foo-cqt]

```text
df = Fs/frameCount
BW_b = abs(Hi_b-Lo_b) + df*CQTBandwidthOffset
duration_b = min(1/BW_b, frameCount/Fs)
```

然后可按频率选择下采样步长，以 window sum 标定输出模值。默认 `CQTBandwidthOffset=1`、`CQTAlignment=1`，后者让每个 band 取所给输入窗的较新部分。[CQT][foo-cqt]、[参数][foo-state]

因此此前“CQT 看起来更像节奏”的反馈，至少有一条具体的通用解释值得检验：**不只是频率轴不同，它可能给不同频带分配了不同的观察长度。** 短窗中的高频新成分与较长记忆的低频谱形结合，可以产生不同的局部消长；这仍有时间—频率分辨率代价，没有证明 CQT 必然比 STFT 更适合节奏。

这个代码里的 Goertzel 输出、SWIFT 输出、FFT coherent-gain 输出也不能直接当作相同的带内 RMS 能量。比较前应针对选择的 amplitude/power 定义标定，而不是给每行按当前峰拉满。

### 4.4 主机如何喂数据决定是否因果、是否重复计算

`UIElementRendering.cpp::ProcessAudio()` 对 SWIFT/Analog-style 只取上次播放位置到当前播放位置的新增样本，匹配持续状态滤波器；FFT/CQT 则取一个重叠观察窗。[输入调度][foo-host]

FFT/CQT 的主机窗口还有独立 `ReactionAlignment`：

```text
start = playbackTime - windowSize*(0.5 + ReactionAlignment)
```

默认值为 .25，故整个窗的末端位于播放时刻之后 .25 个窗长。播放器可能有相应音频缓冲；本项目只依赖过去样本，不能复制这个取窗设置来伪造及时响应。CQT 内部的 alignment 与这个主机对齐是两层不同设置。[输入调度][foo-host]、[参数][foo-state]

持续 IIR 路径按新增样本推进没有上述重叠窗问题；但其“块内 max”又会造成与调用块长相关的隐含保持时间。移植时应固定音频 hop，并明确取块末状态还是块内峰值，不能把浏览器 rAF 间隔当成滤波器时钟。

另外，这三个原生分析分支都调用基类 `Downmix()`，将选中声道的样本做幅度平均。[原生声道处理][foo-downmix] 本项目既有的每声道分析后平均功率规则应保持独立，不能为了换分析器顺便引入相位抵消差异。

## 5. 几何曲线和 Peak smoothing 也应分开看

foo_vis 的 `CreateGeometryPointsFromAmplitude()` 给各 band 固定横向节点，再从 `fb.Value` 或 `fb.PeakValue` 生成 y，之后构建 Bezier spline；没有跨时间插值峰身份。[几何][foo-geometry]

其普通 smoothing 有三种：不平滑、EMA、即时抬升加乘法衰减：

```text
average: value = factor*oldValue + (1-factor)*scaledAmplitude
peak:    value = max(factor*oldValue, scaledAmplitude)
```

这两条作用于频谱本体。`UpdatePeakValues()` 另维护峰帽的 hold、fall rate、fade，不应混成同一层运动。[谱体平滑][foo-smoothing]、[峰值标记][foo-peaks] coefficient factor 是每次处理调用的比例，不能直接抄成以秒为单位的物理参数。幅度标度另由固定 dB 范围或 n-th-root gamma 控制。[幅度][foo-amplitude]

曲线插值能使当前相邻点形成连续轮廓，旧峰淡出和新峰成长看起来会更连续；它本身不创造真实音高变化。若借鉴，先只替换柱/线几何，保持全部数据相同，才能评价外观贡献。

## 6. 对当前原型的直接诊断

依据当前 [MotionAnalyser.cpp](https://github.com/Italink/SpectrumEngine/blob/a38de3ce71ef12f4610f02fe5b1fd16cb4b4a45e/Demo/SpectrumMotionPrototype/MotionAnalyser.cpp) 的实现，存在四个与曲目无关的限制：

- **共同包络不提供横向自由度。** 除底层外，`height_b≈shape_b*commonMotion`。正的共同标量只能改变整体尺度；各 band 的相对比例由 shape 决定。新增全局 novelty 能补充起跳，却不会自行移动谱峰。底层混合可改变相对比例，但不能替代局部频谱时序。
- **长而相同的谱形记忆可能留下旧峰。** 当前 fast/raw shape 都使用 6 ms attack、160 ms release；旧音退出 100 ms 后仍保留约 53.5% 的指数记忆。新峰建立时旧峰可能仍然明显，音符交替被表现为叠加和齐跳。它是否过长要实验判断，不能先认定某个更短值最佳。
- **max-Gaussian 是最大包络，不是守恒扩散或峰跟踪。** 每处由最强的邻域来源决定；核较宽时，多柱可能共享同一个来源。两个来源的强弱交替会更换 winner，不能把它称为在频率轴上追踪同一个移动峰。
- **固定 64 log bands 是有限的位置刻度。** band 的物理中心固定；细微移动若落在同一个 band 内，主要只改高度。增加显示柱数仍受短 FFT 的真实分辨率限制，不能靠插值宣称新增音高信息。

这些限制支持深入比较“局部频带时标和局部时间响应”，而不是继续只增加共同动作的幅度。它们不是对当前参考视频的 AE 内部机制证明。

## 7. 最小、可解释的下一步消融

**先比较局部时间响应。** 保持同一 C++ 短窗 band 输出、频率坐标、幅度标定、空间核和绘制；只对照统一 attack/release、局部 peak follower、较短局部 release。共同包络保留独立开关。观察旧峰退出、新峰进入和连续重音，不能用更高柱体作胜负指标。

**再比较分析时标。** 为避免把 band power integration 与单频 Goertzel 模值混为一项变化，可以在同一个 Goertzel 分支内先实现两种规则：所有 band 固定观察长度，与同一 band 中心/同一 Hann/同一 coherent-gain 标定下的 bandwidth-dependent 观察长度。这样只替换观察长度规则；其频率分辨率随时间窗改变，是该规则不可避免的代价，需要同时报告。旧 FFT 保留为外部基线，但不把跨 backend 的全部差异称为单变量消融。

**持续滤波器组作为另一条独立候选。** 统一按音频 hop 推进每声道状态，再按明确的功率规则聚合；保留滤波器组的局部响应，先关闭额外长 release 与共同事件调制。另记录不同带宽/阶数造成的上升、衰减和群延迟，避免把分析器的振铃误称为音乐节奏。

这些实验不需要选择该曲的特定频点，不改变原视频音画偏移，不读取未来样本，也无需在网站加入其他音乐 case。性质检查可以使用数学输入验证因果性、固定增益一致性、稳态幅度标定和连续音频 chunk 分割的一致性。真正“听起来与看起来更有流动感”仍需用同一音乐比较，不能由库的维护热度或算法名称直接推断。

## 一手来源

[am-repo]: https://github.com/hvianna/audioMotion-analyzer
[am-defaults]: https://github.com/hvianna/audioMotion-analyzer/blob/bd226d1331316319583b9a56207b86c6f3c8fea5/src/audioMotion-analyzer.js#L80-L136
[am-channels]: https://github.com/hvianna/audioMotion-analyzer/blob/bd226d1331316319583b9a56207b86c6f3c8fea5/src/audioMotion-analyzer.js#L269-L301
[am-bands]: https://github.com/hvianna/audioMotion-analyzer/blob/bd226d1331316319583b9a56207b86c6f3c8fea5/src/audioMotion-analyzer.js#L1310-L1497
[am-body]: https://github.com/hvianna/audioMotion-analyzer/blob/bd226d1331316319583b9a56207b86c6f3c8fea5/src/audioMotion-analyzer.js#L2153-L2226
[am-lines]: https://github.com/hvianna/audioMotion-analyzer/blob/bd226d1331316319583b9a56207b86c6f3c8fea5/src/audioMotion-analyzer.js#L2227-L2264
[am-scales]: https://github.com/hvianna/audioMotion-analyzer/blob/bd226d1331316319583b9a56207b86c6f3c8fea5/src/audioMotion-analyzer.js#L2475-L2487
[am-normalize]: https://github.com/hvianna/audioMotion-analyzer/blob/bd226d1331316319583b9a56207b86c6f3c8fea5/src/audioMotion-analyzer.js#L2580-L2599
[am-smoothing]: https://github.com/hvianna/audioMotion-analyzer/blob/bd226d1331316319583b9a56207b86c6f3c8fea5/src/audioMotion-analyzer.js#L715-L721
[foo-repo]: https://github.com/stuerp/foo_vis_spectrum_analyzer
[foo-recent]: https://github.com/stuerp/foo_vis_spectrum_analyzer/commit/a68ecb180863ebc8e00142d21f9f136683cfaba7
[foo-dispatch]: https://github.com/stuerp/foo_vis_spectrum_analyzer/blob/69d221d32772a5d07270230e9163c623fc5f930e/Analyzers/Analysis.cpp#L756-L845
[foo-state]: https://github.com/stuerp/foo_vis_spectrum_analyzer/blob/69d221d32772a5d07270230e9163c623fc5f930e/State.cpp#L56-L146
[foo-swift]: https://github.com/stuerp/foo_vis_spectrum_analyzer/blob/69d221d32772a5d07270230e9163c623fc5f930e/Analyzers/SWIFTAnalyzer.cpp#L21-L100
[foo-analog]: https://github.com/stuerp/foo_vis_spectrum_analyzer/blob/69d221d32772a5d07270230e9163c623fc5f930e/Analyzers/AnalogStyleAnalyzer.cpp#L21-L109
[foo-cqt]: https://github.com/stuerp/foo_vis_spectrum_analyzer/blob/69d221d32772a5d07270230e9163c623fc5f930e/Analyzers/CQTAnalyzer.cpp#L18-L152
[foo-host]: https://github.com/stuerp/foo_vis_spectrum_analyzer/blob/69d221d32772a5d07270230e9163c623fc5f930e/UIElementRendering.cpp#L194-L249
[foo-downmix]: https://github.com/stuerp/foo_vis_spectrum_analyzer/blob/69d221d32772a5d07270230e9163c623fc5f930e/Analyzers/Analyzer.h#L44-L76
[foo-geometry]: https://github.com/stuerp/foo_vis_spectrum_analyzer/blob/69d221d32772a5d07270230e9163c623fc5f930e/Visuals/Spectrum/Spectrum.cpp#L1034-L1140
[foo-smoothing]: https://github.com/stuerp/foo_vis_spectrum_analyzer/blob/69d221d32772a5d07270230e9163c623fc5f930e/Analyzers/Analysis.cpp#L989-L1012
[foo-peaks]: https://github.com/stuerp/foo_vis_spectrum_analyzer/blob/69d221d32772a5d07270230e9163c623fc5f930e/Analyzers/Analysis.cpp#L235-L344
[foo-amplitude]: https://github.com/stuerp/foo_vis_spectrum_analyzer/blob/69d221d32772a5d07270230e9163c623fc5f930e/Visuals/GraphOptions.cpp#L64-L84
