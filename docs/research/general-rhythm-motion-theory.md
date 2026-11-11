# 音乐谱体节奏感的通用模型与验证边界

日期：2026-11-11。本轮转向统一处理规律，不使用某首曲目的频点、BPM、画面时间或目标柱高调参。本文给出可独立核查的 DSP 与动作模型，并区分已有方法、数学推导和本项目设计假设；不据此声称复现 AE 的内部算法。

## 1. 应研究的是三个不同问题

“跟着音乐动”至少包含三个映射：

```text
audio -> spectral/energy representation
representation + history -> novelty and relative strength
control + motion state -> displayed height
```

频谱能量描述当前声音；novelty 描述相对历史有什么新变化；运动模型决定视觉如何起落。三者可以使用不同时间尺度。一个持续音可以保持很高的频谱，同时有很低的 novelty；一记轻声新音可以在总体能量变化不大时产生明显谱变化；一个弹簧可以把准确检测到的重音延后显示峰值。这些都不是针对某一首音乐的例外。

统一算法的目标可以是增益一致性、因果性、稳定时间尺度、保留相对强弱和允许重复重音，不能把所有音乐都转换成同一种均匀跳动。**onset、Accent、beat 和 BPM 不是同一个量。** 目前没有本文所引来源证明一个特定 novelty＋动作组合对所有音乐都具有最佳主观动感。

## 2. Envelope follower：先定义时间和单位

对非负输入 `u[n]`，一个 attack/release follower 可以写成：

```text
tau = tauAttack if u[n] > e[n-1] else tauRelease
alpha = exp(-dt / tau)
e[n] = alpha * e[n-1] + (1-alpha) * u[n]
```

若 `u=abs(x)`，这是 rectified amplitude envelope；若 `u=x²`，先跟随平方值、最后开平方，是一种 RMS envelope。JUCE 的 BallisticsFilter 有这两条路径，并根据输入与历史值的大小选择 attack/release 系数。[JUCE 源码][juce-src] 官方也明确其适用于动态处理、envelope follower 和数据可视化。[JUCE 文档][juce-doc]

这里将 `tau` 定义为一阶时间常数：恒定目标下经过 `tau`，误差减为 `exp(-1)`；从零上升约达到目标的 63.2%。**不同库的“attack=若干 ms”未必采用这一口径。** 例如 JUCE 8.0.6 的系数包含 `2*pi`，不能直接抄它的毫秒值并宣称与上式时间常数相等。[JUCE 源码，L66–75、L95–126][juce-src]

上式在每段目标恒定时可以按任意 `dt` 精确推进；若一帧期间存在目标变化，仍需按音频 hop 或输入事件划分更新。把显示从 30 fps 改到 120 fps 时重新采样控制量，不等于保持了同一输入。

Envelope follower 是记忆当前强度的工具，不会自行知道哪些声部是主拍，也不会从持续响音中自动生成重复重音。

## 3. 快慢包络：提取相对突增，不把“差”误称为尺度不变

让同一个 `u` 分别进入快、慢 follower，得到 `F` 和 `S`，`tauFast < tauSlow`。快速上涨时 `F>S`，稳态时二者趋于相同。

最直接的 transient signal 是：

```text
D = max(0, F-S)
```

它抑制稳态背景，但**本身不对增益保持不变**：若对整段输入及历史乘常量增益 `g`，amplitude envelope 的 `D` 乘 `abs(g)`，energy envelope 的 `D` 乘 `g²`。

若希望控制量表达相对突增，可用：

```text
R = max(0, (F-S) / (S+epsilon))
N_E = max(0, log((F+epsilon)/(S+epsilon)))
```

当 `epsilon=0`、`S>0`，且所有状态按相同增益初始化时，分子分母的共同标度严格抵消。固定 `epsilon` 的版本只在远高于该下限时近似不变；静音附近需要有效的下限与 gate，不能靠极小分母把底噪变成巨大重音。

SPL 官方 Transient Designer 将 transient 的 attack 与 sustain 分开控制，说明其 DET 使用 differential envelopes，并强调 level-independent 的处理。[SPL 官方][spl] 这支持研究“变化相对背景”的分工，**没有公开足够公式让本项目把上述简单比值认作 SPL 的实际电路或完整算法**。

以上比值和不变性为数学推导。实际选择 fast/slow 时间尺度是设计问题：慢参考太快会吃掉较慢的起音，太慢会把渐强长时间当作突增；包络负向恢复又会影响下一记轻重音的相对幅度。长 release 还会让密集重音之间来不及恢复。

