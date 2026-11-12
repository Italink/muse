# 频谱本体为什么缺少流动：活跃开源实现审计

原型与实验脚本已从当前构建移除；本页相关源码和命令对应[清理前快照](https://github.com/Italink/SpectrumEngine/tree/a38de3ce71ef12f4610f02fe5b1fd16cb4b4a45e)。当前入口与迁移见[仓库清理](../design/repository-cleanup.md)。

后续实施见[第七轮记录](../design/spectrum-rhythm-iteration7.md)。本文保留源码审计时的事实与待验证设计；其中局部活动、频带变窗和持续滤波器现已作为独立候选实现，变窗原生响应已获用户确认。

日期：2026-11-12。继续研究用户所说的“上方视频有节奏流动，下方只有一点微弱流动”。只使用既有 YouTube 素材作试听入口，不按它的频点、BPM、画面时刻或目标峰高设计参数。本轮完成源码审计与 UI 高度修正；下面的算法消融为待验证设计，不冒称已经实现或优于当前输出。

## 本轮最重要的两个新发现

**变化发生在哪里，应当保留到驱动层。** LedFx 的 filtered melbank 不是一个共同重音数，而是逐频带的背景差向量。我们当前的新 spectral novelty 虽然检测了谱形变化，却把它汇总为一个标量，最终仍用一个共同动作乘各带谱形。这可以补起跳，但不会单独决定哪个局部峰现在应该更活跃。

**每个频带怎样建立和退出，可能由分析器本身决定。** 活跃原生组件 foo_vis_spectrum_analyzer 的 SWIFT/Analog-style 是持续状态滤波器组，CQT 是各带不同观察长度的 Goertzel bank。它们不是只在统一 FFT 后多加一个回落参数。不同频带可具有不同的记忆和反应时间，并承担相应的分辨率、振铃和延迟代价。

这两项都有固定版本的真实源码依据，且不需要某首曲目的特定频点。它们提供下一轮更具体的检验方向，未证明它们就是参照视频的 AE 内部算法。

## 核查了哪些实现，是否仍活跃

活动日期只说明有实现维护，不说明音频效果一定更好。详细 commit、release 和固定源码链接保存在三份专题记录中。

| 实现 | 核查到的维护情况 | 与本问题最相关的机制 | 使用边界 |
|---|---|---|---|
| [LedFx](https://github.com/LedFx/LedFx) | 2026-11-09 HEAD 为依赖维护；10-21 有功能代码，10-12 有音频时钟修复；未归档 | 逐频带背景差、变化谱、独立频带活动 | 同时有全局 max AGC 和 LED 艺术效果，不能整包搬入 |
| [foo_vis_spectrum_analyzer](https://github.com/stuerp/foo_vis_spectrum_analyzer) | 2026-10-11 有分析与绘制代码更新及 v0.13.0.0；未归档 | SWIFT/Analog-style 持续滤波器组、变窗 CQT、局部时间响应 | 主机对齐、声道混合和块内 max 与本原型不同 |
| [projectM](https://github.com/projectM-visualizer/projectm) | 2026-10-13 有渲染代码优化；10-06 发布 v4.1.8；未归档 | 频率方向成形、相对响度、per-point 方程、历史反馈 | 大量流动来自几何或旧图像，并非声学峰位迁移 |
| [WLED](https://github.com/wled/WLED) | 2026-11-06 有固件代码修复；11-09 HEAD 是文本；未归档 | 主峰位置映射、历史注入与传播、局部生命周期 | LED 像素轴经常不代表频率 |
| [audioMotion-analyzer](https://github.com/hvianna/audioMotion-analyzer) | 2026-01-09 有 4.5.4 release；未归档；7 月 push 元数据不等于 7 月有算法更新 | 固定频带的局部谱值、幅度映射、峰帽与柱体分离 | 属于成熟维护实现，不能称为近期每月都在改 DSP |
| [Butterchurn](https://github.com/jberg/butterchurn) | 2026-04-19 HEAD 主要为测试与 Node 维护；未归档 | Milkdrop 频谱、顶点方程、feedback/warp 与真实 preset | 不把近期 CI 维护冒称新的音频算法；部分 API 字段未能核实 |

专题记录：[LedFx / WLED](flow-ledfx-wled.md)、[局部频谱与滤波器组](flow-spectrum-libraries.md)、[projectM / Butterchurn](flow-projectm-butterchurn.md)。研究核对了一手代码，没有把这些库全部编译并跑在当前音乐上，不能据维护日期排列主观效果优劣。

## “流动”至少有三种不同来源

1. **局部峰簇的消长。** 频率坐标固定，但不同声部先后增长和退出，轮廓、肩部、重心自然改变。audioMotion 和 foo_vis 的固定频带路径支持这一点；不必先给峰加横向速度。
2. **声学峰位确实变化。** 滑音、音符交替或谐波变化，经过有足够分辨率的分析显示在新位置。频带过粗、长记忆或空间核过宽，可能让这类变化变成叠加与迟缓换位。
3. **艺术性的空间运动。** 搬运旧像素、warp 上一帧、用时间方程改写 x/y、从邻频历史位置取样，都能产生流动外观。projectM、Butterchurn、WLED 有明确实现，但不能据此把屏幕位置继续解释为当前声音频率。

峰值标记的下落另外计算。audioMotion 的 gravity 和 foo_vis 的 PeakValue/hold 不应与谱体局部运动混为一项。

## 当前原型的结构性限制

### 1. 新检测保留了起跳，汇总时丢掉驱动的位置

[SpectralNovelty.h](https://github.com/Italink/SpectrumEngine/blob/a38de3ce71ef12f4610f02fe5b1fd16cb4b4a45e/Demo/SpectrumMotionPrototype/SpectralNovelty.h)先得到各带正差，随后做：

```text
novelty = sqrt(sum_b(delta[b]^2))
novelty -> one common spring motion
```

例如变化只发生在频带 B 和只发生在频带 C，可以得到同一个 novelty 值。汇总后的驱动不再携带 B/C 的区别；[MotionAnalyser.cpp](https://github.com/Italink/SpectrumEngine/blob/a38de3ce71ef12f4610f02fe5b1fd16cb4b4a45e/Demo/SpectrumMotionPrototype/MotionAnalyser.cpp)第 13 号候选仍将该共同动作乘在整个 rawCommonShape 上。

显示的谱形仍保留频带位置，因此不能说整个输出丢掉了频率信息。实际缺口是：新声部出现时，旧声部也会收到同一个共同动作强调。它更容易表现成全谱呼吸，局部活动只能依赖下面那条谱形自己缓慢改变。这能解释为什么增加全局 novelty 后仍只看到部分流动。

### 2. 共同标量无法自行创造局部相位关系

只看共同分量，若 `h[b,t]=s[b,t]*g[t]`，且一小段时间内 s 不变、g 为正，则归一化轮廓、argmax 和质心都不随 g 改变。增大共同动作只会改变高度。

完整输出还有底层混合、时间状态和 clipping，不能将这个简化结论冒称全输出的严格不变性。但它明确说明：要解释独立峰簇的先后与消长，必须检查局部谱形、局部活动状态或明确的空间演化，不能只继续调共同弹簧。

### 3. 峰位置的刻度和峰宽本来就不细

当前 40–12000 Hz、64 个 log bands，每带比例为：

```text
ratio = (12000/40)^(1/64) = 1.09321358
centsPerBand = 1200*log2(ratio) = 154.29 cents
```

即一个 band 约 1.54 个半音。默认 sigma=1.5 柱的 Gaussian 权重本身，半高全宽约为 544.99 cents，约 5.45 个半音。后续幂映射、叠峰和时间处理会改变实际轮廓，不能把这个核宽当作逐帧测得的峰宽。

当前还是 `max_j(K[i,j]*magnitude[j])` 最大包络，多柱可由同一个来源主导；它不是追踪峰身份，也不是守恒的空间扩散。原始 FFT2048 在 44.1 kHz 下 bin 间隔约 21.53 Hz，增加显示柱数或曲线插值不能补出窗中不存在的频率信息。

这些都是当前配置的普遍性质，不是根据该音乐找到的频率参数。不能据此直接挑一个更窄范围追参照峰的位置。

### 4. 统一长 release 会同时留下旧声部

raw/fast shape 使用同一 6 ms attack、160 ms release。若某带目标直接降到零且没有后续驱动，100 ms 后仍有 `exp(-100/160)≈53.5%` 的状态。真实输入和底层混合会改变最终柱高；这个计算只说明统一长记忆可能让旧峰持续覆盖新峰。

## 最值得借鉴的两个实现细节

### LedFx：把活动谱保留为向量

固定源码 `156bcb247ff5a7ff69826c7f6a98837a9a6a9ee0` 的 `ledfx/effects/melbank.py` 324–352 行：

```text
M[b] = asymmetricFollower(A[b])
D[b] = differenceFollower(A[b] - M[b])
```

`M` 和 `D` 都逐带保存。`WavelengthAudioEffect` 读取的是 `filtered=True` 的整条活动谱。源码此处没有显式 half-wave；若我们取 `max(0,D)` 用于正柱高，必须记录为本项目改动。

默认 60 次/秒时，common follower 的 rise alpha=.01 对应约 1.658 秒；diff follower 的 decay alpha=.15 对应约 102.55 ms。转换公式为 `tau=-1/(updateRate*ln(1-alpha))`。本项目必须改用明确的秒和音频 hop 推进，不能把每调用一次的 .01/.15 直接复制过来。

其全局 max AGC、频带定义、前置幂映射也会改变效果，应保留为独立因素。真正可先借鉴的是**逐带变化位置没有提前压成一个数**。

### foo_vis：让分析器拥有频率相关的时间尺度

固定源码 `69d221d32772a5d07270230e9163c623fc5f930e` 的 SWIFT 每带递推复数 pole：

```text
r_b = exp(-(4*bandwidth_b*eta + 2000/T_ms)/Fs)
z_b[n] = r_b*exp(i*omega_b)*z_b[n-1] + (1-r_b)*input[n]
```

其状态跨调用保留。较窄带往往记忆更长，较宽带响应更短；级联又会增加建立时间与群延迟。CQT 则按带宽选择各带 Goertzel 观察长度，不是同一种持续 IIR。

移植比较必须同时处理：只喂新增样本、声道按相同规则聚合、幅度标定、端点/块内 max 的区别，以及因果对齐。原库 FFT/CQT 主机默认窗口末端可位于播放时刻之后，不能复制这个设置来让本原型看似提前起跳。

## 下一轮可解释的实验顺序

下面是研究导出的实施设计，尚未加入页面算法，不把更多候选名称当作效果改进。

| 顺序 | 改动 | 固定条件 | 主要观察 |
|---|---|---|---|
| 1 | 将逐带活动保留到驱动，不先汇总成全局 novelty | 相同音频、band 输出、频率轴、空间核、显示参考与绘制 | 新活动能否只强调相关峰，旧峰能否独立退出；保持持续音底层 |
| 2 | 比较局部时间响应：统一 release、局部 peak follower、较短局部记忆 | 固定第 1 项采用的输入和控制 | 连续音符是否堆积，局部起落是否被同一共同动作掩盖 |
| 3 | 在同一个 Goertzel 分支比较固定观察长度和带宽相关观察长度 | 相同 band 中心、Hann 与 coherent-gain 标定 | 各带建立/退出时标、频率分辨率代价；不将跨 backend 差异称为单变量 |
| 4 | 单独评价持续 SWIFT/Analog-style 滤波器组 | 固定 hop、声道定义和幅度单位，先移除额外长 release | 局部振铃、时延和峰簇消长；不把振铃当作音乐事件 |

几何曲线可另用同一数据比较柱体与 spline，但不改驱动。history scroll、warp、邻频 transport 等艺术运动需有单独的用途和解释，不能在尚未保留局部音乐信息时先用它们制造横移。

验证准则也不依赖曲目：稳定频带不凭空横移；等能量的局部新活动能被区分；弱新声部不必让持续强声部重触发；固定输入增益的有效信号域行为可解释；不同音频 chunk 分割不改变历史；所有过去输出不依赖未来样本。理想性质检查不能替代真实音乐试听，网站仍只保留当前指定素材。

## 本轮已完成的 UI 修正

用户要求的是下方频谱区域的 UI 高度 ×3。已撤掉前一次误加的柱高增益，desktop canvas 从 98 px 改为 294 px，窄屏从 90 px 改为 270 px。C++ 分析值、网页 recorded frames 和峰高数字均按原标度显示，没有为了填满更高的区域改算法。

Edge CDP 实测三行分别为 294/294/294 px，窄屏为 270/270/270 px；4.8 秒的原始峰高仍为 0.21/0.24/0.15，显示增益为 1。页面已重新打开。算法源码未在本轮改动；源码研究与上述建议不能冒称新的流动效果已经通过主观验证。
