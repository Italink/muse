# 第六轮：通用 novelty 驱动与频谱分辨率消融

原型与实验脚本已从当前构建移除；本页相关源码和命令对应[清理前快照](https://github.com/Italink/SpectrumEngine/tree/a38de3ce71ef12f4610f02fe5b1fd16cb4b4a45e)。当前入口与迁移见[仓库清理](repository-cleanup.md)。

历史记录。当前原型见[第七轮](spectrum-rhythm-iteration7.md)：逐频带活动、变窗原生响应与连续滤波器已接入，用户已认可变窗原生响应作为后续基线。

日期：2026-11-11。基线为 `2d80060`。唯一试听素材仍是用户指定的 [YouTube cT2nu16IB3g](https://www.youtube.com/watch?v=cT2nu16IB3g)。本轮不根据该曲的频点、BPM、画面时间或柱高调参，全部候选保持 40–12000 Hz、64 个 log bands。

## 通用依据与本项目假设

需要分别处理当前声音、相对历史的新变化和视觉动作：

```text
audio -> band amplitude / energy
current + past -> energy rise / spectral novelty
novelty + motion state + amplitude -> displayed height
```

持续音可以有较高幅度和较低 novelty；等响度的新音可以有明显谱变化和很小的总能量变化；速度冲击即使检测及时，也需要时间才能形成位移峰。这些性质均不依赖曲目的音高和节拍。

[通用理论研究](../research/general-rhythm-motion-theory.md)核查了 SuperFlux 原论文与作者实现、JUCE BallisticsFilter、SPL differential envelopes、解析 damped spring、AE 表达式及 Adobe 官方参数。它们支持上述职责拆分，未证明某种组合对所有音乐最佳，也未公开 AE Audio Spectrum 的完整内部算法。

本轮实际采用的是**本项目的谱形归一化正差候选**，不是 SuperFlux 的原样移植。SuperFlux 的历史邻频 max 还有抑制 vibrato 的职责；本轮新候选未加入这一步，不能声称已经解决颤音误触发。

## 已确认的共同驱动遗漏

第五轮默认综合模式的共同重音，主要由短时总能量和低频能量的相对上升决定。总能量近似不变而音符改变时，该路径可能没有新事件。原有局部区域虽有谱变化检测，其结果没有完整补入这一共同驱动。

新增 [SpectralNovelty.h](https://github.com/Italink/SpectrumEngine/blob/a38de3ce71ef12f4610f02fe5b1fd16cb4b4a45e/Demo/SpectrumMotionPrototype/SpectralNovelty.h)，在短窗功率上计算：

```text
q[b] = sqrt(P[b] / sum(P))
delta[b] = max(0, q[b] - history[b])
novelty = sqrt(sum(delta[b]^2))
history = EMA(q, tau=32ms)
```

比较使用更新前的 history，随后才推进状态。整个输入及历史乘固定幅度增益 `g` 时，`P` 和 `sum(P)` 同乘 `g²`，因此 q 与 novelty 保持不变。这个归一化**只用于检测谱形变化**，不承担响度表达；显示侧独立保留幅度候选。

自适应阈值使用历史 novelty 的均值 `mu` 和平均绝对偏差 `d`，二者时间常数均为 450 ms：

```text
threshold = max(0.04, mu + 1.5*d)
score = clamp((novelty-threshold) / max(0.04, 3*d), 0, 1)
```

32/450 ms 和阈值系数是公开的工程初值，未用该视频优化，也不是来源规定的通用最佳常量。稳态正差趋于零，谱形改变会产生响应；邻近音、颤音及混合声部仍可能形成假事件。

综合候选取既有能量驱动和 gated spectral score 的最大值。保留原来的触发滞回、100 ms 最小间隔与绝对静音条件，重触发规则仍是抬起位置并清零速度，然后用相同解析 spring 收落。没有新增 BPM 预测或曲目分类。100 ms 间隔可能合并快速连击，这是当前限制。

总能量近零时清空 novelty 历史；既有绝对 gate 也保留。因此严格的增益不变性有有效信号域条件，不能扩展到任意接近静音的输入。

## 默认三行的比较含义

| Native row | 页面名称 | 与前一行的关系 |
|---|---|---|
| 7 | 快起跳 · 快谱形 | 第五轮能量驱动基线，保留相对谱形和弹性回落 |
| 12 | 谱变化 · 同一谱形 | 只替换共同驱动，加入 spectral novelty；谱形、底层和动作参数相同 |
| 13 | 谱变化 · 保留幅度 | 同一新驱动，改用既有原幅度谱形，并保留持续音底层 |

第 13 行同时改变幅度表示和底层比例，是完整候选，不称为只改一项的实验。第 7/12 行仍有谱峰归一化，故不能用它们宣称已经保留全部声音强弱。第 13 行不按当前帧最大峰或整曲最大值重新拉满。

## 与曲目无关的性质验证

[spectral-novelty-check.cpp](https://github.com/Italink/SpectrumEngine/blob/a38de3ce71ef12f4610f02fe5b1fd16cb4b4a45e/docs/research/experiments/spectral-novelty-check.cpp)直接调用实际 C++ 模块，用非音频的功率向量验证数学性质，不向网站增加其他音乐 case：

| 检查 | 结果 |
|---|---|
| 同一谱形、输入幅度持续变化 | 谱变化为 0 |
| 静音 | strength 为 0 |
| 总能量相同，从一个频带切换到另一个 | 首次 change=1、strength=1 |
| 换音后保持稳定 | strength 收敛到 0 |
| 同一变化序列的功率缩小至 `1e-6`，即幅度衰减 60 dB | change/strength 最大差约 `2.89e-15` |

这些检查证明模块符合所述性质，不证明真实音乐的 onset 准确率。它们也不证明每个谱变化都应成为视觉重音。

同一当前视频另做输入增益对照：幅度乘 0.5 和 0.25，在后者分析 RMS 高于 −60 dBFS 的 4145 帧中，novelty 和 gated strength 的 CSV 最大差均为 0。这个门限只用于检查统计，没有加入算法。所有帧一起比较时，近零能量状态切换和绝对 gate 分别造成约 0.4401 和 0.4300 的最大差，明确记录在结果中。没有声称静音附近严格不变。

相同输入只推进前 8 秒，得到的 1371 帧与完整分析的对应前缀在**全部 CSV 字段**上最大差为 0。分析只依赖已收到的样本，未做未来分析或回填。

旧第 0–7 行与第五轮逐柱最大差为 0；新增 novelty 前后的第 0–11 行逐柱最大差也为 0。原共同控制轨迹保持不变。当前素材的新共同事件为 57 次，旧路径为 49 次；数量变化不是识别率，且新事件可能提前占用 refractory 而抑制后来的旧事件，不能解释为只补了 8 个正确重音。

新默认三行平均目标截顶比例分别为 0、0、约 0.0106%。这些数值不代表主观动感已达到参考。

## 保留的窗口与峰形消融

窗长和聚合是通用 DSP 条件。本轮先前实现的候选保留为另外两组，不按视频的峰位置改频率范围。源码依据见 [frequency-pipeline-sources.md](../research/frequency-pipeline-sources.md)。

| Native row | 处理 |
|---|---|
| 6 | 原 2048 Hann、带内功率积分 |
| 8 | 只将谱形改为 8192 Hann，短能量与控制不变 |
| 9 | 稳定时长窗，瞬态时短窗接管 |
| 10 | 同第 9 行，空间核由 1.5 柱缩为 0.6 柱 |
| 11 | 同第 10 行，长窗改为标定的带内 tone peak |

各声道分别 FFT 后平均功率。两种窗的 integrated power 采用相同物理 band 边界与窗能量标定；band peak 使用 `ENBW_bins=N*sum(w²)/(sum(w)²)` 转成 coherent-gain tone spectrum。band peak 不是带内总能量，对离 bin 中心的单音仍有 scalloping；不能保证对噪声与宽带信号等值。

双时标使用当前短能量与长窗 RMS 比例及旧重音强度决定 trust，并以有上限的增益匹配当前能量。它可以改善能量突增时的谱形响应，仍不能保证等响度换音时及时获得长窗的新音高。本轮新 novelty 仅加入独立短窗动作候选，没有顺便改动旧双时标来混淆比较。

为避免只看首个截顶重音，选取相同的 29 个后续事件：发生在 3 秒以后、180 ms 观察窗内、三条路线都没有截顶、峰值不在窗边、相对窗首有明显上升。

| 相同事件集合 | 事件后最大柱高达峰时间中位数 | 峰高中位数 |
|---|---:|---:|
| 短窗 | 40.63 ms | 0.425 |
| 长窗直接替换 | 116.10 ms | 0.242 |
| 双时标 | 40.63 ms | 0.400 |

达峰时间受旧峰、谱形与控制共同影响，不是检测延迟或整曲统一时延。结果支持“不能只加长 FFT 就期待动感增强”，未证明双时标解决所有换音迟滞。

![窗口时序与新增谱变化驱动的独立对照](../research/figures/rhythm-iteration6-resolution.png)

## 页面、Qt 与复现

本机对比页（历史生成文件 `build/research/rhythm-motion/rhythm-comparison.html`）默认显示第 7/12/13 行；另外可切换窗口、空间核与聚合、第五轮动作组。每组只显示三行，始终只有同一个视频。切组不改变播放状态或位置，canvas 已标出物理频率。

Qt Release 构建通过；同一视频分别运行 rhythm、peaks、motion，导出行数为 14/7/7。网页验证了播放、暂停冻结、前后拖动、循环、四组数据与标题映射，以及播放中切组；未发现 JavaScript 异常。正式 `src/` 引擎未改动。

采集器与性质检查使用现有 MSVC 环境构建。完整采集方式沿用上一轮；另用同一输入的 `scale=0.5`、`scale=0.25` 和 `maxSeconds=8` 分别生成 `-half-gain.csv`、`-quarter-gain.csv`、`-prefix.csv`，无需新增素材。

```powershell
. E:\Qt\qtbase-dev\enable-dev-env.ps1
cmake --build --preset windows-msvc-release --target SpectrumMotionPrototype --parallel 8
cl.exe /nologo /EHsc /std:c++17 /O2 /utf-8 /I Demo/SpectrumMotionPrototype docs/research/experiments/spectral-novelty-check.cpp /Fo:build/research/rhythm-motion/ /Fe:build/research/rhythm-motion/novelty-check.exe
python docs/research/experiments/rhythm-iteration6-analysis.py
python docs/research/experiments/rhythm-motion-report.py
```

[测量脚本](https://github.com/Italink/SpectrumEngine/blob/a38de3ce71ef12f4610f02fe5b1fd16cb4b4a45e/docs/research/experiments/rhythm-iteration6-analysis.py)保留旧基线 CSV 与本轮窗口候选 CSV 的核对，文件位于 ignored 的本机缓存中；重现历史对照需要相应基线采集。详细记录见 [results.json](../research/experiments/rhythm-iteration6-results.json)。[浏览器检查脚本](https://github.com/Italink/SpectrumEngine/blob/a38de3ce71ef12f4610f02fe5b1fd16cb4b4a45e/docs/research/experiments/check-rhythm-video.cjs)使用 Node 内置 WebSocket 和独立 Edge CDP 实例，端口可通过命令行指定；音视频缓存均不提交。

当前得到的是有公式依据、可检验的独立候选。仍需继续验证颤音和密集重触发、低频分辨率与弱声部的表现；没有将事件数、峰谷比或更高的柱体当作已经达到 AE 节奏感的证据。