另一条原则是把“是否出现新变化”和“有多强”分开保存。若一旦触发就把所有事件幅度设为 1，算法即使检测正确，也会丢掉轻重层级；若比值压缩很早饱和，强弱也会趋同。

## 4. 谱变化：补充总能量检测，并处理持续音的频率摆动

普通 spectral flux 对正向谱变化求和：

```text
N_S[n] = sum_b max(0, A[b,n] - A[b,n-lag])
```

总能量近似不变但音符/音色变化时，这个量仍可能增大。然而 vibrato 使同一持续峰在频率方向移动，也会制造正差。

SuperFlux 的核心改进是在 log frequency 表示中，用**历史帧邻频最大值**作为差分参考，减少这类假事件；原论文 Eq.(1)、(4)、(5)、(6) 分别定义 spectral flux、log filtered spectrum、maximum filter 和最终 novelty。[SuperFlux 原论文][superflux-paper] 作者参考实现 `_superflux_diff_spec()` 位于 L385–414，`superflux()` 位于 L470–485。[作者实现][superflux-code]

可抽象为：

```text
N_S[n] = mean_b max(0, L[b,n] - max_{j in neighborhood(b)} L[j,n-lag])
```

librosa 的官方 onset_strength 文档也直接给出这个结构，默认输入为 log-power Mel spectrogram。[librosa][librosa] 这里的邻频 max 用于历史参考，不表示先把当前谱峰整体抹宽。

该方法仍有边界：邻域过宽可能压掉靠近旧音高的新音；tremolo 是幅度变化，不能因抑制了 vibrato 就称为也解决了 tremolo；混合声部、软起音和连续音高变化仍需要判断。平均聚合还会使少量局部变化被大量无变化频带稀释。邻域应按频率表示的物理含义定义，不能从某个柱数直接复制到另一套 bands。

### 4.1 log 不自动意味着输入增益无关

若 `L=log(A)`，对所有当前及历史 `A` 乘固定 `g>0`，log 谱增加相同常量 `log(g)`；差分与邻频 max 的共同常量可以抵消。

但原 SuperFlux 使用的 `log(1+A)` 并非严格齐次，静音和低电平区域尤其不同。这是压缩函数的性质，不能把“用了 log”直接当作严格尺度不变的证明。[原论文 Eq.(4)][superflux-paper]

本项目可以验证一种带相对下限的候选，而非冒称现成 SuperFlux：

```text
L[b,n] = log(A[b,n] + epsilonRelative * B[n])
```

`B[n]` 为慢速 amplitude reference。若 `A`、`B` 及初始化状态均随固定 `g` 缩放，括号内整体乘 `g`，上述谱差分严格不变。若再加固定绝对噪声门限，则尺度不变只在门限以上成立。`B=0` 的全静音状态需要显式返回零，不能计算 `log(0)`。

不能先将每帧频谱除以该帧的 `max(A)` 再希望它同时保留整体重音强弱：此分母正好除去了同帧的共同幅度尺度，还会让一个峰变强时压低其他未变化的峰。慢速输入适应与逐帧峰值归一化承担的是不同目的。

### 4.2 因果 novelty 与已确认的局部峰不同

当前帧的正差可以立即得到，但要确认它是时间局部最大值，通常需要看到后续值；严格因果版本须接受首次越阈触发、历史局部最大条件或明确报告的确认延迟。作者实现区分 online/offline；online 会将 peak-picking 的 post windows 设为零，且整段音频 normalization 会切换为 offline。[作者实现 L518–560、L684–691、L815–820][superflux-code]

本项目可以用只依赖历史的均值/离散程度构建阈值，必须说明是新增选择：

```text
threshold[n] = meanPast[n] + k * deviationPast[n]
activation[n] = max(0, novelty[n] - threshold[n])
```

统计量只用当前检测前的历史状态，检测后再更新；静音期间需要稳定的下限。refractory 与 hysteresis 能抑制一次起音的多次报告，也会压掉间距过近的真实重音，不能用某首歌的拍间隔设硬上限。

## 5. Compression 决定视觉层级，不创造新的节奏信息

以下是传递函数的直接推导。令已做固定参考或慢参考标定的非负幅度为 `a`。

