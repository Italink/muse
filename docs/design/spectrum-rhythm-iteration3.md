# 第三轮：用局部重音驱动频谱节奏动作

原型与实验脚本已从当前构建移除；本页相关源码和命令对应[清理前快照](https://github.com/Italink/SpectrumEngine/tree/a38de3ce71ef12f4610f02fe5b1fd16cb4b4a45e)。当前入口与迁移见[仓库清理](repository-cleanup.md)。

日期：2026-11-11。用户明确要求真实迭代动态节奏感，不以逐帧对齐某段 AE 视频作为目标。本轮已实现到 Qt 原型，主视图从七组参数实验切换为三种动态响应；旧实验可切换。

本文保留第三轮的实现与反馈历史。用户之后指出节奏动感仍有明显差距，并换用 YouTube cT2nu16IB3g；当前实现和唯一网页素材见[第四轮记录](spectrum-rhythm-iteration4.md)。

## 试听反馈与后续主线

用户试听后反馈：“弹性回落感觉可以哦”。据此，将第三行“局部重音 · 弹性回落”作为后续迭代的主候选；以 `aba853a` 的实现和当前默认参数作为已获正面反馈的比较基点。该反馈确认了运动方向，未指定新的参数值或要求更强的反弹。

下一轮围绕真实音乐中的起跳力度、回弹幅度和密集段的收落检查；保留频谱跟随与短促冲击作为对照，逐项验证调整是否改善节奏感。

## 要改变的行为

之前七行主要改变同一个持续频谱的幅度标度与峰形，共用时间响应。默认输入又是五个固定频率共包络，因此无法有效比较音乐的动作层次。此次保留持续谱形作为基线，新增独立于持续能量的局部动作：声音有明确强调时起跳，随后自己收落。持续音不会因为一直有能量就一直保持同等力度的动作。

默认改为系统声音，没有输入时显示等待提示。三个比较行使用同一输入和频率布局：

| 行 | 驱动与运动 | 用途 |
| --- | --- | --- |
| 频谱跟随 | 实时谱形，加共同 attack/release | 观察持续能量直接跟随的行为 |
| 局部重音 · 短促冲击 | 局部事件立即起跳，按事件密度收落，保留较低的持续谱形 | 观察重音是否更突出、间隙是否更清楚 |
| 局部重音 · 弹性回落 | 与第二行共用事件及动作目标，以带速度的阻尼响应运动 | 单独判断弹性是否增加动感或带来迟钝 |

## 实现与依据

实现位于 [MotionAnalyser.cpp](https://github.com/Italink/SpectrumEngine/blob/a38de3ce71ef12f4610f02fe5b1fd16cb4b4a45e/Demo/SpectrumMotionPrototype/MotionAnalyser.cpp) 的 `analyseRhythm()`，不是只改标题或显示增益。

1. 每声道分别计算 FFT 功率后平均，再进入显示频带。默认 64 个 log 频带、40–12000 Hz、2048 点 Hann、256 samples hop。高频上限受 Nyquist 限制；低采样率文件的窗跨度会更长。
2. 将频带分入 12 个 log 频率区域。用未乘显示增益的幅度构造 `log1p(20*a/max(backgroundRms,0.004))`，与约 16 ms 历史跟随值的邻频最大值比较，取正向变化。邻频参考用于降低小幅频率摆动带来的误触发；没有声称实现完整 SuperFlux 或乐器分离。
3. 每区聚合变化的 RMS，使用该区过去的均值、绝对偏差和固定小底噪构造阈值。加上能量门、0.24/0.10 触发滞回，以及 45–100 ms 的最短间隔。不同区域可以在不同时间响应。
4. 事件立即启动动作，在其后 32 ms 内继续用**已收到**的幅度补足力度，避免在很早的上升沿冻结成过小的冲击。区域内保留相对谱形，再用邻峰核向相邻柱传播；没有把所有柱设为相同高度。
5. 动作的指数衰减常数为 `clamp(0.38*recentInterval, 55ms, releaseLimit)`。近期同区事件更密集时回落更快，给下一次冲击留下间隙。合法间隔范围为 80–1200 ms；这不是 BPM 或拍网格预测。
6. 输出为较低的持续谱形加局部动作；“重音力度”控制两者比例。第二行用快速跟随，第三行使用解析更新的二阶阻尼响应，共用动作目标；“反弹”只改变第三行阻尼。

设计依据来自已有研究中明确分开的三个环节：谱变化与相对背景提取、声音触发动作、独立 falloff，以及相邻频率的空间联动。见[总研究](../research/realtime-audio-visualization.md)对 Gist、projectM、Sound Keys、Dan Ebberts 与 CAVA 的源码和一手说明。具体组合、阈值及系数是本次实验设计，**没有归因为目标视频或任一工具的内部算法**。

## 已运行的检查

采集器直接复用 Qt 的音频解码及 `MotionAnalyser`，每个 hop 顺序送入音频。完整数值见 [rhythm-motion-results.json](../research/experiments/rhythm-motion-results.json)。没有增加正式测试框架。

| 场景 | 观察结果 |
| --- | --- |
| 静音 | 三行全零，无事件 |
| 持续 440 Hz、5 Hz vibrato | 1.2–5.0 秒稳定阶段均没有重复事件；局部动作行的平均高度约为基线的 15%，保留细微活动 |
| 160/2200 Hz 交替六次冲击 | 合并相邻 60 ms 内的分区事件后得到六次动作；事件后 60 ms，另一半频率区域的峰高不超过主区域的约 0.76%，没有全谱复制起跳 |
| 交替冲击降 20 dB | 仍得到六次合并动作；保留输入电平变化，不声称与原音完全等幅 |
| 19 次加速冲击，间隔从 500 ms 到 125 ms | 短促行出现 19 个分开的输出峰；局部衰减常数缩到 55 ms，最后一秒三行最大高度均小于 0.003 |
| WAV、waveOut、WASAPI | 实际文件解码/运行、播放位置推进、系统采集均取得数据；静音源输出为零 |

下表在各曲 1–20 秒统计所有柱的平均高度。`P10/P90` 越低表示整体动作间隙相对更低；“归一化上升速度”是平均高度导数的 P95 再除以平均高度，降低单纯增益差别的影响。它们只描述动作差别，不是主观节奏感评分。

| 实际音乐 | P10/P90：跟随 → 短促 | 归一化上升速度：跟随 → 短促（每秒） |
| --- | --- | --- |
| Admiral Bob · Choice，鼓与贝斯 | 0.114 → 0.071 | 17.61 → 43.17 |
| Kevin MacLeod · Vibe Ace，Jazz | 0.287 → 0.148 | 12.89 → 34.03 |
| Karissa Hobbs · Let's Go Fishin'，民谣人声 | 0.380 → 0.192 | 16.39 → 41.27 |

三曲各行的平均截顶比例均低于 0.1%。这是“起伏更明显、间隙更低”的数值依据；是否更符合用户对节奏感的判断，需要播放并观看。未完成摇滚曲目的检查，也没有人工标注的真实音乐重音真值。

![真实音乐与加速冲击的三行运动曲线](../research/figures/rhythm-motion-curves.png)

## 直接试用

```powershell
.\demo\SpectrumMotionPrototype\run.ps1
```

Qt 中播放系统音乐即可观察，或点击“打开音乐”。当前网页对比（历史生成文件 `build/research/rhythm-motion/rhythm-comparison.html`）按用户最新要求，仅使用 [BV1Wy4y1h74j](https://www.bilibili.com/video/BV1Wy4y1h74j/)：上方视频，下方当前三种方案；原先的素材选择和其他 case 已从页面移除。

### 当前指定视频：BV1Wy4y1h74j

视频为钱多多快快来发布的《充满活力的音频频谱宣传介绍AE模板》，页面元数据时长约 89 秒；本机浏览器实际媒体时长为 88.917 秒。缓存的 720p MP4 同时包含画面与音轨，SHA-256 为 `9892019c5c6aa67b85d5acd708fdd935fc11a577492b44b8f277a6444c207b89`。

整段音轨按 hop 顺序送入当前 Qt `MotionAnalyser`，未改变算法和参数，也未针对视频谱形拟合。页面只播放一个 `HTMLVideoElement`，下方三行统一读取它的 `currentTime`，每 25 ms 选择当前时刻之前的已记录输出。因此暂停会冻结柱高，拖动会更新到对应位置，循环回到开头时也使用从头计算的状态。

来源、源码 SHA-256、输出帧数和截顶比例见 [video-motion-results.json](../research/experiments/video-motion-results.json)。原视频及 Bilibili 返回的元数据留在 ignored 的 `build/research/video-BV1Wy4y1h74j/`，不提交音视频文件。

已在浏览器检查视频解码、播放推进、暂停冻结、3/47/85 秒拖动、回拖和末尾循环；无脚本异常。页面只有一个视频、三个频谱视图，没有独立音频播放器或素材选择器。

复现当前页面：

```powershell
. E:\Qt\qtbase-dev\enable-dev-env.ps1
New-Item -ItemType Directory -Force build/research/rhythm-motion | Out-Null
cl.exe /nologo /EHsc /std:c++17 /O2 /utf-8 /MD /DNOMINMAX /DWIN32_LEAN_AND_MEAN /I Demo/SpectrumMotionPrototype /I 3rdparty/fftw3/api docs/research/experiments/rhythm-motion-capture.cpp Demo/SpectrumMotionPrototype/MotionAnalyser.cpp /Fo:build/research/rhythm-motion/ /Fe:build/research/rhythm-motion/capture.exe /link build/windows-msvc-release/3rdparty/fftw3/fftw3.lib ole32.lib uuid.lib propsys.lib winmm.lib mfplat.lib mfreadwrite.lib mfuuid.lib
& build/research/rhythm-motion/capture.exe build/research/video-BV1Wy4y1h74j/reference.mp4 build/research/rhythm-motion/video-BV1Wy4y1h74j.csv 1 89
python docs/research/experiments/rhythm-motion-report.py
```

先前检查的音乐来自 [librosa example data](https://librosa.org/doc/latest/recordings.html)，音源文件名与校验和见其[registry](https://github.com/librosa/librosa/blob/main/librosa/util/example_data/registry.txt)。这些仅保留为前述数值检查的历史来源，当前页面不再使用：

- [Choice / Admiral Bob](http://dig.ccmixter.org/files/admiralbob77/61638)，本片为 Brian McFee 整理的鼓与贝斯节选；随附许可文本同时出现 BY-NC 3.0 与 BY-NC 4.0 链接，保留原文于缓存，未重新分发。
- [Vibe Ace / Kevin MacLeod](https://freemusicarchive.org/music/Kevin_MacLeod/Jazz_Sampler/Vibe_Ace)，CC BY 3.0。
- [Let's Go Fishin' / Karissa Hobbs](https://freemusicarchive.org/music/Karissa_Hobbs/Age_of_Flowers/09_Lets_Go_Fishin)，CC BY 3.0。

## 仍需迭代的地方

- 持续音硬切断会产生宽带瞬态，此版仍可能启动局部动作。不能将其计作稳定持续音阶段的误触发，也不能据此声称只有人感知的音乐重音会触发。
- 乐器的谐波可能同时影响多个区域；计数是局部响应次数，不能当作拍数。颤音检查只是一个诊断信号，不涵盖所有旋律和人声。
- 单帧谱形快变、阈值、事件幅度补足与回落系数仍为实验参数。未来应根据实际试听中出现的“太碎、迟钝、没有间隙或弹性多余”等具体问题继续调整。
- 当前只改独立原型，未将方案定为引擎的最终实现。实时算法只使用当前及历史样本，未用未来音频特征或全曲分析。
