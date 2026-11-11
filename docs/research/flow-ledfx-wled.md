# LedFx 与 WLED：频谱活动、历史搬运与流动感

日期：2026-11-12。本文核查仍维护的开源实现，回答“为什么一组峰能生长、流动和消退”，不根据当前试听曲目的频点、BPM、时间点或目标柱高选参。研究对象包含 LED 渲染，其空间轴经常不是频率轴；不能把 LED 的移动图案认作 AE 频谱内部算法。

## 活跃性与固定版本

| 项目 | 本次源码版本 | 活跃性核查 |
|---|---|---|
| [LedFx](https://github.com/LedFx/LedFx) | `156bcb247ff5a7ff69826c7f6a98837a9a6a9ee0` | GitHub API 返回 `archived=false`，`pushed_at=2026-11-09T16:58:51Z`。HEAD 是依赖维护；2026-10-21 的 Hue/WebSocket 功能代码与 10-12 的音频时钟修复证明近期有实现工作，不能把 HEAD 日期冒称音频算法的最近修改日期。 |
| [WLED](https://github.com/wled/WLED) | `e7de33ab2b7578fcd90f155893a47a258e5c3978` | 原 `Aircoookie/WLED` 已重定向至 `wled/WLED`。API 返回 `archived=false`，`pushed_at=2026-11-09T22:02:41Z`。HEAD 是 checklist 文本；2026-11-06 的 PWM 修复涉及固件代码，11-04 有 audio-reactive 目录重命名。 |

可追溯的实现活动：[LedFx Hue 功能提交][lf-hue]、[LedFx 音频时钟提交][lf-clock]、[WLED PWM 提交][wl-pwm]。API 元数据与 shallow clone 缓存于本机 ignored 的 `build/research/flow-led/`；下文源码链接均固定到上述版本。这里证明项目仍维护，不保证列举的每个 effect 最近都有算法改动。

## 最有价值的发现：LedFx 保留逐频带的“新活动”

LedFx 的 `melbanks_filtered` **不是仅给每柱加 attack/release 的另一份音量曲线**。`Melbank.__call__()` 先计算 filterbank、作幂映射、全局增益与平滑，再维护每个频带自己的缓慢背景，最后输出当前值与该背景的差。[Melbank 处理][lf-mel-process]

其更新式由 `ExpFilter.update()` 决定：

```text
alpha = alphaRise if input > previous else alphaDecay
output = alpha * input + (1-alpha) * previous
```

在 `Melbank` 中，四组系数分别为：

| 状态 | rise alpha | decay alpha | 职责 |
|---|---:|---:|---|
| `mel_gain` | 0.99 | 0.01 | 跟随全局模糊谱峰，快速限制高峰、缓慢释放增益 |
| `mel_smoothing` | 0.99 | 0.7 | 当前频带幅度的轻度平滑 |
| `common_filter` | 0.01 | 0.99 | 每个频带的背景，缓慢追上新出现的高值，快速追随下降 |
| `diff_filter` | 0.99 | 0.15 | 每个频带背景差的快速出现与较慢退场 |

[系数与差分调用][lf-mel-process]、[递推实现][lf-exp]。

将进入背景差之前的频带向量记作 `b(t)`，其结构为：

```text
common[b] = AR(b[b], rise=.01, decay=.99)
activity[b] = AR(b[b] - common[b], rise=.99, decay=.15)
```

这里的 `common` 是一个逐频带数组，不是所有柱共用的一个平均值。某个频带刚出现时，其背景还低，activity 较高；声音稳定后，该频带背景逐渐追上，新活动消退；另一个频带此时出现，就在另一个位置形成活动峰。**保留变化发生的位置，可以形成峰簇之间的接力，而不必先把所有变化压成一个 scalar onset。**这是源码结构支持的机制解释，主观效果仍需试听。

源码此处没有显式 `max(0, difference)`，所以不能将它写成原版 half-wave detector。若本项目为柱高加入正向整流，应将其作为新的可消融选择。它也未在这里进行谱峰 identity matching 或估计多峰横向速度。[原始差分][lf-mel-process]

默认 audio `sample_rate=60` 指每秒分析回调数，实际 `MIC_RATE=30000`，hop 为 `MIC_RATE/sample_rate`。[配置][lf-config]、[pvoc 与 hop][lf-pvoc]。按 `tau=-1/(f_update*ln(1-alpha))` 换算，在稳定 60 Hz 回调下，common rise 的 `alpha=.01` 对应约 **1.658 s** 的一阶时间常数，diff release 的 `alpha=.15` 对应约 **102.55 ms**。这是公式推导，不是库显式定义的毫秒参数；实际回调率改变或出现调度波动时，固定系数不会自行保持相同秒数。移植到本项目 256-sample hop 时直接复制 alpha，会改变真实时间尺度。

`WavelengthAudioEffect.audio_data_updated()` 直接请求这条 `filtered=True` 的逐带 activity，再插值到 LED 数量；render 按 activity 调制 gradient。[Wavelength][lf-wavelength]、[频带选择和插值][lf-interpolate]。最终通用输出还可作 mirror 和 Gaussian blur。[空间处理][lf-output]。这条链有声学活动位置，也有显示插值与模糊，没有把整条谱以固定速度横移。

LedFx 的 `Energy` 则将低/中/高三段均值映射成三个不同长度，再对整组 RGB profile 作时间滤波。其生长的是三个能量区块，不是独立音高峰轨迹。[Energy][lf-energy]。这进一步说明其“整体在长出来”的形态来自选定的表示，而不能仅用“加大重音 gain”解释。

## LedFx Scroll：流动来自历史搬运

`Scroll.render()` 明确执行：

```text
pixels[speed:] = pixels[:-speed]
pixels *= decay
pixels[:speed] = lowColor*lowIntensity + midColor*midIntensity + highColor*highIntensity
```

低中高 intensity 来自三段 melbank 的最大值平方。[Scroll][lf-scroll]。横向位置在这里表示“注入后经过了多久”，不是 Hz；每一帧把旧图案向一侧搬运，当前声音从边界进入，历史逐渐消退。这会产生强烈连续流动，但不能将移动的色团解释为真实音高随时间移动。

`Scroll+` 把移速改为每秒设备宽度，保存 fractional pixel accumulator，再将整像素部分搬运；衰减使用 `clamp(1-dt*decay*3,0,1)`。[Scroll+][lf-scroll-plus]。它改进了按帧固定移动量的问题，但该线性 decay 并不严格满足任意 dt 分段一致。若本项目做独立历史流动实验，可以用 `exp(-dt/tau)` 和连续采样插值，明确标为视觉 history/advection。

这类 effect 的简单连续模型是：

```text
history(x,t+dt) = exp(-dt/tau) * history(x-v*dt,t)
boundary(t) = audioDerivedColorOrAmplitude(t)
```

该式是对搬运代码的抽象及本项目建议的时间一致形式，不是 LedFx 原始函数的精确重写。

## WLED：同一音频特征可以产生完全不同的运动

WLED 当前 audio-reactive 实现先得到 16 频带，进行频率补偿、AGC/手动增益、快升慢落和 log/linear/sqrt 映射，再交给 effect。[频带构造][wl-bands]、[postProcessFFTResults][wl-post]。可执行常量为 `SAMPLE_RATE=22050`、`samplesFFT=512`。[分析常量][wl-constants] 部分 `Freqwave` 说明还写着旧的 10240 Hz，不应将这些注释当作当前分析采样率。

`postProcessFFTResults` 的 rise 是 `new=.75*input+.25*old`，下降系数根据 `decayTime` 选择；只有 `limiterOn` 时 effect 使用 `fftAvg`，否则使用当前 `fftCalc`。它还有经验性的 pink correction 和分频段增益，不是物理 PSD 的统一标定。[后处理源码][wl-post]。这些处理影响哪些声音显著，不能整包复制后将变化都归因于时间运动。

| Effect | 源码实际做什么 | 移动的含义 |
|---|---|---|
| `Freqmap` | 读取 `FFT_MajorPeak`，以 log frequency 映射 LED 位置，按主峰 magnitude 点亮并淡出旧像素 | 位置确实受主峰频率控制，但只有一个主峰，没做多峰匹配；旧位置残影是显示记忆 |
| `Freqwave` | 主峰频率映射色相、volume 控制亮度；从中心注入颜色，再向两边逐像素搬运 | outward history，位置不再表达频率；色相才携带主频信息 |
| `Ripple Peak` | samplePeak 触发一个随机位置的 ripple，半径按状态递增、亮度减弱；主峰可决定颜色 | 音频负责触发，随机起点和传播半径是艺术动作 |
| `Noisemove` | 多个 FFT band 控制亮度，位置由随时间变化的 Perlin noise 决定，再淡出旧像素 | 运动路径由 noise 产生，频带能量只调制它 |
| `GEQ` | 16 band 映射各列柱高，另保存 previousBarHeight 下降作为 peak marker | 固定频率轴柱高与独立峰值标记；不是跨频带传播 |
| `PS GEQ 1D` | 各 FFT band 对应一个空间 emitter，按频带强度发射粒子，粒子拥有寿命、速度与 motion blur | 生长和消退是粒子生命周期；不是频谱本体的守真形变 |

对应固定源码：[Freqmap][wl-freqmap]、[Freqwave/Noisemove][wl-freqwave]、[Ripple Peak][wl-ripple]、[GEQ][wl-geq]、[PS GEQ 1D][wl-particle]。`Gravcenter` 还把总音量映射为从中心展开的长度，并另维护下降 peak marker；颜色可随时间或 noise 变化，不能凭整体外扩判断有谱峰横向运动。[Gravcenter][wl-grav]

这些效果的共同点是**音频特征与视觉状态各自存在**。它们的状态不只是一列当前高度，可以是逐带背景、pixel history、ripple age、particle lifetime 或 marker position。不同状态解释了不同的“活跃”，不构成一种共同的秘密 FFT。

## 对当前原型最值得检验的缺口

本项目第六轮的 spectral novelty 已改善“总能量相近时有新变化却不触发”的问题，但共同动作仍将频谱变化汇总为一个 scalar，再乘整条已有谱形。因此它保留了“何时出现变化”，尚未完整保留“哪个峰正在变新、哪个峰已经进入持续状态”。LedFx 的逐带背景差给出了直接、可查的替代组织方式。

可先在固定频率布局、FFT、幅度参考、spring 参数下消融：

1. 现有“共同 novelty × 连续谱体”作为基线。
2. 只新增逐带活动向量，持续谱体保留较低底层；由新活动的位置决定局部增长。使用同一个慢速全局幅度参考，避免每个弱频带单独拉满，也不照搬 LedFx 的全局谱峰 AGC。
3. 只替换逐带活动的时间响应，明确保留起音位置、release 与邻频平滑各自的职责。不要同时改频率范围或给某个声部写例外。

一种待验证的本项目组合可以写成：

```text
localActivity[b] = max(0, (amplitude[b] - background[b]) / (globalReference + floor))
target[b] = steadyWeight * body[b] + localWeight * localActivity[b]
```

这是从逐带背景差提出的组合假设，不是已移植的 LedFx 算法，也不能保证会产生视频中的主观流动。全局增益不变性还取决于 reference、floor、gate 和状态初始化；`background` 太快会吃掉软起音，太慢会让持续音长期保持活动。

明确的验证对象应是“新活动是否沿实际变化的频带出现、旧活动是否及时退场”，而非让某个峰按固定速度左右移动。只有在独立标明 history/advection 的艺术实验中，才使用 Scroll 类时间搬运。新活动向量也不是峰 identity tracker，不能将其宣称为已经恢复连续音高轨迹。

## 固定源码链接

[lf-hue]: https://github.com/LedFx/LedFx/commit/f89e3731ebec513325334ca398c44d42b95dbd20
[lf-clock]: https://github.com/LedFx/LedFx/commit/d0423a6bd6c4044224515b35149a0e91a865cfe1
[wl-pwm]: https://github.com/wled/WLED/commit/fffa05a765d41d7126b66ab5a3d1ce1f41e7d11e
[lf-mel-process]: https://github.com/LedFx/LedFx/blob/156bcb247ff5a7ff69826c7f6a98837a9a6a9ee0/ledfx/effects/melbank.py#L302-L353
[lf-exp]: https://github.com/LedFx/LedFx/blob/156bcb247ff5a7ff69826c7f6a98837a9a6a9ee0/ledfx/effects/math.py#L160-L189
[lf-config]: https://github.com/LedFx/LedFx/blob/156bcb247ff5a7ff69826c7f6a98837a9a6a9ee0/ledfx/configuration/models.py#L115-L123
[lf-pvoc]: https://github.com/LedFx/LedFx/blob/156bcb247ff5a7ff69826c7f6a98837a9a6a9ee0/ledfx/effects/audio.py#L731-L757
[lf-wavelength]: https://github.com/LedFx/LedFx/blob/156bcb247ff5a7ff69826c7f6a98837a9a6a9ee0/ledfx/effects/wavelength.py#L27-L33
[lf-interpolate]: https://github.com/LedFx/LedFx/blob/156bcb247ff5a7ff69826c7f6a98837a9a6a9ee0/ledfx/effects/audio.py#L1562-L1603
[lf-output]: https://github.com/LedFx/LedFx/blob/156bcb247ff5a7ff69826c7f6a98837a9a6a9ee0/ledfx/effects/__init__.py#L442-L505
[lf-energy]: https://github.com/LedFx/LedFx/blob/156bcb247ff5a7ff69826c7f6a98837a9a6a9ee0/ledfx/effects/energy.py#L65-L107
[lf-scroll]: https://github.com/LedFx/LedFx/blob/156bcb247ff5a7ff69826c7f6a98837a9a6a9ee0/ledfx/effects/scroll.py#L53-L77
[lf-scroll-plus]: https://github.com/LedFx/LedFx/blob/156bcb247ff5a7ff69826c7f6a98837a9a6a9ee0/ledfx/effects/scroll_plus.py#L56-L91
[wl-constants]: https://github.com/wled/WLED/blob/e7de33ab2b7578fcd90f155893a47a258e5c3978/usermods/audioreactive_v1/audio_reactive.cpp#L239-L254
[wl-bands]: https://github.com/wled/WLED/blob/e7de33ab2b7578fcd90f155893a47a258e5c3978/usermods/audioreactive_v1/audio_reactive.cpp#L518-L556
[wl-post]: https://github.com/wled/WLED/blob/e7de33ab2b7578fcd90f155893a47a258e5c3978/usermods/audioreactive_v1/audio_reactive.cpp#L648-L722
[wl-freqmap]: https://github.com/wled/WLED/blob/e7de33ab2b7578fcd90f155893a47a258e5c3978/wled00/FX.cpp#L7345-L7369
[wl-freqwave]: https://github.com/wled/WLED/blob/e7de33ab2b7578fcd90f155893a47a258e5c3978/wled00/FX.cpp#L7470-L7534
[wl-ripple]: https://github.com/wled/WLED/blob/e7de33ab2b7578fcd90f155893a47a258e5c3978/wled00/FX.cpp#L6729-L6794
[wl-geq]: https://github.com/wled/WLED/blob/e7de33ab2b7578fcd90f155893a47a258e5c3978/wled00/FX.cpp#L7628-L7686
[wl-particle]: https://github.com/wled/WLED/blob/e7de33ab2b7578fcd90f155893a47a258e5c3978/wled00/FX.cpp#L10443-L10512
[wl-grav]: https://github.com/wled/WLED/blob/e7de33ab2b7578fcd90f155893a47a258e5c3978/wled00/FX.cpp#L6884-L6973