| 映射 | 对相对强弱的影响 | 对节奏检测的边界 |
|---|---|---|
| `a` | 保留 amplitude 比例 | 无历史记忆，不识别新重音 |
| `a²` | 弱成分相对更低，强弱对比增加 | 可能令强低频主导，不等于更准确的 Accent |
| `a^gamma`, `0<gamma<1` | 压缩比值，抬显弱成分 | 也会抬高底噪与持续背景，减小峰谷对比 |
| `a^gamma`, `gamma>1` | 扩大相对对比 | 容易丢弱音，增益或 clipping 可掩盖差异 |
| `log(1+k*a)` | 低值近似线性，高值逐渐压缩 | `k` 与输入参考共同决定有效工作区 |
| `a/(a+c)` | 有界 soft saturation | 越接近上界，新增强度越难表现 |

例如 `a1/a2=r` 时，幂映射后的比值为 `r^gamma`。小于 1 的幂并不是“加强重音”的通用方法；它提升弱值可见度，也会让强弱更接近。单调函数不会改变静态排序，但会改变视觉对比、门限以上的时长和 clipping；对已经平滑的量做非线性，也不同于先非线性再平滑。

如果将 novelty 压缩为有界 activation，可以使用 `1-exp(-k*novelty)`；`k` 决定饱和速度。它只是可测的显示映射候选，没有来源证明这个具体曲线符合所有音乐的主观重音。

## 6. Spring：解析推进与重触发是两项独立决定

对相对平衡点的位移 `x`，标准阻尼系统为：

```text
x'' + 2*zeta*omega*x' + omega²*x = 0
```

Juckett 给出了欠阻尼、临界阻尼和过阻尼的完整解析更新及源码，目的之一是让运动不依赖显示帧率。[Juckett][spring] 对 `0<=zeta<1`，设 `a=zeta*omega`、`wd=omega*sqrt(1-zeta²)`、`c=cos(wd*dt)`、`s=sin(wd*dt)`，其矩阵可以写成：

```text
x1 = exp(-a*dt) * ((c+a*s/wd)*x0 + s/wd*v0)
v1 = exp(-a*dt) * (-omega²*s/wd*x0 + (c-a*s/wd)*v0)
```

参数恒定、期间无输入时，推进 `dt1` 再推进 `dt2`，应等于一次推进 `dt1+dt2`。临界阻尼附近须使用对应极限公式，避免 `wd` 近零造成数值问题。若输入目标或重音在帧内变化，需要分段推进到实际事件时间；闭式解不能修正被渲染帧率漏采的音频事件。

### 6.1 速度冲击必然需要一段时间才达峰

若重音仅将速度增加 `J`，初始 `x=0`，之后自由回落，则：

```text
x(t) = J/wd * exp(-a*t) * sin(wd*t)
tPeak = atan(wd/a)/wd
```

`a=0` 时采用极限 `pi/(2*wd)`。这说明纯速度激励的显示峰值有内生迟后，与选用了什么音乐无关。更大 `J` 改高度，不改变这个模型的理论达峰时间。若希望快速扩张而保留弹性收尾，起跳段与回落段可以分开设计，而非不断加大 kick。

### 6.2 连续重音要明确采用哪种策略

| 重触发方式 | 连续重音的行为 | 必须验证的代价 |
|---|---|---|
| `v += J` | 线性叠加；保留旧速度和相位 | 新 kick 可能先抵消旧的下降速度，或积累成很大运动 |
| 增加位移，保留速度 | 当下已有高度变化 | 位移不连续，密集重音可能堆高 |
| 将位移抬到事件目标，并清零/限制速度 | 起跳更可控 | 弱事件可能不能超过当前高度，事件强弱关系改变 |
| 按最新事件重启动作核 | 不无限累积旧动作 | 打断旧动作，可能跳变；弱事件可能替换强尾部 |
| 将所有事件核相加 | 明确的卷积和叠加模型 | 欠阻尼核含负瓣，存在相位抵消；正核也会随事件密度积累 |
| 取事件核最大值 | 不把持续尾部无限相加 | 非线性且可能有斜率折点，较弱事件可能不可见 |

这些差异由状态更新规则直接决定，不能只以 spring 的 `frequency/damping` 参数描述。显示端的 hard clipping 也会让不同大事件都顶满，掩盖重触发失败；应保存未 clipping 的状态和饱和比例。

Dan Ebberts 的 Audio Trigger 示例将音量越阈作为动作触发，再按“距最近触发的时间”运行衰减正弦。这是一手的 AE 表达式做法，证明事件与动画可以分离，但只是该作者的图层动作，不是 Adobe Audio Spectrum 的内部证据。[Audio Trigger][audio-trigger]

