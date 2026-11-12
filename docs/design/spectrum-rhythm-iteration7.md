# 第七轮：变窗原生响应与连续滤波器

原型与实验脚本已从当前构建移除；本页相关源码和命令对应[清理前快照](https://github.com/Italink/SpectrumEngine/tree/a38de3ce71ef12f4610f02fe5b1fd16cb4b4a45e)。当前入口与迁移见[仓库清理](repository-cleanup.md)。

日期：2026-11-12。基线提交 `6855ab5`。本轮把[流动机制审计](../research/spectral-flow-audit.md)中的局部活动和分析时标落实到 C++，在同一 [YouTube cT2nu16IB3g](https://www.youtube.com/watch?v=cT2nu16IB3g)上反复比较。用户先认可“变窗 · 原生响应”的方向，随后明确确认“变窗 · 重叠覆盖”为主方案；第 19 行保留历史参考，第 20 行作为当前确认基线。

## 当前主方案与来源

Qt 默认只显示并选中第 20 行，网页默认以第 20 行为首并标记主方案。已启动 Qt 原生窗口，加载同一视频的音频循环播放；窗口状态确认 `displayedRows=[20]`、`focusedRow=20`、`audible=true`，播放与分析位置正常推进。在相同 audioTime 核对 Qt 实时快照与网页所用 C++ 采集，第 20 行逐柱最大差约 `4.99e-10`，与 CSV 九位有效数字一致。

主要参考是 [foo_vis_spectrum_analyzer 的 CQTAnalyzer.cpp](https://github.com/stuerp/foo_vis_spectrum_analyzer/blob/69d221d32772a5d07270230e9163c623fc5f930e/Analyzers/CQTAnalyzer.cpp)：按各 band 的带宽选择 Goertzel 观察长度。因果末端取窗、各声道分别分析后平均功率、RMS 音调标定、最短两 hop 的 Hann 重叠覆盖，以及移除主分支统一长回落，是本项目的适配与组合。它不是该组件的完整原样移植，详细边界见下文。

作者链可继续追到 TF3RDL 的 Web FFT/CQT 分析器；Constant-Q 的理论依据及本项目适配边界见[策略来源核查](../research/foo-strategy-provenance.md)。

所有候选继续使用 40–12000 Hz、64 个 log bands、256-sample hop、相同空间核和固定显示参考。没有针对该曲的频点、BPM、画面时间或柱高选参，没有改视频音画偏移，也没有添加网站音乐 case。频谱 UI 高度继续为三倍，显示增益保持原值。

## 探索中的原生参考：第 19 行

[CausalToneBank.h](https://github.com/Italink/SpectrumEngine/blob/a38de3ce71ef12f4610f02fe5b1fd16cb4b4a45e/Demo/SpectrumMotionPrototype/CausalToneBank.h)按相同的 band 中心计算因果 Goertzel 音调谱。固定窗分支取 2048 samples；变窗分支按带宽分配观察长度：

```text
historyLimit = 8192 samples
regularizationHz = Fs / historyLimit
bandwidth[b] = highHz[b] - lowHz[b] + regularizationHz
N[b] = clamp(floor(Fs / bandwidth[b]), 4, historyLimit)
```

每个 band 从当前及历史样本中取最近 N 个样本，使用 symmetric Hann 和 window-sum 标定。各声道独立计算后平均功率，最后转成 RMS 音调幅度：

```text
amplitude[b] = sqrt(2 * mean_channels(abs(sum(w*x*exp(-i*omega*n)))^2) / sum(w)^2)
```

该定义对中心频率的孤立单音作 RMS 标定，**不是带内积分功率**。它与旧 FFT 管线的宽带/多音值不能保证相等；离中心的单音、噪声及不同窗宽的 ENBW 也会影响高度。跨分析器的整体比较不称为单变量实验。

第 19 行保留变窗本身的时间响应，不再给主分支叠加旧的 6 ms attack / 160 ms release，也不乘共同 novelty 弹簧。44.1 kHz 下，观察窗从 42 到 4839 samples，约 0.95–109.73 ms。低频可保留较长上下文，高频可较快变化；窗口跨度不是统一的端到端延迟。

仍保留相同的 15% 旧 baseline 底层，因此不能称为全输出完全无记忆。其余空间、幂映射与满高参考保持一致。频带中心仍固定，未实现人工横移或跨帧 peak identity tracking。

这个方向改变的是各频带的分析记忆，并移除统一长回落对局部退出的覆盖。时频图可见更细的局部轨迹，但其中也含频带响应时差，不能把每条斜轨迹都认定为真实滑音。用户的试听确认与数学标定是不同证据，分别记录。

## 保护基线后的两个独立候选

### 第 20 行：重叠覆盖

原生快照分支的高频窗可能短于 hop。瞬态落在两次快照之间时，可能只被很弱地观察到。覆盖候选对同一长度规则增加下限：

```text
Ncovered[b] = max(N[b], 2*hop)
```

默认最短为 512 samples，约 11.61 ms，使 Hann 至少有 50% 重叠；最长仍为 4839 samples。该约束来自采样覆盖，不来自该曲节奏。覆盖版主要影响较短高频窗口，在低频和多数常规片段可与原版非常接近，它不是为了制造显著外观差异。

原生快照第 19 行单独保留。工作中的覆盖修正另存为第 20 行，后者与保护的覆盖版 CSV 原第 19 行逐柱最大差为 **0**，没有把两个版本混成同一输出。

### 第 21 行：逐样本连续谐振器组

参考 [foo_vis 的持续 SWIFT 分支](../research/flow-spectrum-libraries.md)，新增两级复数 pole bank：每个新样本都推进各频带状态，分析读取端点状态，不使用由 UI 调用块长决定的 block maximum。

```text
z1[n] = r*exp(i*omega)*z1[n-1] + (1-r)*x[n]
z2[n] = r*exp(i*omega)*z2[n-1] + (1-r)*z1[n]
```

它借鉴持续滤波器结构，未原样移植 foo_vis 的默认参数、声道混合、块内 max 或主机前视。为了给比较一个公开的时间基准，将两级 pole 在中心频率附近的 group delay 对齐到覆盖 Hann 窗的中心：

```text
d[b] = (Ncovered[b] - 1) / 2 samples
r[b] = d[b] / (d[b] + 2)
groupDelayAtCenter[b] = 2*r[b] / (1-r[b]) = d[b]
```

极点位于单位圆内，状态逐样本推进；没有额外共享事件门控或柱体弹簧。这里旋转的是音频频率分量，不能把它混称为视觉弹性回落。

此比较对齐频率中心、孤立音调幅度标度和中心附近的群延迟，**没有同时匹配窗形、频率带宽、ENBW、尾部或所有瞬态响应**。Hann 与两级指数核的建立和退出可以不同；这是候选要检验的差异，不是某个更佳节奏算法的既定证明。

最终页面将已确认的第 20 行作为标记基线，第 19/21 行保留作对照。Qt 默认只显示第 20 行，切换分组可比较三条路线。第 19 行原值继续受到历史回归保护。

![相同标度下的原生变窗、重叠覆盖与连续状态对照](../research/figures/rhythm-iteration7-native-evolution.png)

## 本轮先完成的局部活动消融

[BandActivity.h](https://github.com/Italink/SpectrumEngine/blob/a38de3ce71ef12f4610f02fe5b1fd16cb4b4a45e/Demo/SpectrumMotionPrototype/BandActivity.h)借鉴 LedFx 的逐带背景差，保留变化发生的位置：

```text
background[b] = asymmetricFollower(amplitude[b])
activity[b] = max(0, amplitude[b] - background[b])
```

背景跟随使用 LedFx 在默认 60 Hz 下的系数换算：rise alpha=.01 对应约 1.658 s，decay alpha=.99 对应约 3.62 ms。本项目按实际音频 dt 使用指数递推；正向整流是本项目对柱高的选择，未冒称 LedFx 原差分代码已有 half-wave。没有整包移植其 max AGC、Melbank 或前置幂映射。

| Native row | 变化 |
|---|---|
| 13 | 第六轮共同 novelty 动作，原值保留 |
| 14 | 活动向量替代共同动作，仍用 6/160 ms 时间响应 |
| 15 | 与第 14 行相同，仅将活动 release 改为约 102.55 ms |
| 16 | 连续原幅度控制，不乘共同动作，也不减逐带背景 |
| 17 | 固定窗 Goertzel，保留额外 6/160 ms 平滑 |
| 18 | 变窗 Goertzel，同样保留额外 6/160 ms 平滑 |
| 19 | 相同变窗，主分支关闭额外平滑；前版参考 |
| 20 | 覆盖窗口下限；用户最终确认的主方案 |
| 21 | 对齐覆盖窗中心时标的连续谐振器候选 |

第 14/15 行保留原幅度底层，再叠加逐带活动；幅度参考、空间核与幂映射一致。活动不大于对应输入幅度，整体也不大于第 16 行连续谱体，均由实际数据检查通过。

在当前素材有效区，第 14 行与第 16 行柱高总和之比约 **0.8775**，说明局部活动仍较接近连续谱体；不能仅凭它比旧共同门控更高，就宣称已解决流动。这个消融促使本轮继续推进变窗及原生响应。

![实际输出与仅用于诊断的空间比例](../research/figures/rhythm-iteration7-local-flow.png)

上图右列按每个时刻的柱高总和归一化，仅用于观察局部分布；它不进入 C++ 驱动或网页显示。

![分开检查局部活动、观察长度与附加平滑](../research/figures/rhythm-iteration7-timescales.png)

## 已完成的验证

- 旧第 0–13 行与第六轮逐柱最大差为 0；增加音调分析器前后的第 0–16 行最大差也为 0。共同事件和原动作轨迹保持不变。
- 同一视频只推进前 8 秒，1371 帧的全部 CSV 字段与完整分析对应前缀最大差为 0；没有未来特征或回填。
- 局部模块检查了固定增益、恒定输入收敛、静音、时间分段，以及新增一个频带不改变其他频带的残差；后者验证的是模块，完整显示仍有共同电平适应和空间核。
- 四条音调分支在预先选择的五个 band 中心作单音标定，最大相对误差约 **0.389%**；反相立体声功率与固定增益缩放检查通过。这不是宽带能量等值证明。
- 覆盖窗与连续状态均用 hop 内八个不同脉冲位置检查没有落入观察盲区；未将这种理想输入测试解释为真实重音识别率。
- 谐振器中心群延迟与目标窗中心的最大数值差约 `1.37e-10 samples`，验证的是公式，不是声卡端到端延迟。
- 同一音频幅度乘 0.5 与 0.25，原始带幅度、局部残差与四条音调幅度的缩放误差不超过约 `1e-9`，与 CSV 九位有效数字一致。绝对 gate 和近零能量仍有有效域限制。
- Qt Release 构建通过；同一文件的 rhythm / peaks / motion 导出 22 / 7 / 7 行，实时预览分析位置正常推进。没有承诺高采样率多声道的全部实时预算。
- 网页验证十个分组的标题与数据映射、播放、暂停、前后拖动、播放中切组与循环，始终只有一个视频，未出现 JavaScript 异常。

默认三行平均目标截顶比例约为 0.1416%、0.1401%、0.1201%。没有逐行自动拉满，也没有根据这些数字选择赢家。

## 复现与文件

实现仍限于独立原型，正式 `src/` 引擎未改动。主要模块为 [BandActivity.h](https://github.com/Italink/SpectrumEngine/blob/a38de3ce71ef12f4610f02fe5b1fd16cb4b4a45e/Demo/SpectrumMotionPrototype/BandActivity.h)、[CausalToneBank.h](https://github.com/Italink/SpectrumEngine/blob/a38de3ce71ef12f4610f02fe5b1fd16cb4b4a45e/Demo/SpectrumMotionPrototype/CausalToneBank.h)和 [MotionAnalyser.cpp](https://github.com/Italink/SpectrumEngine/blob/a38de3ce71ef12f4610f02fe5b1fd16cb4b4a45e/Demo/SpectrumMotionPrototype/MotionAnalyser.cpp)。

```powershell
. E:\Qt\qtbase-dev\enable-dev-env.ps1
cmake --build --preset windows-msvc-release --target SpectrumMotionPrototype --parallel 8
cl.exe /nologo /EHsc /std:c++17 /O2 /utf-8 /I Demo/SpectrumMotionPrototype docs/research/experiments/band-activity-check.cpp /Fo:build/research/rhythm-motion/ /Fe:build/research/rhythm-motion/band-activity-check.exe
cl.exe /nologo /EHsc /std:c++17 /O2 /utf-8 /I Demo/SpectrumMotionPrototype docs/research/experiments/causal-tone-bank-check.cpp /Fo:build/research/rhythm-motion/ /Fe:build/research/rhythm-motion/causal-tone-bank-check.exe
python docs/research/experiments/rhythm-iteration7-analysis.py
python docs/research/experiments/rhythm-motion-report.py
```

采集器在本轮新增 band activity 与各音调分支输出列。接入 Ogg 后，使用 `cmake --build --preset windows-msvc-release --target SpectrumMotionCapture` 自动链接同一解码器；产物位于 `build/windows-msvc-release/Demo/SpectrumMotionPrototype/SpectrumMotionCapture.exe`。采集同一视频的完整、0.5/0.25 增益及 8 秒前缀；历史比较 CSV 保存在 ignored 的本机缓存。分析脚本依赖这些已采集文件，干净 checkout 需先重建采集器及对应历史基线，不能只运行 Python 生成缺失数据。

结果见 [rhythm-iteration7-results.json](../research/experiments/rhythm-iteration7-results.json)，同时保存第 19 行历史参考与第 20 行确认主方案的 SHA256。测量脚本覆盖结果前先核对 digest，并在 ignored 缓存保存 `accepted-native-iteration7.npz` 和 `confirmed-covered-iteration7.npz`。同一输入下若基线变化会直接失败；回归保护不进入音乐算法。测量与绘图见 [rhythm-iteration7-analysis.py](https://github.com/Italink/SpectrumEngine/blob/a38de3ce71ef12f4610f02fe5b1fd16cb4b4a45e/docs/research/experiments/rhythm-iteration7-analysis.py)。本机页面（历史生成文件 `build/research/rhythm-motion/rhythm-comparison.html`）已更新为确认方案组。
