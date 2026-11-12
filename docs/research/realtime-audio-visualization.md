# 音乐频谱的跃动感：AE、projectM、Gist 与实时频谱项目的机制研究

原型与实验脚本已从当前构建移除；本页相关源码和命令对应[清理前快照](https://github.com/Italink/SpectrumEngine/tree/a38de3ce71ef12f4610f02fe5b1fd16cb4b4a45e)。当前入口与迁移见[仓库清理](../design/repository-cleanup.md)。

研究日期：2026-11-11。仓库代码基线：9975f0e01be71943b0a8095c4b4e4262af4d0b39。

研究对象是**频谱线或柱子本身的齐跳、尖锐起落和弹性回落**，输入必须实时处理。本文核对了源代码、真实 preset、作者创作案例与官方文档，并复现了仓库中的部分数值问题。本轮新增 CAVA、GLava、audioMotion-analyzer，以及 NCS 风格实现的旁证。尚未运行目标 AE 工程、渲染下述 preset 或新增项目，或在同一音乐上完成主观 A/B。各项机制的贡献比例仍未确定。

用户后续指定了 BV1nuUnBmEXx 前 6 秒左上的成簇宽峰柱列；该视频的画面、后续教程参数，以及多频段/共享控制/谱形重构的一手证据，集中见 [AE 频谱本体运动专题](ae-spectrum-motion.md)。当前原型与目标在幅度标度、分带布局和频率方向峰形上的差距也在专题中单独记录。

## 1. 目前真正查清了什么

现有证据应按三层理解：**音频提取什么信息、把信息变成什么控制量、控制量怎样随时间成为动作**。原始频谱只直接回答各频率当前有多强。齐跳还涉及频带间的联动，尖锐起落涉及瞬态与 attack，回落则涉及独立的时间响应。

| 一手证据 | 能确认的机制 | 不能据此确认的事情 |
| --- | --- | --- |
| projectM 的 Loudness 源码 | 相对长期背景的频带强度，以及上升/下降速度不同的短期平均 | 这些量不是 BPM、拍网格或完整 onset events |
| 两个实际绘制频谱的 MilkDrop preset | 谱幅度重映射、频率坐标设计、同帧频率方向平滑 | 它们的高度路径没有证明共同齐跳包络或跨帧弹簧 |
| Maxon Sound Keys 官方手册 | 选频段、平均/峰值/触发、独立 falloff 与输出映射 | 用户参考的 AE 成片未必使用这个插件 |
| AE 表达式作者的实际示例 | 音量越过阈值后，启动一段独立的衰减弹性动作 | 动画振荡频率不等于音乐 BPM |
| Gist 作者参与的音乐视觉项目 | 曾比较多种特征，某作品最终采用简单能量到形状大小的映射 | 简单能量不因此成为所有频谱的最优特征 |
| CAVA 的 core 与 Monstercat filter | 逐柱抛物线 falloff、递归时间记忆；可选同帧邻柱峰值传播 | 没有据此获得 BPM、全谱共同事件包络或真正 spring |
| GLava 的 bars 数据路径 | 柱体下降限速、最近多次更新的时间平均、频率方向 kernel | 名为 gravity 的处理并非物理加速度；平均也会钝化 attack |
| audioMotion 的柱高与 peak 路径 | 带内 max、显示标度、magnitude EMA；峰值标记独立下落 | gravity/hold/fade 不作用于普通柱体，不能证明柱体弹性 |

因此，现在有依据深入验证的是**选频与聚合、动态标度、联动方式、时间塑形**。尚不足以把 CQT、onset 或 beat tracker 中任何一个定为答案。源码里的正确性问题需要修正，但修正与产生所需动感是两项不同的验证任务。

## 2. AE 公开资料里有哪些实际机制

### 2.1 原生 Audio Spectrum 与动画控制是两种用途

Adobe 公开了 Audio Spectrum 的频率范围、Frequency Bands、Maximum Height、Audio Duration、Audio Offset 和 Duration Averaging 等控制。它们分别涉及显示范围、空间粒度、增益、分析时间与对齐；官方说明没有公开内部窗函数、频带权重或完整节奏化算法。[Adobe Audio Spectrum][ae-spectrum]

Convert Audio To Keyframes 则生成音频幅度控制曲线，再连接到图层属性。仅从“AE 做的”无法判断作品使用的是直接频谱、幅度驱动动画，还是二者组合。[Adobe keyframes][ae-keyframes]

### 2.2 Sound Keys：把选中的声音塑形成控制信号

Maxon 的官方流程是先观察谱图，选择希望响应的频谱区域，再把结果生成到 Output 控制参数。[官方工作流程][sk-overview]

Ranges 提供区域平均、区域峰值和 On/Off Trigger，并允许 Instant、Linear、Exponential、Integrate 等 falloff 与输出最小/最大值；falloff time 独立可调。[Ranges][sk-ranges] 其 Spectrum Adjustment 另有整体及分频段缩放和频率响应宽度控制。[Spectrum Adjustment][sk-adjust]

这证明 AE 生态中确实存在“**选出声音 → 改变控制量的时间形状 → 映射到动画**”的公开实现。它支持研究阈值与包络，而没有证明需要先识别音乐拍点。区域峰值是同一时刻区域内取最大值，也不能自动解释成时间上的 peak-hold。

### 2.3 有源码的弹性动作例子

Dan Ebberts 的 Audio Trigger 示例查找音量从阈值下方越到上方的时刻，以“距触发经过多久”重新启动衰减正弦，再用相反方向的横纵缩放形成 squash/stretch。[作者原文与表达式][ae-trigger]

其运动核可概括为：

~~~text
motion(elapsed) = amplitude × exp(-decay × elapsed) × sin(2π × frequency × elapsed)
~~~

这里 frequency 是动作的振荡频率。触发后，运动由自身时间曲线继续演化，不需要逐帧复制音量曲线。这是“声音触发动作”的明确案例；它处理的是图层缩放，移到频谱柱高仍属于待验证设计。

对“弹性回落”还应区分两种观感：单调但有缓出的下降，以及真正过冲/反弹的振荡。第一种可由 release 包络产生；第二种需要带振荡的运动核或包含速度状态的动力学模型。两者不能用一个“平滑系数”混为一谈。

### 2.4 离线创作的条件也要核对

Sound Keys 允许对工作区反复生成关键帧、预览并调范围。[Main Controls][sk-main] Adobe 的表达式也能按指定时间读取属性，且提供时间平滑工具。[Expression reference][ae-expressions] 这意味着作者可以离线调整响应与时间对齐，但尚无证据证明用户参考作品做了前视或手工逐拍调整。

实时实现应单独记录事件实际报告时间。负 Audio Offset、回填事件时间戳或稳定节奏下的预测，不能等同于消除了采集与计算等待。

## 3. projectM 的“声音变量”到底是什么

核对版本：projectm eae22de40144ee8ded92f3c04b93a4c2f82adcc0。

### 3.1 音频特征与 preset 动画是分开的

PCM 路径从环形缓冲复制当前音频，分别计算并平均左右幅度谱后更新三个 Loudness 控制量；同一帧还保留波形与频谱快照供绘制，波形会经过位置对齐，谱路径也包含预处理。[PCM.cpp][pm-pcm] FrameAudioData 没有 BPM、beat phase 或离散 onset event 字段。[FrameAudioData][pm-data]

Loudness 的核心关系是：

~~~text
relative = currentBand / longAverage
relativeAtt = shortAverage / longAverage
~~~

其短期 EMA 使用不同的上升/下降系数，长期平均负责建立背景；结果通常以 1 表示近期背景水平，而非限制在 0—1 的柱高。[Loudness.cpp][pm-loudness] 这可以提供“当前相对背景突出多少”的信息，不能直接当作拍点或概率。

源码还表明：

- bass/mid/treb 按固定谱索引区间求和，并非标准化的乐器分类；不能直接把其参数当作任意采样率下的通用分频设置。
- EMA 系数按实际 dt 换算。由源码系数推得的等效时间常数约为：短期上升 20.7 ms、下降 48.1 ms，稳定期长期背景 4.15 s；这是数学换算，不是系统延迟测量。预热又按前 50 个渲染帧计数，所以不能把整个系统统称为帧率无关。
- 当前 EEL per-frame 内置变量注册了 bass/mid/treb 与各自的 _att；FrameAudioData 的 vol 和 shader 中的 vol，以及 preset 作者自行定义的 vol，需要区别追踪。[PerFrameContext][pm-context]

以上精确系数属于该版本实现，迁移时仍需按自身输入标度、噪声底和时钟验证。

### 3.2 不同方向的“平滑”不能混用

| 处理位置 | 实际处理的方向 | 对频谱本体的意义 |
| --- | --- | --- |
| Loudness 的 _att | 同一频带跨渲染帧的时间平均 | 提供快慢响应控制信号 |
| WaveformMath 的 fWaveSmoothing / waveSmoothing | 同一帧相邻音频或谱采样点递推 | 改变波形或谱形，不自带跨帧弹性回落 |
| CustomWaveform 的 smoothing | 同一帧谱点前向、后向滤波 | 沿频率方向平滑局部锯齿 |
| SmoothWave 顶点插值 | 已生成的相邻几何顶点 | 改善曲线绘制，不是 attack/release |

[WaveformMath.cpp][pm-wave-math]、[CustomWaveform.cpp][pm-custom-wave]

同一参数叫 smoothing，并不代表它改变的是时间响应。该区别与本仓库已有的 Bézier 插值直接相关：频率方向画得更圆滑，未必会让柱子回落得更有弹性。

### 3.3 实际频谱 preset：追到高度表达式再下结论

preset 库固定版本：e03b83e3338d8f1ed6cbcf908c719f249ef24288。

**Hexcollie + Flexi — Faceless Frog [rmx]**

其启用的 wave0/1 设置 bSpectrum=1，以 sample 控制横向频率坐标，对谱值使用指数 0.2 的幂映射，并设置同帧 smoothing。小于 1 的指数压缩相对动态范围、抬显较小正值，不能直接称为重音放大。高度表达式没有读取共同 bass/onset 包络，也未见逐频点跨帧弹簧。[真实 preset][preset-frog]

**martin — moonlight splash**

启用的频谱 wave1 以 sample 作横坐标，高度为谱值乘 sample×(1−sample) 这一静态频率权重。文件其他位置虽然有 beat 命名的控制逻辑，频谱高度式没有读取它，不能把全局 beat 代码当作频谱齐跳的证据。[真实 preset][preset-moon]

**对应的 CustomWaveform 数据路径**

bSpectrum 选择本帧左右谱，随后进行频率方向平滑与缩放，传入 value1/value2，再执行 per-point 方程。Loudness 的相对量没有自动回乘到每个谱点。[CustomWaveform.cpp][pm-custom-wave] 内置 SpectrumLine 则采用相邻谱值聚合后取对数来生成位移；也不能从这段代码推得跨帧 spring。[SpectrumLine.cpp][pm-spectrum-line]

这两份可绘制频谱样例支持“频谱形状经过表现映射”的结论，**没有直接证明用户要的齐跳和弹性回落已经在这些谱线中实现**。这项边界比只说“projectM 有 beat detection”更有用。

### 3.4 其他 preset 的动势：有证据，但适用范围不同

另外追踪了三份真实 preset：

| preset | 源码里能追到的机制 |
| --- | --- |
| Geiss — Swirlie 4 | per-frame 主要由 time 振荡驱动位置、颜色和旋转；Mode 1 将 PCM 转为几何形状，再叠加时间运动。[preset][preset-swirlie]、[波形实现][pm-xy] |
| Flexi + Geiss — antagonizing beat detection codes | 相对能量突增、峰值/斜率门控触发构图参数跳变；变量名 beat 不代表获得了音乐拍网格。[preset][preset-antagonizing] |
| Rovastar & Krash — Cerebral Demons (Beat Pulse Mix) | 简单事件间隔估计后，生成非线性衰减包络，再累计成控制运动路径的视觉相位。其 q3 不是音乐拍内 phase，部分增量还依赖帧率。[preset][preset-cerebral] |

projectM 还会变换上一帧纹理、叠加波形与形状、合成并交换 framebuffer。[渲染源码][pm-render] 这些机制能解释整个画面为何具有持续动势，但超出了本次“频谱线/柱本身”的主要目标。后续验证柱线运动时，应固定或关闭这些因素，避免以场景特效替代频谱本体的改善。

## 4. Gist 能提供什么，哪些工作留给调用者

核对版本：Gist d6a921b3cd3a642123767a7c27699ac160fe8fd1。

| 接口或阶段 | 实际输出与边界 |
| --- | --- |
| processAudioFrame | 接收配置长度的完整帧并更新 FFT；没有内部 streaming FIFO 和自动 hop 调度 |
| getMagnitudeSpectrum | 读取加窗 FFT 的线性幅度缓存；没有自动显示标定、相对强度或动画包络 |
| rootMeanSquare / peakEnergy | 当前原始帧的 RMS / 最大绝对样本；peak 不是时间上的 peak-hold |
| getMelFrequencySpectrum | 三角滤波器对幅度平方加权；默认 13 维，Mel 输出本身没有自动 log |
| energyDifference / spectralDifferenceHWR | 正向能量/谱变化的连续描述量；尚不是带阈值、合并规则的完整事件序列 |
| complexSpectralDifference | 利用相位预测残差等变化形成 ODF；不是 beat phase tracker |

[Gist.cpp][gist-code]、[FFT 与幅度谱][gist-fft]、[时间域特征][gist-time]、[MFCC.cpp][gist-mel]、[OnsetDetectionFunction.cpp][gist-odf]

两个具体陷阱值得保留：

1. **ODF getter 会推进历史。** 重复调用 spectralDifferenceHWR 等函数会改变后续结果；原测试明确检验同一谱连续调用差分时第二次归零。分析步应计算并缓存，渲染侧读取缓存。[原始测试][gist-test] 当前仓库没有 Gist，不能因此断言用户以前的调用犯过此错。
2. **特征标度不同。** 由公式可知，同一段音频连同历史帧整体乘以固定正增益 g，会使幅度/RMS 大致乘 g，使 Mel power、能量差大致乘 g²；窗长、频带数和聚合也改变数值范围。运行中突然调增益本身还会制造能量变化。换 Mel/CQT 后画面更强，可能同时改了标度与显示映射，不能直接归因于变换名称。

### 4.1 原作者真正参与的视觉制作案例

Adam Stark 的 NIME 2014 论文记述：制作 Imogen Heap《Me The Machine》视觉时，他们实际试过 onset functions、spectral centroid 等，最后在该作品中认为简单的“信号能量 → 形状大小”映射最有效。另一个演出案例则为不同 visual theme 选择不同特征。[作者论文 §5][sound-analyser-paper]

这是创作案例，不是任意音乐上的受控评测；但它足以提醒我们，**特征更复杂不会自动保证动作更有效**。

其 Sound-Analyser 工程负责分析并通过 OSC 输出，动画发生在接收端。[作者工程][sound-analyser-readme] 诊断图中的逐帧 vector 最大值、512 点历史 scalar 最大值归一化只作用于绘图，没有改写 OSC 原特征；不能直接把它当作统一 AGC 复制到本项目。[PluginEditor.cpp][sound-analyser-editor]

## 5. 更直接的实时频谱参考

### 5.1 先看哪些演示

| 参考 | 可直接查看的入口 | 建议观察什么 |
| --- | --- | --- |
| CAVA | [官方 README 链接的演示视频][cava-demo]、[官方 GIF][cava-gif] | 柱体回落的整体风格；演示不能反推出某一参数的贡献 |
| audioMotion-analyzer | [同一音源的多实例对比][am-multi] | 可加载本地音频，分别调频带、标度、smoothing，观察柱体与峰值标记的区别 |
| audioMotion peak-drop | [作者的峰值下落曲线工具][am-drop] | 改 gravity、FPS、画布高度，观察的是 peak marker 的运动 |
| GLava | [官方 README 链接的演示][glava-demo]、[源码与配置入口][glava-readme] | 柱线布局和时间处理的参考；项目面向 X11/Linux/BSD |
| NCS_Spectrum_GLava | [作者仓库中的视频和截图][ncs-readme] | 共享音频量驱动程序化圆环形变，作为另一类视觉的旁证 |

已核对上述官方入口，未对视频逐帧测量。历史演示、当前在线 demo 与下述固定源码版本不保证使用相同配置，不能把演示观感当作算法贡献的受控实验。

### 5.2 CAVA：直接塑造柱体回落，并可沿频率传播峰值

固定版本：`5eb61ec68fbd26e729069e9f14d1e8bb31af1bc4`，提交日期 2026-11-01。

其 core 将 log 频带内的 bin magnitude 累加，再做 EQ 或可选 dB 映射、共享 autosens、逐柱 falloff 和 integral。linear 路径的 EQ 含带宽补偿，dB 路径使用幅度和的对数；二者不能直接视为已校准的 dBFS。[频带与标度源码][cava-bands]

**柱体时间响应是明确存在的。** 为避免把配置名称误当成时间单位，可将源码递推概括如下。`x` 是当前某柱经过 autosens 的输入，`v` 是上次 falloff 输出，`P/q` 是峰值与下降计数，`m` 是上次 integral 输出；各柱各有历史。令 `R=noise_reduction`、`f=66/estimatedFramerate`、`G=f^2.5×2/R`、`β=R/f^0.1`：[完整处理顺序][cava-time]

~~~text
if x < v and R > 0.1:
    z = max(P × (1 − q² × G), 0)
    q = q + 0.028
else:
    z = x
    P = x
    q = 0
v = z
y = z + β × m
m = y
~~~

其后才在启用 autosens 时将超过 1 的输出截顶，并调低下一步的共享 sensitivity；`m` 保存的是截顶前结果。因此这里的 overshoot 指超过显示目标高度，不能理解为物理反弹。

falloff 的下降轨迹包含平方项，integral 则叠加历史。后者**不是单位增益 EMA**，因为当前输入没有乘 `1−β`；由递推可推得，在 `|β|<1` 且输入恒定时，其稳态增益为 `1/(1−β)`。这属于数学推导，表明视觉变化与增益变化不能混为一项。源码没有恢复力或振荡核，不能称为 spring。更新率修正也使用经验幂次，`0.028` 和 `R` 都不是毫秒单位。[更新率估计][cava-rate]、[时间处理源码][cava-time]

**Monstercat/waves 提供另一种联动：同一帧的高柱向相邻柱传播。** Monstercat 按频率索引距离指数衰减传播峰值；waves 用距离平方惩罚形成肩部。它们是原地更新的频率方向处理，没有时间历史，不能称为 beat 或弹簧。[filter 源码][cava-neighbors] 它们可能减少局部各跳各的碎裂感，这是值得在本项目验证的假设；也可能把细节抹宽，且不等于整条谱共享节拍包络。

默认 `monstercat=0`、`waves=0`。实际调用还受外层 `if(p.monstercat)` 约束，只开 waves 而保持 monstercat 为 0 不会启用它；处理在显示高度缩放之后，waves 的距离惩罚不能不换单位就搬进 0—1 高度。[调用位置][cava-neighbor-call]

参数还有版本与平台差异：当前 INI 路径默认 `noise_reduction=77`，Windows 专用读取路径默认 70，随后都除以 100。历史 0.6.1 示例曾有独立 `gravity`、`integral` 键，当前 parser 已改用 `noise_reduction`，网上旧教程不能直接套用。[当前默认与规范化][cava-config]、[Windows 默认][cava-config-win]、[历史配置][cava-old-config]

**独立峰值帽仍是第三条路径。** `winamp_spectrum.frag` 将柱体量化后单独维护 peak，以每次 draw 减 0.025 的方式回落；这个数字不是每秒速度。不能把该小帽子的轨迹当成 core 的柱体回落。[shader][cava-peak]

### 5.3 GLava：柱体下降限速与时间平均分开处理

固定版本：`6fc0e32da2c54954a3784c2ced1024e576ba8d8d`，提交日期 2021-06-17。它适合作为算法参考，现有平台依赖不能直接接入 Windows Qt。[项目说明][glava-readme]

bars 模块明确请求 `window → FFT → gravity → avg`，随后沿频率方向聚合，乘 AMPLIFY 并直接确定柱高。[bars 路径][glava-bars] CPU gravity 可等价写成：

~~~text
y(t) = max(x(t), y(t−1)) − gravityStep / estimatedUpdatesPerSecond
~~~

这里每步减去近似恒定量，是**下降限速**，不是重力加速度；此阶段也没有显式 clamp 到 0。GPU 路径同样先取当前与历史最大值，再减下降量。[CPU 实现][glava-time]、[GPU 实现][glava-gpu] `UpdatesPerSecond` 估计的是音频数据更新次数，与绘制 FPS 分开计数。[时钟定义][glava-clock]

后续 avg 是最近多次音频更新的时间平均。配置默认最近 5 次、启用加窗；频率 kernel 则另有 average/maximum/hybrid 三种聚合模式，默认 average。[默认参数][glava-params]、[频率 kernel][glava-kernel] 时间平均会平滑，同时影响上升，不能笼统认为平滑越强起跳越锐利。

可选绘制插值又是另一层：配置说明指出会增加一个音频更新周期，默认关闭。[插值配置][glava-interpolation] 因此 GLava 更值得借鉴的是**下降速度、时间平均、频率方向形状与绘制插值分别控制**，不是照搬一组总 smoothing 数字。

### 5.4 audioMotion：适合比较频带和标度，gravity 只作用峰值标记

固定版本：4.5.4 / `bd226d1331316319583b9a56207b86c6f3c8fea5`。

普通柱体路径是 `getFloatFrequencyData(dB) → 可选频率加权 → 频带边界插值及带内 max → 显示归一化 → 柱高`。带内采用最大值，有助于保留局部强峰；这不同于 magnitude 平均或功率积分，效果应独立比较。[聚合与柱高源码][am-bars] 默认在 −85 至 −25 dB 之间映射显示高度，也可切换 linearAmplitude 与根式提升；这是显示标度变化，不是瞬态检测。[默认设置][am-defaults]、[归一化源码][am-scale]

默认 smoothing 为 `.5`，透传给 Web Audio `AnalyserNode.smoothingTimeConstant`；规范规定对 magnitude 做 EMA 后再转 dB。`.5` 不是 0.5 秒，不能跨更新时钟直接照搬。默认 FFTSize 为 8192，在 48 kHz 覆盖约 170.7 ms；这是窗口跨度，不是总延迟。[smoothing 接口][am-smoothing]、[Web Audio 规范][wa-smoothing]

**gravity、peakHoldTime、peakFadeTime 更新独立的 `bar.peak/hold/alpha`，并另画峰值帽或 peakLine；普通柱体没有相应的 attack/release/gravity 状态。** [峰值更新][am-bars]、[峰值帽绘制][am-peaks] 默认 gravity 为 3.8 kpx/s²、hold 500 ms，属于恒加速度下落而非 spring；作者的 [peak-drop 工具][am-drop] 还明确展示不同版本与画布高度、FPS 的关系。它与 GLava 的 gravity 在作用对象和数学意义上都不同。

官方 fluid demo 用 bass/mid/treble 等 energy 控制文字和灯光。`getEnergy()` 定义是归一化谱值的平均，不是物理 RMS 或 BPM；这些量没有自动回乘普通柱体。[energy 定义][am-energy]、[demo 映射][am-fluid-code] 因而它提供了一个好用的参数对照工具，但尚不能作为“柱体已经实现节拍齐跳和弹簧”的证据。

### 5.5 NCS 风格旁证：有些“频谱”主要由音频控制程序化形状

固定版本：NCS_Spectrum_GLava `0984455086557584e53da12915e9dbd24255fed2`。作者称其尝试复现 NCS Audio Reactor，并在 README 指向后续维护项目 WayVes；这不是 NCS 原作者算法的公开证明。[作者说明与演示][ncs-readme]

源码从若干谱区取八个控制值，排序、混合为 `finalAudio`，再用它调制随 time 演化的 fractal noise；圆环半径另受一个共享低频量控制。它没有保留“每个角度对应一个频率”的关系。[音频控制值][ncs-controls]、[混合与噪声][ncs-noise]、[形变与半径][ncs-geometry]

这项源码证据说明，**看起来像频谱的连贯跃动，有时来自共享音频控制量与程序化几何的组合**。但它处理的是圆环与粒子，超出本次柱线本体的主要目标，只作为表现思路旁证，不能替代逐柱频谱验证。

## 6. 对“齐跳、尖锐起落、弹性回落”分别保留哪些解释

下面区分已核对事实与针对本项目的假设。

| 目标 | 有依据的观察 | 需要验证的解释 |
| --- | --- | --- |
| 齐跳 | 原谱各频点反映不同乐器、谐波和噪声；CAVA 可沿频率传播局部强峰，NCS 风格样例则以共享量驱动几何；这些与全谱共同事件包络不同 | 宽频带聚合、相邻峰传播、谱形与整体强度分离、共同或分组包络，需分别比较；仍需防止把所有细节压成统一跳动 |
| 尖锐起落 | Sound Keys 提供峰值/触发与独立 falloff；当前仓库分析窗、调度与逐帧处理会影响瞬态表现 | 短期峰值、相对突增或 ODF 哪一种更适合，应在相同动画响应下比较；单纯提高增益会同时放大噪声 |
| 弹性回落 | AE 作者示例把触发时间送入振荡核；CAVA 提供柱体加速 falloff，GLava 提供柱体下降限速，audioMotion 的 gravity 只控制峰值标记 | 应在同一柱体、同一输入下比较缓出、下降限速、短暂保持与实际过冲/反弹；不能仅靠相同的 gravity 名称选择实现 |
| CQT 曾看起来更好 | 频带布局、幅度/功率标度、动态归一化和时间窗都可随管线一起改变 | 应逐项对齐这些条件，才能判断改善来自频率表示还是后处理；不能预设 CQT 更适合瞬态 |

一种可供研究的分解是“谱形 × 动作控制”：保留每个频点的相对形状，由独立控制量调制整体或分组高度。另一种是各频带分别跟随声音，但共享选定的时间响应。**这两种是候选设计，不是从 AE 内部逆推出的实现，也尚未在本项目测出优劣。**

要评价齐跳，可以记录频带运动的共同成分；但高度相关并不自动更好，因为把所有柱子复制成同一信号也会获得很高相关性。需要同时检查细节保留和主观观感。

## 7. 当前仓库中应先排除的干扰

当前实现直接使用 FFTW，未依赖 Gist。以下正确性问题有源码与合成数值证据：

- FFTW_R2HC 的虚部读取用了实部区域。官方定义中，非 DC/Nyquist 的虚部应取 hc[N−k]。[仓库][repo-analyser]、[FFTW 文档][fftw-hc]
- bin 频率与查询映射接近放大两倍。[频率查询][repo-channel]
- 固定逐帧加速下降使回落时长依赖调用频率；Bézier 和邻域平均主要处理相邻频率点，无法据此宣称已有时间弹性。[分析器][repo-analyser]、[Provider][repo-provider]
- 默认 4096 样本、分析后 sleep 30 ms，Qt 17 ms repaint 会重复显示旧结果。4096 样本在 48 kHz 的跨度约 85.3 ms；这是窗跨度，不是总延迟。[Engine][repo-engine]、[默认参数][repo-engine-header]
- QtDemo 对 0—4000 Hz 绘制 500 条线，线宽 5 px；窗口宽度低于约 2500 px 时相邻线会重叠。过密取点和插值不会增加真实频率分辨率。[QtDemo][repo-widget]

设备格式、静音包与线程快照也应单独核对：当前格式扩展被清除，SILENT 分支为空，采集/分析/绘制存在未完整同步的共享状态。[采集源码][repo-capture]、[GetMixFormat][wasapi-mix]、[GetBuffer][wasapi-buffer] 这些是需要排除的工程风险，目前不能量化它们对用户记忆中画面的贡献。

### 7.1 已完成的数值复现

[实验脚本](https://github.com/Italink/SpectrumEngine/blob/a38de3ce71ef12f4610f02fe5b1fd16cb4b4a45e/docs/research/experiments/spectrum-baseline.py) 用 NumPy rFFT 按 FFTW 文档重建 R2HC，并执行选定旧公式；**未执行整个 C++ 应用或实际音频捕获**。

Fs=48 kHz、N=4096、Hann、峰值 0.05、996.09375 Hz 的同幅单音：

| 相位 | 正确 bin 幅值 | 旧公式 bin 幅值 | 旧初始显示值，Provider 平滑前 |
| --- | ---: | ---: | ---: |
| 0° | 51.1875 | 51.1875 | 0.5903 |
| 45° | 51.1875 | 36.1950 | 0.5383 |
| 90° | 51.1875 | 约 5.62e−8 | 0 |

旧查询坐标约为 1993.16 Hz。0° 时的错误镜像落在实际约 22.99 kHz，超出当前 QtDemo 显示范围，不能据此断言 UI 会看见该峰。另测得逐帧回落 15 步归零，对应 10/30/60 ms 调用间隔时约 150/450/900 ms；未计 Provider 进一步平滑。

![旧公式的合成信号复现](experiments/spectrum-baseline.png)

完整数据见 [JSON](experiments/spectrum-baseline-results.json)。复现命令：

~~~powershell
python docs/research/experiments/spectrum-baseline.py
~~~

环境：NumPy 2.5.4、Matplotlib 3.10.6。实验验证具体计算问题，不验证哪一种音乐视觉更好。修正后的持续音可能更稳定，所需跃动仍要靠后续对照评价。

## 8. 后续 Qt 对比应回答什么

遵循用户要求，所有视觉对比从**修正后的频谱**开始，不把已知错误的原版作为一行。先固定输入、频率范围、频带数、色彩、线宽与绘图方式，按因素比较，暂不敲定最终版本清单。

| 对照问题 | 保持相同 | 单独改变 | 能区分什么 |
| --- | --- | --- | --- |
| 主要差在时间响应吗？ | 同一组频带控制值，分别对齐稳态增益 | 直接跟随、独立 attack/release、GLava 式下降限速、CAVA 式 falloff/记忆、峰值保持、触发衰减、带回弹响应 | 细碎抖动、上升迟钝、拖尾与真正弹性 |
| 主要差在控制量吗？ | 同一时间响应 | 频带绝对强度、相对背景、选频段峰值、正向变化量 | 哪种声音信息更能产生有效重音，哪些会误触发 |
| 主要差在频带与标度吗？ | 同一时间响应和总体显示范围 | 线性/log 频带、聚合、幅度/功率/dB 与增益 | 低频占比、谱形可读性与动态范围 |
| 齐跳需要联动吗？ | 同一基础谱形与事件时刻 | 独立频带、CAVA 式局部峰传播、分组控制、共享包络混合比例 | 局部连贯与全局同步的区别，以及细节丢失的代价 |

测试材料应包括单次鼓击、持续单音、颤音、静音、密集鼓花、强压缩音乐、弱鼓点及同片段增益变化。比较实际报告延迟、上升时间、回落曲线、重复触发和频带细节，再对同一音乐录制同步 A/B。若要解释某个 AE 成片，还需同曲片段或工程参数，逐项核对其分析时长、偏移、选频与动画控制。

只有当目标进一步要求“没有明显新起音时也按音乐拍网格持续律动”，才需要把 online beat/phase 作为独立研究变量。当前已有材料不足以证明它是用户要的柱线跃动的必要条件。

## 9. 复用与证据边界

直接移植代码时仍需记录许可：现有 FFTW 源码为 GPL-2.0-or-later，Gist 为 GPL-3.0-or-later，projectM 为 LGPL-2.1-or-later；preset 资产还需按实际来源单独核对。研究机制、独立实现算法与复制源代码是不同的复用方式。[FFTW][fftw-license]、[Gist 源码][gist-code]、[projectM COPYING][pm-license]

新增参考中，CAVA 根代码为 MIT，但其 core 文档也指出 FFTW 依赖的许可因素；GLava 为 GPLv3，并保留部分来源代码的 MIT notices；audioMotion 为 AGPL-3.0-or-later。此次核对的 NCS_Spectrum_GLava 根目录未提供 LICENSE/COPYING，不能据此认定可直接复制。[CAVA 许可与依赖][cava-license]、[GLava 许可说明][glava-license]、[audioMotion 许可][am-license]、[NCS 固定源码树][ncs-tree]

本次结论覆盖“这些处理机制在一手资料里确实存在”。尚未证明它们在用户音乐上的贡献比例、最优参数，或某一组合必然复现指定 AE 作品。后续实现应保留这些可分离的因素，使观察能对应到原因。

## 一手来源

[ae-spectrum]: https://helpx.adobe.com/after-effects/desktop/apply-effects-and-animation-presets/list-of-effects/generate-effects.html
[ae-keyframes]: https://helpx.adobe.com/after-effects/desktop/animate-in-after-effects/assorted-animation-tools/assorted-animation-tools.html
[ae-expressions]: https://helpx.adobe.com/after-effects/desktop/work-with-expressions/expression-language-reference/expression-language-reference.html
[ae-trigger]: https://www.motionscript.com/design-guide/audio-trigger.html
[sk-overview]: https://help.maxon.net/rg/en-us/Content/html/04-Sound-Keys-overview.html
[sk-ranges]: https://help.maxon.net/rg/en-us/Content/html/11-Sound-Keys-ranges.html
[sk-adjust]: https://help.maxon.net/rg/en-us/Content/html/07-Sound-Keys-spectrum-adjustment.html
[sk-main]: https://help.maxon.net/rg/en-us/Content/html/05-Sound-Keys-main-controls.html
[pm-pcm]: https://github.com/projectM-visualizer/projectm/blob/eae22de40144ee8ded92f3c04b93a4c2f82adcc0/src/libprojectM/Audio/PCM.cpp#L52-L132
[pm-data]: https://github.com/projectM-visualizer/projectm/blob/eae22de40144ee8ded92f3c04b93a4c2f82adcc0/src/libprojectM/Audio/FrameAudioData.hpp#L18-L35
[pm-loudness]: https://github.com/projectM-visualizer/projectm/blob/eae22de40144ee8ded92f3c04b93a4c2f82adcc0/src/libprojectM/Audio/Loudness.cpp#L29-L60
[pm-context]: https://github.com/projectM-visualizer/projectm/blob/eae22de40144ee8ded92f3c04b93a4c2f82adcc0/src/libprojectM/MilkdropPreset/PerFrameContext.cpp#L31-L53
[pm-wave-math]: https://github.com/projectM-visualizer/projectm/blob/eae22de40144ee8ded92f3c04b93a4c2f82adcc0/src/libprojectM/MilkdropPreset/Waveforms/WaveformMath.cpp#L21-L60
[pm-custom-wave]: https://github.com/projectM-visualizer/projectm/blob/eae22de40144ee8ded92f3c04b93a4c2f82adcc0/src/libprojectM/MilkdropPreset/CustomWaveform.cpp#L77-L171
[pm-spectrum-line]: https://github.com/projectM-visualizer/projectm/blob/eae22de40144ee8ded92f3c04b93a4c2f82adcc0/src/libprojectM/MilkdropPreset/Waveforms/SpectrumLine.cpp#L14-L27
[pm-render]: https://github.com/projectM-visualizer/projectm/blob/eae22de40144ee8ded92f3c04b93a4c2f82adcc0/src/libprojectM/MilkdropPreset/MilkdropPreset.cpp#L78-L165
[pm-xy]: https://github.com/projectM-visualizer/projectm/blob/eae22de40144ee8ded92f3c04b93a4c2f82adcc0/src/libprojectM/MilkdropPreset/Waveforms/XYOscillationSpiral.cpp#L19-L33
[pm-license]: https://github.com/projectM-visualizer/projectm/blob/eae22de40144ee8ded92f3c04b93a4c2f82adcc0/COPYING
[preset-frog]: https://github.com/projectM-visualizer/presets-milkdrop-original/blob/e03b83e3338d8f1ed6cbcf908c719f249ef24288/Milkdrop-Original/Hexcollie%20%2B%20Flexi%20-%20Faceless%20Frog%20%5Brmx%5D.milk#L75-L112
[preset-moon]: https://github.com/projectM-visualizer/presets-milkdrop-original/blob/e03b83e3338d8f1ed6cbcf908c719f249ef24288/Milkdrop-Original/martin%20-%20moonlight%20splash.milk#L98-L118
[preset-swirlie]: https://github.com/projectM-visualizer/presets-milkdrop-original/blob/e03b83e3338d8f1ed6cbcf908c719f249ef24288/Milkdrop-Original/Geiss%20-%20Swirlie%204.milk#L1-L74
[preset-antagonizing]: https://github.com/projectM-visualizer/presets-milkdrop-original/blob/e03b83e3338d8f1ed6cbcf908c719f249ef24288/Milkdrop-Original/Flexi%20%2B%20Geiss%20-%20antagonizing%20beat%20detection%20codes.milk#L237-L307
[preset-cerebral]: https://github.com/projectM-visualizer/presets-milkdrop-original/blob/e03b83e3338d8f1ed6cbcf908c719f249ef24288/Milkdrop-Original/Rovastar%20%26%20Krash%20-%20Cerebral%20Demons%20%28Beat%20Pulse%20Mix%29.milk#L82-L118
[gist-code]: https://github.com/adamstark/Gist/blob/d6a921b3cd3a642123767a7c27699ac160fe8fd1/src/Gist.cpp#L95-L237
[gist-fft]: https://github.com/adamstark/Gist/blob/d6a921b3cd3a642123767a7c27699ac160fe8fd1/src/Gist.cpp#L297-L361
[gist-time]: https://github.com/adamstark/Gist/blob/d6a921b3cd3a642123767a7c27699ac160fe8fd1/src/CoreTimeDomainFeatures.cpp#L34-L71
[gist-mel]: https://github.com/adamstark/Gist/blob/d6a921b3cd3a642123767a7c27699ac160fe8fd1/src/MFCC.cpp#L30-L87
[gist-odf]: https://github.com/adamstark/Gist/blob/d6a921b3cd3a642123767a7c27699ac160fe8fd1/src/OnsetDetectionFunction.cpp#L63-L182
[gist-test]: https://github.com/adamstark/Gist/blob/d6a921b3cd3a642123767a7c27699ac160fe8fd1/tests/Test_OnsetDetectionFunction.cpp#L35-L56
[sound-analyser-paper]: https://nime.org/proceedings/2014/nime2014_348.pdf
[sound-analyser-readme]: https://github.com/adamstark/Sound-Analyser/blob/8225f6930a88f7bf77dbb0e3e89e86a83a1158f3/README.md#L4-L12
[sound-analyser-editor]: https://github.com/adamstark/Sound-Analyser/blob/8225f6930a88f7bf77dbb0e3e89e86a83a1158f3/Source/PluginEditor.cpp#L197-L256
[repo-analyser]: https://github.com/Italink/SpectrumEngine/blob/9975f0e01be71943b0a8095c4b4e4262af4d0b39/Src/SpectrumAnalyser.cpp
[repo-channel]: https://github.com/Italink/SpectrumEngine/blob/9975f0e01be71943b0a8095c4b4e4262af4d0b39/Src/SpectrumAnalyser.h
[repo-provider]: https://github.com/Italink/SpectrumEngine/blob/9975f0e01be71943b0a8095c4b4e4262af4d0b39/Src/SpectrumProvider.cpp
[repo-engine]: https://github.com/Italink/SpectrumEngine/blob/9975f0e01be71943b0a8095c4b4e4262af4d0b39/Src/SpectrumEngine.cpp
[repo-engine-header]: https://github.com/Italink/SpectrumEngine/blob/9975f0e01be71943b0a8095c4b4e4262af4d0b39/Src/SpectrumEngine.h
[repo-widget]: https://github.com/Italink/SpectrumEngine/blob/9975f0e01be71943b0a8095c4b4e4262af4d0b39/Demo/QtDemo/ExampleWidget.cpp
[repo-capture]: https://github.com/Italink/SpectrumEngine/blob/9975f0e01be71943b0a8095c4b4e4262af4d0b39/Src/AudioCapture.cpp
[fftw-hc]: https://www.fftw.org/doc/The-Halfcomplex_002dformat-DFT.html
[fftw-license]: https://fftw.org/faq/section1.html#isfftwfree
[wasapi-mix]: https://learn.microsoft.com/en-us/windows/win32/api/audioclient/nf-audioclient-iaudioclient-getmixformat
[wasapi-buffer]: https://learn.microsoft.com/en-us/windows/win32/api/audioclient/nf-audioclient-iaudiocaptureclient-getbuffer
[cava-demo]: https://www.youtube.com/watch?v=9PSp8VA6yjU
[cava-gif]: https://github.com/karlstav/cava/blob/5eb61ec68fbd26e729069e9f14d1e8bb31af1bc4/example_files/cava.gif
[cava-bands]: https://github.com/karlstav/cava/blob/5eb61ec68fbd26e729069e9f14d1e8bb31af1bc4/cavacore.c#L188-L443
[cava-time]: https://github.com/karlstav/cava/blob/5eb61ec68fbd26e729069e9f14d1e8bb31af1bc4/cavacore.c#L439-L490
[cava-rate]: https://github.com/karlstav/cava/blob/5eb61ec68fbd26e729069e9f14d1e8bb31af1bc4/cavacore.c#L321-L329
[cava-neighbors]: https://github.com/karlstav/cava/blob/5eb61ec68fbd26e729069e9f14d1e8bb31af1bc4/cava.c#L275-L314
[cava-neighbor-call]: https://github.com/karlstav/cava/blob/5eb61ec68fbd26e729069e9f14d1e8bb31af1bc4/cava.c#L1409-L1467
[cava-config]: https://github.com/karlstav/cava/blob/5eb61ec68fbd26e729069e9f14d1e8bb31af1bc4/config.c#L603-L868
[cava-config-win]: https://github.com/karlstav/cava/blob/5eb61ec68fbd26e729069e9f14d1e8bb31af1bc4/config.c#L1057-L1079
[cava-old-config]: https://github.com/karlstav/cava/blob/f1ae4a51d6319ccb116a11be618faa5b75ae17c5/example_files/config#L111-L123
[cava-peak]: https://github.com/karlstav/cava/blob/5eb61ec68fbd26e729069e9f14d1e8bb31af1bc4/output/shaders/winamp_spectrum.frag#L104-L134
[cava-license]: https://github.com/karlstav/cava/blob/5eb61ec68fbd26e729069e9f14d1e8bb31af1bc4/CAVACORE.md#L58-L68
[glava-demo]: https://streamable.com/dgpj8
[glava-readme]: https://github.com/jarcode-foss/glava/blob/6fc0e32da2c54954a3784c2ced1024e576ba8d8d/README.md
[glava-bars]: https://github.com/jarcode-foss/glava/blob/6fc0e32da2c54954a3784c2ced1024e576ba8d8d/shaders/glava/bars/1.frag#L12-L115
[glava-time]: https://github.com/jarcode-foss/glava/blob/6fc0e32da2c54954a3784c2ced1024e576ba8d8d/glava/render.c#L720-L768
[glava-gpu]: https://github.com/jarcode-foss/glava/blob/6fc0e32da2c54954a3784c2ced1024e576ba8d8d/glava/render.c#L2192-L2264
[glava-clock]: https://github.com/jarcode-foss/glava/blob/6fc0e32da2c54954a3784c2ced1024e576ba8d8d/glava/render.c#L2380-L2387
[glava-params]: https://github.com/jarcode-foss/glava/blob/6fc0e32da2c54954a3784c2ced1024e576ba8d8d/shaders/glava/smooth_parameters.glsl#L20-L72
[glava-kernel]: https://github.com/jarcode-foss/glava/blob/6fc0e32da2c54954a3784c2ced1024e576ba8d8d/shaders/glava/util/smooth.glsl#L13-L59
[glava-interpolation]: https://github.com/jarcode-foss/glava/blob/6fc0e32da2c54954a3784c2ced1024e576ba8d8d/shaders/glava/rc.glsl#L117-L131
[glava-license]: https://github.com/jarcode-foss/glava/blob/6fc0e32da2c54954a3784c2ced1024e576ba8d8d/README.md#L125-L148
[am-multi]: https://audiomotion.dev/demo/multi.html
[am-drop]: https://audiomotion.dev/tools/peak-drop.html
[am-bars]: https://github.com/hvianna/audioMotion-analyzer/blob/bd226d1331316319583b9a56207b86c6f3c8fea5/src/audioMotion-analyzer.js#L2155-L2226
[am-defaults]: https://github.com/hvianna/audioMotion-analyzer/blob/bd226d1331316319583b9a56207b86c6f3c8fea5/src/audioMotion-analyzer.js#L83-L138
[am-scale]: https://github.com/hvianna/audioMotion-analyzer/blob/bd226d1331316319583b9a56207b86c6f3c8fea5/src/audioMotion-analyzer.js#L2580-L2595
[am-smoothing]: https://github.com/hvianna/audioMotion-analyzer/blob/bd226d1331316319583b9a56207b86c6f3c8fea5/src/audioMotion-analyzer.js#L715-L720
[am-peaks]: https://github.com/hvianna/audioMotion-analyzer/blob/bd226d1331316319583b9a56207b86c6f3c8fea5/src/audioMotion-analyzer.js#L2315-L2339
[am-energy]: https://github.com/hvianna/audioMotion-analyzer/blob/bd226d1331316319583b9a56207b86c6f3c8fea5/src/audioMotion-analyzer.js#L996-L1029
[am-fluid-code]: https://github.com/hvianna/audioMotion-analyzer/blob/bd226d1331316319583b9a56207b86c6f3c8fea5/demo/fluid.js#L551-L578
[am-license]: https://github.com/hvianna/audioMotion-analyzer/blob/bd226d1331316319583b9a56207b86c6f3c8fea5/README.md#L1615-L1618
[wa-smoothing]: https://www.w3.org/TR/webaudio-1.0/#fft-windowing-and-smoothing-over-time
[ncs-readme]: https://github.com/Roonil/NCS_Spectrum_GLava/blob/0984455086557584e53da12915e9dbd24255fed2/README.md
[ncs-controls]: https://github.com/Roonil/NCS_Spectrum_GLava/blob/0984455086557584e53da12915e9dbd24255fed2/ncs/1.frag#L35-L43
[ncs-noise]: https://github.com/Roonil/NCS_Spectrum_GLava/blob/0984455086557584e53da12915e9dbd24255fed2/ncs/1.frag#L202-L316
[ncs-geometry]: https://github.com/Roonil/NCS_Spectrum_GLava/blob/0984455086557584e53da12915e9dbd24255fed2/ncs/1.frag#L331-L340
[ncs-tree]: https://github.com/Roonil/NCS_Spectrum_GLava/tree/0984455086557584e53da12915e9dbd24255fed2
