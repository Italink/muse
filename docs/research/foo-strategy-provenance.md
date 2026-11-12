# foo_vis 变窗策略的来源与依据

原型与实验脚本已从当前构建移除；本页相关源码和命令对应[清理前快照](https://github.com/Italink/SpectrumEngine/tree/a38de3ce71ef12f4610f02fe5b1fd16cb4b4a45e)。当前入口与迁移见[仓库清理](../design/repository-cleanup.md)。

核查日期：2026-11-12。本文回答当前“变窗 · 重叠覆盖”的来源，区分作者归属、通用理论和本项目适配；不修改已确认算法。

## 直接来源：作者链已明确

`foo_vis_spectrum_analyzer` 固定版本 `69d221d32772a5d07270230e9163c623fc5f930e` 的 `CQTAnalyzer.cpp` 文件头明确写有 “Based on TF3RDL's Constant-Q analyzer”，并链接到 TF3RDL 的 CodePen。README 也将这个 Web 项目列为组件的来源，并在 Credits 中感谢 TF3RDL 的帮助及 FFT/CQT、SWIFT、Analog-style 三个项目。因此可以确认 **TF3RDL 的 Web 实现 → foo_vis 的 C++ 实现 → 本项目借鉴** 这一直接来源链。[CQT 文件头及实现](https://github.com/stuerp/foo_vis_spectrum_analyzer/blob/69d221d32772a5d07270230e9163c623fc5f930e/Analyzers/CQTAnalyzer.cpp#L1-L140)、[README 及 Credits](https://github.com/stuerp/foo_vis_spectrum_analyzer/blob/69d221d32772a5d07270230e9163c623fc5f930e/README.md#L131-L158)

TF3RDL 的原始页面中，`cqt()` 对每个频带计算带宽和观察时长，再进行加窗 Goertzel 递推，用窗权重总和标定幅度。foo_vis 中能核对到相同的规则：

```text
bandwidth = abs(highHz - lowHz) + (Fs / frameCount) * bandwidthOffset
duration = min(1 / bandwidth, frameCount / Fs)
windowSamples ≈ duration * Fs
```

这证明“按频带带宽分配不同窗长”来自已有可检查的分析器实现。CodePen 是可变页面，本轮核查的是访问当时的 `cqt()`；foo_vis 则用上述 commit 固定证据。[TF3RDL 原始 FFT/CQT 实现](https://codepen.io/TF3RDL/pen/poQJwRW)、[foo_vis 对应实现](https://github.com/stuerp/foo_vis_spectrum_analyzer/blob/69d221d32772a5d07270230e9163c623fc5f930e/Analyzers/CQTAnalyzer.cpp#L25-L130)

## 理论依据：Constant-Q 与时间—频率分辨率

Judith C. Brown 的论文 *Calculation of a constant Q spectral transform*，JASA 89(1), 425–434 (1991)，讨论了中心频率与分辨率之比保持不变的频谱分析，以及它对音乐中几何间隔频率的适应性。论文是这类分析的理论依据；本轮没有发现 foo_vis 作者直接声明其 Goertzel 工程实现逐项照搬了这篇论文。[MIT Media Lab 的论文摘要](https://www.media.mit.edu/publications/calculation-of-a-constant-q-spectral-transform/)、[论文 DOI](https://doi.org/10.1121/1.400476)

按相同比例划分频带时，带宽随中心频率增加。结合有限窗分析中“更长观察时间提供更细频率分辨率”的关系，可得到窗长约与带宽成反比：低频用长窗，高频用短窗。这一关系允许低频保留更多上下文、高频保留更细时间变化，同时必须付出时间定位与频率定位的取舍。MathWorks 的官方 CQT 说明明确列出低频频率分辨率更细、高频时间分辨率更细，以及时间—频率不确定性约束。[官方理论说明](https://www.mathworks.com/help/wavelet/gs/non-stationary-gabor-frames.html)

这里的推断是：不同频带拥有不同分析记忆，局部声音先后建立、退出时，其谱峰和峰簇可能出现更丰富的消长。理论说明这种机制为何成立，**没有证明 CQT 必然比 STFT 更有节奏，也没有证明参照 AE 视频采用该算法**。

## Brown–Puckette 是相关的另一条实现路线

Brown 与 Miller S. Puckette 在 1992 年提出用预计算核将 DFT 转成 CQT，以利用 FFT 的效率。foo_vis 当前将 Brown–Puckette 映射放在 `FFTAnalyzer::MapCoefficientsUsingBP()`，而独立的 `CQTAnalyzer` 走逐频带 Goertzel；TF3RDL 页面也分别提供 `cqt()` 和 `bpCQT()`。因此不能用历史记录里的 Brown–Puckette 名称，将当前 Goertzel 分支说成该论文的精确移植。[MIT 的 1992 年论文摘要](https://www.media.mit.edu/publications/an-efficient-algorithm-for-the-calculation-of-a-constant-q-transform/)、[foo_vis 两种分派](https://github.com/stuerp/foo_vis_spectrum_analyzer/blob/69d221d32772a5d07270230e9163c623fc5f930e/Analyzers/Analysis.cpp#L756-L791)、[FFT 中的 BP 路径](https://github.com/stuerp/foo_vis_spectrum_analyzer/blob/69d221d32772a5d07270230e9163c623fc5f930e/Analyzers/FFTAnalyzer.cpp#L312-L374)

## 本项目做了哪些适配

当前主方案保留带宽决定窗长的思路，并采用因果末端取窗、逐声道分析后平均功率、RMS 音调标定，关闭主分支额外的统一长回落。最短 `2 * hop` 的 Hann 覆盖下限也是本项目增加的约束：避免高频短窗短于分析间隔，导致两次读取之间的瞬态被遗漏或严重减弱。默认 hop 为 256 samples，故下限为 512 samples。[本项目实现](https://github.com/Italink/SpectrumEngine/blob/a38de3ce71ef12f4610f02fe5b1fd16cb4b4a45e/Demo/SpectrumMotionPrototype/CausalToneBank.h)、[第七轮实施记录](../design/spectrum-rhythm-iteration7.md)

该覆盖约束有采样覆盖的工程理由，但不是从 foo_vis 原样抄来的参数，也不等于已经满足严格的 COLA 或完美重建条件。本项目只提取幅度供绘制，并不重建波形；有限历史、额外带宽项和最短窗截限也使它不应被描述为全频段严格恒定 Q 的标准 CQT。主观效果的证据来自同一素材的受控对照与用户确认；其适用性仍需在其他音乐上观察，不能由来源或算法名代替验证。
