# 当前节奏方案的结构审计

原型与实验脚本已从当前构建移除；本页相关源码和命令对应[清理前快照](https://github.com/Italink/SpectrumEngine/tree/a38de3ce71ef12f4610f02fe5b1fd16cb4b4a45e)。当前入口与迁移见[仓库清理](../design/repository-cleanup.md)。

日期：2026-11-11。审计基线为 `afffbf2` 的 `MotionAnalyser.cpp`，使用用户当前指定的 [BV1Wy4y1h74j](https://www.bilibili.com/video/BV1Wy4y1h74j/) 音轨。问题是：为何已经有事件检测和弹簧，仍会呈现频谱跟随感？本记录不把候选机制归因为 AE 成片的内部实现。

用户随后将唯一素材换为 YouTube cT2nu16IB3g。本审计保留为变更前的代码诊断；新的短窗检测、共同动作和速度激励实验见[第四轮记录](../design/spectrum-rhythm-iteration4.md)。

## 源码能确认的缺口

| 当前代码事实 | 对动作的含义 | 不能据此断言 |
| --- | --- | --- |
| `analyse()` 计算 `energyRise`、`bassRise`、`fluxStrength`、全局事件及 `accentEnvelope`，但 `rhythmStudy` 调用 `analyseRhythm(bandPower,gain,gate,dt,time)`，不将这些全局量传入；输出 `accent` 被局部最强值覆盖，计数被局部事件和覆盖 | 当前网页的局部冲击、局部弹性没有旧方案的共同重音驱动；全局检测仍在计算，却不参与这两行的高度路径 | 不是所有算法都应全谱共同动作；是否需要共同驱动须同曲比较 |
| 12 区分别检测谱变化、触发、估计间隔；没有跨区事件合并、主次排序或稳定的大组动作控制 | 相近时刻的多个小变化会分别更新动作，容易形成持续碎跳；Gaussian 邻峰传播只把同帧局部峰扩散到相邻柱 | 12 区事件不等于 12 个乐器，也不能仅凭事件多认定误检 |
| 事件后的 32 ms 内，每帧用当前 `magnitude` 及 `regionPeaks` 构造 `profile*impact`，更新 `rhythmPulse` | 重音会启动独立衰减尾部，但冲击高度仍主要由当时的谱幅决定；还没有独立的“谱形权重 × 动作强度”路径 | 不能说这版完全没有事件动画；32 ms 之后的指数尾部确实独立存在 |
| 弹性行保留 `rhythmSpring` 和 `rhythmVelocity`，以每个 band 的 `impulses[i]` 为运动目标 | 这是实际的二阶阻尼响应；同时也是对局部幅度目标的动态追随。事件不直接注入一次独立的速度/能量冲击 | 不能把它说成假弹簧，也不能把更强振荡直接等同于更好节奏感 |
| 谱形与 novelty 都使用同一份 2048 点 Hann 功率谱；约 16 ms 的 `rhythmHistory` 是该谱的历史跟随 | 没有真正的短窗瞬态分析与较长窗谱形分析双路径。48 kHz 时 FFT 窗跨度约 42.7 ms、bin 间隔约 23.4 Hz | 不足以证明必须增加第二个 FFT；需先确定差距主要是延迟还是动作结构 |
| 背景 RMS 使用上升约 0.7 s、下降约 7 s 的跟随；`rhythmBaseline` 自身也做 attack/release | 已有背景适应和时间平滑，但没有把谱形归一化成独立权重并赋予单独的较慢变化时间 | “已有慢状态”不等于“动作与形状已经解耦” |

源码定位：[MotionAnalyser.cpp](https://github.com/Italink/SpectrumEngine/blob/a38de3ce71ef12f4610f02fe5b1fd16cb4b4a45e/Demo/SpectrumMotionPrototype/MotionAnalyser.cpp) 的 `analyseRhythm()` 与 `analyse()`；对应基线中的约 L174–277、L322–344、L403。

### 为什么当前冲击仍保留很强的幅度跟随

设某柱显示幅度为 `m`，所在区峰值为 `P`，事件强度为 `s`。忽略截顶和小底噪，当前冲击目标为：

```text
profile = (m / P)^0.75
impact  = 2.2 * P * (0.4 + 0.6*s)
target  = 2.2 * m^0.75 * P^0.25 * (0.4 + 0.6*s)
```

这是从代码直接展开的数学关系。固定事件强度时，将整段谱幅乘以 `g`，目标仍约乘以 `g`。事件主要改变采样时机与衰减，尚未形成相对独立、可主导一簇柱子整体动作的控制量。

## 当前唯一视频的输出测量

读取现有 `build/research/rhythm-motion/video-BV1Wy4y1h74j.csv`，没有重新实现检测器或改变输入：

- 记录覆盖约 88.917 秒，12 区累计事件 3295 次，各区 233–320 次。
- 将事件时间按距上一组起点 60 ms 归并，得到 560 组，约每秒 6.30 组。这是观察统计，不是人工标注的音乐重音数量。
- 全柱平均高度与直接跟随基线的相关系数：短促行约 0.752，弹性行约 0.718。它们已有实际变化，不能称为数值上完全相同。
- 平均高度的 P10/P90：基线约 0.395，短促约 0.161，弹性约 0.167。间隙确实降低，但该统计没有衡量哪次声音应成为动作主角，也没有衡量跨频段的协调起跳。

这解释了为什么此前的数值检查能通过，而用户仍认为“像简单跟随”：检查了输出起伏和诊断信号，尚未验证音乐中的动作主次与协调方式。

## 一手资料支持哪些改法

| 参考 | 实际支持的机制 | 本次使用边界 |
| --- | --- | --- |
| [Dan Ebberts：Audio Trigger](https://www.motionscript.com/design-guide/audio-trigger.html) | 音量越阈后，以距触发的时间启动独立衰减动作；示例的振幅、频率和衰减由动作参数控制 | 其示例处理图层 scale；移到柱高属于本项目的设计实验。当前追随移动目标的二阶系统与其事件重启动画并不相同 |
| [Sound Keys：Ranges](https://help.maxon.net/rg/en-us/Content/html/11-Sound-Keys-ranges.html) | Average、Peak、On/Off Trigger 分开；Trigger 越过区域后映射到 Output Max，falloff 和 Output Min/Max 可独立设定 | 支持把事件检测与输出动作尺度分开，不证明特定视频用了此插件 |
| [projectM：Loudness.cpp L29–60](https://github.com/projectM-visualizer/projectm/blob/eae22de40144ee8ded92f3c04b93a4c2f82adcc0/src/libprojectM/Audio/Loudness.cpp#L29-L60) | 当前或短期频带量除以长期背景，输出相对突出程度，交给 preset 决定表现 | 不是 BPM 或完整 onset。可参考相对背景，不应把 bass/mid/treb 索引原样作为本项目分频公式 |
| [公开 AE JSX L94–125](https://github.com/justixas-git/after-effects-audio-visualizer-script/blob/56a6db308aa9b78ac1422ca1ca28402d643dc72e/Audio_Visualisation.jsx#L94-L125) | 不同频率范围的多个谱层保留自身细节，同一个 Main Amplitude 调节 Maximum Height | 证明共同动作尺度调制多份谱的做法存在；未在本机执行工程，不能认定当前视频使用同链路 |
| [Gist：OnsetDetectionFunction.cpp L63–182](https://github.com/adamstark/Gist/blob/d6a921b3cd3a642123767a7c27699ac160fe8fd1/src/OnsetDetectionFunction.cpp#L63-L182) | 正向能量差和正向谱差是连续描述量，调用方仍需做事件选择和输出映射 | 引入 ODF 不会自动得到音乐主次、拍网格或连贯动作 |
| [CAVA：邻峰传播 L275–314](https://github.com/karlstav/cava/blob/5eb61ec68fbd26e729069e9f14d1e8bb31af1bc4/cava.c#L275-L314) | 同一帧内将强峰扩散到邻柱，改善频率方向连续性 | 不提供跨时间的共同节奏动作，不能替代上面的动作控制 |

本轮重新读取了 Dan Ebberts、Sound Keys、projectM 原始页面/源码，并核对本机保留的固定版本 Gist、AE JSX 与 CAVA 源码。没有取得 BV1Wy4y1h74j 的 AE 工程。

## 推荐的最小实验

优先验证**当前缺失的共同动作驱动**，保留用户已认可的弹性响应作为比较基点。

1. 仍只用当前视频。固定频率范围、band 数、空间核、画法和总体显示尺度，保留旧弹性行。
2. 增加一条明确分开的路径：较慢变化并归一化的谱形权重 `S[i]`，乘以由相对突出程度/新事件驱动的动作包络 `E`。全局或少量大组共享 `E`，各柱继续保留不同的 `S[i]`。先比较共同运动是否解决碎跳，而非同时更换 FFT、BPM 和几何。
3. 动作强度由重音显著程度及受控映射给出，保留弱重音与强重音的差别；不在每次事件时直接复制完整瞬时频谱幅值作为动作高度。对没有明显新重音的持续段，保留少量谱形活动。
4. 如果共同动作仍起得迟，再独立比较短窗检测/较长窗谱形，或事件对弹簧的速度激励。不要先调得更软、更慢来掩盖触发和动作层次的问题。

应观察：主重音前后能否形成清楚的蓄落/起跳/回收，局部峰是否保留各自细节，连续音是否被错误激励，密集段是否一直挂高，以及相邻小事件是否打断大动作。比较基准须包含同一用户视频的实际动态回放；全柱平均值相关性和峰谷比只作辅助。

目前没有证据支持将“漏实现了某个 AE 原生 beat 算法”作为结论。可以确认的是：已研究过的**共同尺度调制与独立动作映射**还没有进入当前网页使用的主路径；这比继续仅调弹簧阻尼更值得优先验证。
