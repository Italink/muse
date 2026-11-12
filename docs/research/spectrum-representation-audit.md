# 频谱表示审计：哪些处理会改变重音与主峰

原型与实验脚本已从当前构建移除；本页相关源码和命令对应[清理前快照](https://github.com/Italink/SpectrumEngine/tree/a38de3ce71ef12f4610f02fe5b1fd16cb4b4a45e)。当前入口与迁移见[仓库清理](../design/repository-cleanup.md)。

研究日期：2026-11-11。审计基线为 `2e554c6`。唯一素材是 [YouTube cT2nu16IB3g](https://www.youtube.com/watch?v=cT2nu16IB3g)，本文没有加入其他 case，没有改算法或根据视频逐帧拟合柱高。

随后进行的起跳/谱形消融、当前素材声道测量与连续幅度候选见[第五轮记录](../design/spectrum-rhythm-iteration5.md)。下文代码性质仍以审计基线为准。

**仍有遗漏：第四轮验证了共同动作，但尚未控制共同动作前面的频谱表示。** 逐帧全谱峰值归一化、35/160 ms 谱形跟随、单一动作与谱形相乘，会丢掉或弱化部分局部强弱信息；2048 点 FFT 与 64 个 log 频带的组合，也没有提供 64 份独立的低频信息。声道混合、带宽积分、幅度标度和坐标选择都可能改变哪个峰成为视觉主角。这些是当前代码能确认的性质，尚不能归因于参照视频的 AE 内部实现。

## 1. 实际审计的是哪条路径

网页使用的采集器设置见 [rhythm-motion-capture.cpp](https://github.com/Italink/SpectrumEngine/blob/a38de3ce71ef12f4610f02fe5b1fd16cb4b4a45e/docs/research/experiments/rhythm-motion-capture.cpp)：`FFT2048`、`hop256`、64 bands、40–12000 Hz、log frequency、`peakWidth=1.5`、`contrast=1.2`、`coupling=0.85`、`releaseMs=180`。不要拿头文件中另一组 shape-study 默认值代替这里的运行设置。

核心实现见 [MotionAnalyser.cpp](https://github.com/Italink/SpectrumEngine/blob/a38de3ce71ef12f4610f02fe5b1fd16cb4b4a45e/Demo/SpectrumMotionPrototype/MotionAnalyser.cpp) 的 `configure()`、`updateKernel()`、`analyseRhythm()`、`analyse()` 和 `push()`。基线的共同动作路径可写为：

```text
per-channel FFT -> mean channel power -> band power integration
M[i] = sqrt(P[i]) * gain / 0.16
S[i] = max_j(exp(-0.5*((i-j)/1.5)^2) * M[j])
R[i] = clamp(S[i] / max(max_j(S[j]), 0.025), 0, 1)^1.2
Q[i] = asymmetric EMA(R[i], attack=35ms, release=160ms)
H[i] = 0.15 * baseline[i] + 0.85 * Q[i] * positive(commonMotion)
```

共同事件使用短包络；谱形仍来自约 46.44 ms 的 Hann 窗。这是两条不同时间响应的乘积，不能因共同事件更快就认为显示的新频率峰也立即跟上。

## 2. 结论分类

| 因素 | 代码能够确认的影响 | 定性 |
| --- | --- | --- |
| 单帧全谱 max 归一化 | 全谱共同放大时，相对谱形不变；一个强峰上升还能压低其他未变化峰的相对权重 | 有意解耦，但有信息损失，不是数值 bug |
| 谱形 35/160 ms 跟随 | 新频率峰上升较慢，旧峰保留较久；与短促共同动作相乘可能错开主要动作时段 | 尚未做独立对照的设计取舍 |
| 一个共同动作乘整条谱形 | 强调协调运动；共同检测漏掉的局部新音只剩少量 baseline，持续峰会被其他音的事件重新带起 | 结构性限制，不是实现遗漏一个乘号 |
| `sqrt(power)` 后做 1.2 次幂 | 主要是 amplitude 标度；同一 band 内等效约为 `power^0.6`，不是 linear power | 合理映射，不能称为平方能量型强弱对比 |
| log 频带积分功率 | 宽带累积更多 bin；平坦 PSD 下高频宽带比低频窄带高 | 真实 band energy，不是忘了求平均的 bug |
| log 坐标与以“柱”为单位的核 | 相同音程接近相同宽度；相同 Hz 间隔在高频处更近，核的 Hz 宽度随频率增大 | 合理坐标，但会改变峰群地位和可见分离度 |
| FFT2048 的低频分辨率 | 很多低频 bands 共用同一 FFT bin；Hann 主瓣又使一个音占多个 bin | 参数能力边界，不是增加柱数能补救 |
| 各声道功率平均 | 保留反相成分；与先混为 mono 再 FFT 的频谱可以不同 | 合理 stereo 能量定义，尚未核准输入链是否与参照相同 |
| FFTW 复数与单边标定 | 使用 `r2c` 的 real/imag，非 DC/Nyquist 乘 2，除以 `N*sum(window^2)` | 本路径未发现旧版本那类实虚部或二倍频率错误 |

## 3. 逐帧归一化与共同动作可能抵消什么

当全谱最大值高于 `0.025` 时，所有 `S[i]` 同乘正增益 `g`，比值 `S[i]/max(S)` 严格不变。音乐整体力度因此由共同动作和 baseline 承担，不能再从 `Q[i]` 恢复。

这不只是全局音量适应。若一个持续峰 A 没变，而另一个峰 B 成为更高的全谱最大值，A 的相对高度会下降。反过来，最强峰减弱时，其他仍存在的弱峰相对变高。该效果可能制造跨音色的“竞争”，也可能抹平用户期望看到的主次变化；是否出现在当前音乐的关键段落仍需测量，不能仅凭公式宣布观感问题已经定位。

`0.025` 下限只限制低电平时的过度提升，没有保留正常电平下的绝对力度。`contrast=1.2` 压低相对弱峰，但不恢复已除掉的全谱强弱。

共同部分 `Q[i,t]*E[t]` 在一个短时谱形基本不变的片段里接近一份固定空间轮廓乘一个标量。它有利于齐跳，也会压缩不同频区独立的节奏自由度：

- 某个新旋律音没有触发共同事件时，它在这条分支中没有独立的大动作入口。
- 共同事件发生时，此前持续的音也会一起动，未必正是该次声音强调的频区。
- 当前另有局部事件模型，但共同输出没有混入该模型的局部冲击，只混入 `0.15*baseline`。不能说同时计算局部事件就已保留了局部重音。

公开 AE JSX 确实有用共同 Main Amplitude 调制多份频谱 Maximum Height 的实现；它还保留各谱自身的瞬时细节。该事实支持共同调制这种机制存在，不支持“所有谱形都应该先每帧归一化并慢跟随”。[JSX 源码][ae-jsx]

## 4. 慢谱形会与短动作错开

代码的 EMA 参数是时间常数。对于理想的固定阶跃，35 ms 上升在 35 ms 到达约 63.2%，到达 90% 约需 80.6 ms；160 ms 下降在 100 ms 后仍保留约 53.5%。这些数值由 `exp(-dt/tau)` 直接推出，不是实测的音画延迟。

如果共同动作在新音发声后很快起跳，而该音原先不存在，新峰的 `Q[i]` 此时仍小，可能错过动作最有力的部分。若旧音已结束，160 ms 的形状尾部又可能被下一次共同动作重新抬起。这与用户说的“只是跟随频谱”相关：动作虽然独立，决定动作分布的谱形还可能是滞后的混合。

本实现的谱形还经过后向 Hann 窗。窗跨度、EMA 时间常数、spring 达峰时间不能直接相加成精确延迟；频率内容、包络和触发相位都会影响最终高度。应逐层记录原始 band amplitude、`R`、`Q`、共同事件和显示高度，查清新峰究竟在哪一层变钝。

Web Audio 的一手规范也将 window、FFT、magnitude 时间平滑和 dB 映射列为不同步骤；它说明“有 smoothing”不足以确定时间行为，不能把其他库的 `smoothing=.5` 换算成这里的 0.5 秒。[Web Audio][web-audio]

## 5. 功率积分正确，但不是唯一的峰表示

当前每个 FFT bin 的值为：

```text
P[k] = oneSided[k] * mean_channel(|FFT(x*w)[k]|^2)
       / (N * sum(w^2))
bandPower[i] = sum_k(P[k] * overlapFraction[i,k])
```

FFTW 的 r2c 输出未经归一化；代码采用的单边因子与窗能量标定可对应为 periodogram PSD 乘 `df` 后的每 bin 功率。通过 Parseval 展开，全谱功率和等于各声道 `sum((x*w)^2)/sum(w^2)` 的平均，是窗加权 mean-square。它与短 hop 的未加窗 RMS 不必逐点相等。此处没有证据再沿用旧引擎 FFT 解码错误的结论。[FFTW][fftw]、[SciPy 标度说明][periodogram]

但 band power、每 Hz 的平均 PSD、带内最高峰不是同一描述：

| 聚合 | 表达什么 | 对谱形的典型作用 |
| --- | --- | --- |
| `sum(binPower*overlap)` | 该 band 的总功率 | 对宽带、多成分或噪声更敏感 |
| `bandPower / bandwidthHz` | 该 band 的平均 PSD | 去掉平坦噪声因带宽变大而增长的趋势；不再表示总能量 |
| 经窗标定的带内 peak magnitude | 该 band 中最突出的窄带峰 | 强调局部音调；会忽略弱成分的累积 |

64 个 log 频带的带宽随频率增加。在平坦 PSD 的数学条件下，band power 正比于带宽，开平方后正比于带宽平方根。若只把 log 改为 linear，积分范围也随之变化，峰高变化不只来自“横轴更像视频”。窄带纯音还受 Hann 泄漏、落在 band 边缘的位置影响，不能把上面的平坦 PSD 规律直接套成所有音乐的固定 EQ。

一手实现存在不同选择：audioMotion 在频带边界插值后取带内最大值，另有频率 weighting；CAVA 的 linear 路径对 bin magnitude 累加并含 bin 数及频率补偿。二者证明聚合/补偿值得独立比较，没有证明当前功率积分算错。[audioMotion 聚合][am-bars]、[CAVA 频带与 EQ][cava-bands]

当前共同谱形用 amplitude ratio 的 1.2 次幂。例如 band power 相差 100 倍，对应 amplitude ratio 0.1，再映射为约 0.063，而直接 power ratio 为 0.01。power 会更强调强峰、压低弱峰；dB 通常让更多弱成分显现。它们改变视觉动态范围，不自动提供更好的事件选择。比较时应固定一个全段显示增益并报告 clipping，不能让每帧 max 把待比较的力度再次消掉。

## 6. 2048 FFT 与低频 log bands 的信息量不匹配

对当前 44100 Hz 音轨，代码参数直接得到：

| 项目 | 数值 |
| --- | --- |
| FFT 窗跨度 | 46.44 ms |
| hop | 5.80 ms |
| bin 中心间距 `fs/N` | 21.53 Hz |
| 55 Hz 在一个窗中的周期数 | 2.55 |
| 55 Hz 所在 band | 约 52.26–57.13 Hz，宽 4.87 Hz |
| 110 Hz 所在 band | 约 106.61–116.55 Hz，宽 9.94 Hz |
| 495 Hz 所在 band | 约 485.07–530.28 Hz，宽 45.21 Hz |
| 990 Hz 所在 band | 约 989.56–1081.80 Hz，宽 92.24 Hz |

55 Hz 周围的若干 bands 窄于一个 bin。代码把同一 bin 的功率按频率重叠比例分摊，并没有估计该 bin 内的多个独立声音。因此邻柱可能出现高度相关的变化；它们可以有不同系数，但不包含独立的低频分析信息。对此继续增加柱数，或者做空间插值，增加的是画面采样点。

Hann 还具有比一个 bin 更宽的主瓣。按大 N 的近似，其零点到零点跨度约四个 bin，即本设置约 86.1 Hz；这不是分辨两个任意音乐成分的硬阈值，但足以说明 4.9 Hz 宽 band 不等于 4.9 Hz 分辨能力。增大真实输入窗长可提高频率分辨能力，同时增加谱形的时间跨度；单纯 zero-padding 只加密同一窗的频率取样。[频率中心定义][fftfreq]、[window 与频谱说明][spectral-analysis]

较长窗不必用于共同 onset：第四轮已经有独立短包络。可让音调谱形与节奏触发各自承担不同时间尺度，但是否需要 4096 或 8192，应在当前视频上测量，而非笼统认为 FFT 越大越好。

## 7. 坐标、邻峰传播与频率 weighting

当前核是 `max_j(weight[i,j]*M[j])`，不是卷积平均。强峰向邻柱传播，弱峰容易被强峰的肩部覆盖；它不会把音频能量守恒地分散。`peakWidth=1.5` 的单位是柱，在 log 轴上约为恒定音程宽度。只计算这层核的 FWHM，55/495/990 Hz 处约为 17.4/156.5/312.9 Hz；实际输出还叠有 FFT 主瓣和 band 聚合。这些数值由坐标与 Gaussian 公式推出，并非视频峰宽测量。

在 log 坐标上，495 与 990 Hz 大约隔 7.78 柱，55 与 110 Hz 也约隔 7.78 柱。相同 Hz 宽度在高频处则更拥挤。若视频中的空间结构不同，合理候选包括显示范围、linear/log 坐标、分频权重和最大包络核；不能只增加共同动作振幅期待主峰关系自行纠正。

专业工具也将此层独立暴露：Sound Keys 文档明确区分统一 Scale、频率响应宽度 Q，以及 Sub Base/Base/Mid/Treble 各区域增益；audioMotion 把频率 weighting 放在柱值聚合前。[Sound Keys][sound-keys]、[audioMotion][am-bars]

因此“低音最大却没有成为参照画面中的最高峰”不能立即认定输入或算法错误。可能是 weighting、声道混合、频率坐标或源音频不同。A-weighting 等响度相关权重也不是通用音乐可视化答案；先核准峰与频率的对应，再决定是否要稳定、明确的频率权重。

## 8. 声道混合是输入定义，不是小细节

当前实现对左右声道分别 FFT 后平均功率，短包络也平均各声道平方值。与先取 `M=(L+R)/2` 的 mono 分析相比：

```text
stereoPower = (|L|^2 + |R|^2) / 2
monoPower = |(L+R)/2|^2
          = (|L|^2 + |R|^2 + 2*Re(L*conj(R))) / 4
```

在相同幅度、相同相位时两者相等；反相时 mono 可以抵消，而平均功率仍保留。这是由公式确定的区别，本次审计未测量当前素材在特定频率的左右声道相位，因此没有认定 55 Hz 或其他峰实际发生相消。

Web Audio AnalyserNode 的规范明确先 down-mix 为 mono 再进行频域分析，stereo 到 mono 的 speaker 规则是 `0.5*(L+R)`。因此不同分析器即便 FFT 大小相同，也可能因声道定义不同而显示不同峰。[Web Audio down-mixing][web-audio-mix]

Adobe 公开 Audio Spectrum 文档说明频率范围、bands、Maximum Height、Audio Duration 和 Audio Offset，但没有提供足够细节确定上述声道算式、FFT、归一化、幅度映射或事件模型。文档还说明该效果默认使用源素材，某些音频处理需预合成后才进入分析。必须保持这项边界，不能把 Web Audio 的行为直接归给 AE。[Adobe][adobe]

## 9. 三个可分离的最小实验

共同要求：只用当前视频；保留旧输出；冻结相同的共同事件/动作轨迹用于谱形比较；不匹配原视频逐帧柱高；固定显示高度标定，记录每层数值并同步回放。下列每项先单独执行，不同时改坐标、EQ、弹簧和阈值。

1. **声道实验**：仅将各声道功率平均替换为先 `0.5*(L+R)` 再 FFT。比较原始频率峰排序、55/110/495/990 Hz 附近的 band amplitude 与主峰位置；同时记录左右互谱或相关性。这个实验回答输入定义是否改变了主角，不能单凭更像视频就判定 mono 更正确。
2. **归一化实验**：同一份 `S[i]`、同一 35/160 ms 谱形跟随和共同动作，比较逐帧 max 分母与只由过去更新的慢参考分母。慢参考须先固定时间常数和输入电平目标，不采用整曲最大值。观察稳定音是否被另一峰压低、新局部重音的强弱是否保留、密集段是否持续挂高。它验证信息是否在逐帧归一化处丢失；35/160 ms 的独立对照应在此之后单独做。
3. **分辨率实验**：仅将谱形真实窗长设为 2048/4096/8192，固定 40–12000 Hz 的物理 band 边界、相同空间核、功率标定、共同事件和动作。比较低频柱的独立信息、峰排序、音高变化与实际峰值时序。增大 FFT 后如发生峰形/响应变化，要分别报告，不能只挑静态更细的一帧。

若这些实验没有解释主要差距，下一项应是把同一份物理频率特征只作 linear/log 显示重采样，再单独比较带宽积分、PSD 或 peak；直接同时改范围、坐标和聚合，无法确认改善来自哪一层。

目前最可靠的方向是先厘清“哪个声音成为哪些峰、局部重音在哪层丢失”，再选择共同/分组动作比例。已有弹性响应不能替代这一层验证；原型峰谷比变小也不能证明节奏感已经接近参照。

## 一手来源

[fftw]: https://www.fftw.org/fftw3_doc/The-1d-Real_002ddata-DFT.html
[periodogram]: https://docs.scipy.org/doc/scipy/reference/generated/scipy.signal.periodogram.html
[fftfreq]: https://docs.scipy.org/doc/scipy/reference/generated/scipy.fft.fftfreq.html
[spectral-analysis]: https://docs.scipy.org/doc/scipy/tutorial/signal.html#spectral-analysis
[web-audio]: https://www.w3.org/TR/webaudio-1.0/#fft-windowing-and-smoothing-over-time
[web-audio-mix]: https://www.w3.org/TR/webaudio-1.0/#down-mixing
[adobe]: https://helpx.adobe.com/after-effects/desktop/apply-effects-and-animation-presets/list-of-effects/generate-effects.html
[sound-keys]: https://help.maxon.net/rg/en-us/Content/html/07-Sound-Keys-spectrum-adjustment.html
[am-bars]: https://github.com/hvianna/audioMotion-analyzer/blob/bd226d1331316319583b9a56207b86c6f3c8fea5/src/audioMotion-analyzer.js#L2155-L2226
[cava-bands]: https://github.com/karlstav/cava/blob/5eb61ec68fbd26e729069e9f14d1e8bb31af1bc4/cavacore.c#L188-L443
[ae-jsx]: https://github.com/justixas-git/after-effects-audio-visualizer-script/blob/56a6db308aa9b78ac1422ca1ca28402d643dc72e/Audio_Visualisation.jsx#L94-L125