### 6.3 Ballistic falloff 与反弹不同

从峰高 `H` 静止下落、加速度为 `g` 时，单次 ballistic falloff 是：

```text
y(t) = max(0, H - 0.5*g*t²)
tGround = sqrt(2*H/g)
```

它从峰顶先慢后快；在 `g` 固定时，高峰天然需要更久才能落地。若改用 `H*max(0,1-(t/T)²)`，所有峰同一时长落地，但等效加速度随 H 改变。两者都是可定义的视觉规则，不能把参数相同视作行为相同。指数 release 则按相同相对比例衰减，没有这种恒定加速度。

欠阻尼是恢复力产生的振荡；碰撞反弹需要落地后改变速度及能量。Ebberts 专门区分二者：overshoot 可用衰减正弦，bounce 是逐次变化的抛物线。[Bounce 与 Overshoot][bounce] 将高度取 `abs()` 或直接夹到零也会改变原物理模型。

## 7. 最小通用候选：连续谱体＋相对变化强调

以下是**本项目建议验证的组合假设**，不是某个来源的完整既有算法，也不指定针对特定曲目的常量。

1. 以固定 audio hop 接收各声道样本；声道分别分析后按明确的功率规则聚合。短能量包络与显示谱形分别保存，不让显示窗长决定重音检测时标。
2. 同时计算 `N_E` 和带历史邻频参考的 `N_S`。先保留两项独立记录，再以固定、公开的权重组合；不同聚合值必须有可比较的标度。不要把它们直接称为 beat truth。
3. 用慢速 amplitude reference `B` 保持整体输入增益的可比性；用同一 B 标定各 band，保留局部强弱。`B` 不使用全曲最大值，也不每帧除以当帧谱峰。
4. 用 `q_b = phi(A_b / B)` 表示连续谱体，用 `a = psi(novelty)` 表示相对变化强调；二者都保留原始未压缩记录。一个最小候选是：

```text
target[b] = q[b] * (bedWeight + accentWeight * a)
height[b] = AttackRelease(target[b], dt)
```

5. 先使用单位明确定义的一阶 attack/release；之后只替换回落/重触发模块，对比 spring 与 ballistic。不要同时重设输入增益、频带和动作核，以免无法解释改善来源。

`bedWeight>0` 让持续音和漏检局部音仍可见；共同 `a` 产生跨 band 的 Coordinated Motion，而各 band 的 `q_b` 保留差异。共同强调过强可能让局部细节退化，或让所有声部对每个事件都动；按频组或局部 novelty 分配强调是下一层假设，不应先按音乐类型写例外。新谱形若受长窗压低，快动作仍不能凭空知道新音高，参见 [频率表示研究](frequency-pipeline-sources.md)。

上述乘法只是一个最小可消融候选。应与“只有连续谱体”和“只有事件驱动”同时比较；没有证据可以预先指定其为最后赢家。

## 8. 不依赖某一首音乐的可测性质

不新增网站音频 case。实现验证可先直接针对控制量和状态方程进行，再在同一既有素材上试听；以下指标不要求以原视频的柱高为目标。

| 性质 | 如何验证 | 不能过度解释之处 |
|---|---|---|
| 固定输入增益一致性 | 对任意同一输入连同历史乘多个常量 g，比较 novelty、事件及标定后输出；记录 gate/clipping 区域 | 不要求绝对静音门限以下仍严格相同 |
| 持续音不制造假重音 | 直接给检测模块恒定能量与恒定谱，检查收敛后 novelty 为零 | 合成的理想稳态不包含音乐颤音等复杂性 |
| 新局部变化仍可见 | 在总能量基本不变的控制输入中移动/新增谱分量，分别检查 N_E 和 N_S | 邻频 max 范围会影响能否分辨相邻音 |
| 强弱层级 | 保持前置背景相同，改变单次突增幅度；记录原始、压缩后及最终峰高的单调性 | 饱和与重触发状态会让弱事件不可见 |
| 密集重复响应 | 改变事件间隔及强弱顺序，检查合并、抑制、累积和反相抵消 | 不将某个固定 refractory 当通用节奏模型 |
| 时间一致性 | 同一音频控制轨迹用不同渲染 dt 读取；固定事件时间并分段解析推进 | 不允许换帧率时重新检测而漏掉事件 |
| 因果性 | 截断输入尾部重跑，已经输出的过去控制及柱高应相同 | 整曲 normalization、centered windows 或回填会失败 |
| 可解释延迟 | 分别记录输入可观测时刻、检测报告、动作开始、显示峰值 | 不能只报告 trigger 延迟而省掉动作/谱形延迟 |

本轮仅对文中公式做过独立浮点计算：同一自由 spring 状态分 7 段推进与一次推进，最大差约 `4.86e-17`；energy ratio 和带相对下限的 log 谱差在常量增益变化下，最大数值差分别约 `2.22e-16`、`8.88e-16`。这验证的是公式性质，不是音乐识别率或主观动感，也不是现有原型已经满足这些条件的证明。

一个根本限制是可辨识性：对音频本身，真实演奏渐强和播放器增益 `g(t)` 的变化都可能表现为幅度乘法。没有额外元数据，算法不能保证把前者保留、后者完全消除。慢速适应选择了一个时间尺度上的折中，应公开这个选择。

## 9. Adobe 官方参数说明的边界

Adobe 官方 Audio Spectrum 文档确认：[Generate effects / Audio Spectrum][adobe]

| 参数 | 官方定义对应的职责 |
|---|---|
| Start/End Frequency | 显示的最低/最高频率 |
| Frequency Bands | 将显示频率分成多少个频带 |
| Maximum Height | 显示频率的最大像素高度 |
| Audio Duration | 用来计算 spectrum 的音频时长，单位 ms |
| Audio Offset | 读取音频的时间偏移，单位 ms |
| Duration Averaging | 通过频率平均减少随机变化 |
| Softness | 柱带的羽化或模糊外观 |

这些定义不公开 FFT/hop、窗的时间位置、频带边界、幅度标度、平均核、onset、BPM 或弹簧。`Audio Duration` 不能直接当作 attack/release，`Audio Offset` 也不是实时算法的无代价延迟补偿。官方还说明 source footage 的音频 levels/effects 等并非默认直接进入该效果，处理后音频可能需要 precompose。[同页][adobe]

因此可借鉴 AE 的职责拆分、借鉴公开表达式的触发动画，同时继续以通用性质验证本项目；不能宣称“AE 使用的就是当前某个 novelty 或 spring 算法”。

## 一手来源与定位

- JUCE 8.0.6 `juce_BallisticsFilter.cpp`：L66–75 为系数口径，L95–126 为 peak/RMS 与递推；官方类文档说明用途。
- Böck / Widmer，DAFx-13，*Maximum Filter Vibrato Suppression for Onset Detection*：§2、Eq.(1)、(4)–(6)；作者参考实现固定到查询得到的 HEAD `0a85f898af69188324b649a4c640052a5443078e`。
- librosa 0.11.0 `onset_strength`：文档公式、`lag/max_size/center` 说明。
- SPL 官方 Transient Designer 4 Mk2：Transient Designing、Attack、Sustain、The Differential Envelope Technologie。
- Ryan Juckett，*Damped Springs*：方程推导与 `CalcDampedSpringMotionParams` / `UpdateDampedSpringMotion`。
- Dan Ebberts：*Audio Trigger* 与 *Realistic Bounce and Overshoot*，作者的 AE 表达式和机制说明。
- Adobe *Generate effects*：Audio Spectrum 参数段。

[juce-src]: https://github.com/juce-framework/JUCE/blob/8.0.6/modules/juce_dsp/processors/juce_BallisticsFilter.cpp#L66-L126
[juce-doc]: https://docs.juce.com/master/classjuce_1_1dsp_1_1BallisticsFilter.html
[spl]: https://spl.audio/en/spl-produkt/transient-designer-4-mk2/
[superflux-paper]: https://phenicx.upf.edu/system/files/publications/Boeck_DAFx-13.pdf
[superflux-code]: https://github.com/CPJKU/SuperFlux/blob/0a85f898af69188324b649a4c640052a5443078e/SuperFlux.py#L385-L414
[librosa]: https://librosa.org/doc/0.11.0/generated/librosa.onset.onset_strength.html
[spring]: https://www.ryanjuckett.com/damped-springs/
[audio-trigger]: https://www.motionscript.com/design-guide/audio-trigger.html
[bounce]: https://www.motionscript.com/articles/bounce-and-overshoot.html
[adobe]: https://helpx.adobe.com/after-effects/desktop/apply-effects-and-animation-presets/list-of-effects/generate-effects.html
