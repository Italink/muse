# AE 目标的证据审计

原型与实验脚本已从当前构建移除；本页相关源码和命令对应[清理前快照](https://github.com/Italink/SpectrumEngine/tree/a38de3ce71ef12f4610f02fe5b1fd16cb4b4a45e)。当前入口与迁移见[仓库清理](../design/repository-cleanup.md)。

日期：2026-11-11。针对“多行看起来一样”和“改动必须有依据”的反馈，本次仅复核证据，不引入新算法或修改界面。既有研究见 [AE 专题](ae-spectrum-motion.md)。

本文记录的是第三轮迭代前、`2af4108` 基线的审计结论。用户随后明确以动态节奏感为目标，新的实际算法迭代见[第三轮记录](../design/spectrum-rhythm-iteration3.md)，不再以视频逐帧对齐作为优化目标。下方旧输出的复现需使用该基线的分析代码。

## 可以确认的事实

| 事实 | 原始来源与定位 | 不能由此推定 |
| --- | --- | --- |
| Audio Duration 表示用于计算谱的音频时长；Audio Offset 表示取音频的时间偏移 | [Adobe Generate effects](https://helpx.adobe.com/after-effects/desktop/apply-effects-and-animation-presets/list-of-effects/generate-effects.html)，Audio Spectrum → Audio Duration / Audio Offset；本次检索文本 L896–902。Duration 原文：“Duration of audio, in milliseconds, used to calculate the spectrum.” | 不是公开的 attack/release 参数；未说明窗在当前时刻之前、之后或居中，也未说明 FFT/hop |
| Start/End Frequency 限定显示频率，Frequency Bands 是分带数量；Maximum Height 是像素高度上限 | 同页相应参数，L885–894 | 未给出 linear/log 分带公式、重采样核或完整幅度映射；描述中的 magnitude 也不足以证明柱高与线性幅度成正比 |
| Softness 控制柱带视觉上的羽化/模糊 | 同页 Softness，L908–910，原文：“How feathered or blurry the bands appear.” | 不能据此给柱高加入 Gaussian 频率平滑或时间回落，更不能把它称为弹簧 |
| Duration Averaging 用平均减少随机变化 | 同页 Duration Averaging，L938–940 | 未公开平均的核、跨度、状态更新或因果性；不能直接等同于本原型指数跟随 |
| 原生效果读取源音频，不直接纳入该层的 effects、stretch、levels、time-remapping；需先 precompose | 同页 Audio Spectrum 注释，L857–858 | 不能只看音轨上有 EQ，就认定谱分析到了 EQ 后声音 |

这些公开定义没有披露 onset、BPM、shared accent、spring 或跨柱动力学。本次只能确认文档没有给出这些机制，不能反过来证明内部绝不存在任何未公开处理。

## 目标视频能证明到哪里

[用户指定视频](https://www.bilibili.com/video/BV1nuUnBmEXx/)约 3 秒的[保留帧](figures/ae-reference-bv1nuUnBmEXx-3s.png)中，左上确有数个相邻柱组成的宽峰，峰高与肩部不同。**这是谱形证据，单帧不能证明局部 onset、共同驱动或反弹。**

约 26 秒的[参数局部图](figures/ae-reference-bv1nuUnBmEXx-controls-26s.png)显示起点 20 Hz、116 bands、Maximum Height 1440、Audio Duration 90 ms、Offset 0、Thickness 3、Softness 50%；结束频率保留既有记录的约 1.9 kHz，不将压缩画面升级为精确数值。它属于后半段教程，不能作为前 6 秒左上成品完整设置的证明。[取证记录](figures/ae-reference-bv1nuUnBmEXx-provenance.json)保留来源、SHA-256、采样时刻和限制。

## 其他工程只能支持候选

[固定 commit 的 JSX L94–125](https://github.com/justixas-git/after-effects-audio-visualizer-script/blob/56a6db308aa9b78ac1422ca1ca28402d643dc72e/Audio_Visualisation.jsx#L94-L125)确实创建四份不同频率范围的 Audio Spectrum，并以同一个 Main Amplitude 控制各自 Maximum Height。这证明共同高度调制是一个实际存在的制作方法；**没有证据证明目标视频也使用它**。该源码片段不支持“目标需要局部冲击检测”或“目标使用 spring”。

## 实测：为什么当前展示像复制

本轮没有修改 `demo/` 或 `src/`。采集器直接复用现有 `loadAudio()` 和 `MotionAnalyser`，只记录输出，不实现另一套分析公式。对默认诊断信号和公开视频混音分别从头逐块输入前 6 秒，各采样 370 帧输出，间隔约 16 ms；参数、源码 SHA-256 和结果见 [JSON](experiments/spectrum-motion-audit-results.json)。

### 代码中能直接确认的原因

- `MotionAnalyser.cpp` 的 `motionSample(Clusters)` 固定生成 250/590/850/1320/1680 Hz，权重为 1/0.85/0.65/0.9/0.7，全部乘同一个每 0.7 秒重复的衰减包络。没有五条独立音乐事件。
- `analyseShapes()` 的前六行是同一组 band power 的不同映射或空间处理；第七行只在第六行基础上乘共同 accent 尺度。七行最终全部经过相同的 `follow()`，默认 attack 6 ms、release 110 ms。它们适合做消融比较，不能称为七种独立的动态方案。
- `main.cpp` 的 `--source` 默认是 `clusters`，UI 首项也是该诊断源；比较分组称作“全部 7 种”。这容易把参数对照误解成完整效果对照。

### 输出测量

| 测量 | 默认五频共包络输入 | 公布视频的混合音轨 | 能说明什么 |
| --- | ---: | ---: | --- |
| 第 6 行五个固定频率邻域的峰高随时间的两两相关性 | 最低约 0.999796 | 不用于目标归因 | 默认五峰几乎共同起落，与用户指出的雷同一致 |
| 第 6/7 行的空间余弦相似度中位数 | 0.999974 | 0.999819 | 第 7 行基本保留第 6 行谱形，只增加力度变化 |
| 第 6/7 行输出高度的平均绝对差，满高为 1 | 0.002261 | 0.011309 | 两行在这两段输入上差异较小，不能充当强差异方案 |
| 各行平均目标截顶比例 | 均为 0 | 各行均小于 0.09% | 本次雷同主要不能归因于截顶 |

峰高相关性只统计五处峰都高于 0.02 的帧，频率邻域为标称 band 的前后两柱；完整定义在[分析脚本](https://github.com/Italink/SpectrumEngine/blob/a38de3ce71ef12f4610f02fe5b1fd16cb4b4a45e/docs/research/experiments/spectrum-motion-audit.py)。余弦相似度会忽略整体尺度，须结合高度差一起读；这些数值不是视觉质量评分。

![现有七行的输出，以及参考画面两个区域的峰高变化](figures/spectrum-motion-audit.png)

图左和图中是**未改算法**在约 1.493 秒的输出；图右是参考画面两个固定区域的近似像素峰高。图中的公开视频音轨包含讲解混音，不保证等于左上效果制作时使用的纯音乐，所以不能据此逐频率配对或评价复现误差。

### 目标画面不是固定谱形统一缩放

在前 6 秒既有抽帧中，选取左峰 `x=[135,190)` 和中间峰 `x=[240,290)`，以基线 `y=224` 估计发光柱的最高可见像素。约 1.5 秒两峰高度分别为 98/138 px，约 4.5 秒为 42/32 px；两处峰的高低顺序交换。将亮度阈值从 140 调到 200，前者仍为约 98/137–139 px，后者约 41–43/32 px，顺序保持。

这支持“目标的不同局部区域会改变相对高度”，反对用固定五峰统一缩放作为目标展示。**它不能区分这种变化来自音频本身、分带映射、时间处理，还是另加了局部驱动。**发光、压缩、区域选择都会影响像素值；0.25 秒抽帧也不足以测量快速起跳或反弹。

### 复现测量

原视频和抽帧使用此前的 ignored 缓存，来源与哈希见[取证记录](figures/ae-reference-bv1nuUnBmEXx-provenance.json)。在仓库根目录执行；编译的只是实验采集器，不替换原型：

```powershell
. E:\Qt\qtbase-dev\enable-dev-env.ps1
New-Item -ItemType Directory -Force build/research/motion-evidence-audit | Out-Null
cl.exe /nologo /EHsc /std:c++17 /O2 /utf-8 /MD /DNOMINMAX /DWIN32_LEAN_AND_MEAN /I Demo/SpectrumMotionPrototype /I 3rdparty/fftw3/api docs/research/experiments/spectrum-motion-audit.cpp Demo/SpectrumMotionPrototype/MotionAnalyser.cpp /Fo:build/research/motion-evidence-audit/ /Fe:build/research/motion-evidence-audit/capture.exe /link build/windows-msvc-release/3rdparty/fftw3/fftw3.lib ole32.lib uuid.lib propsys.lib winmm.lib mfplat.lib mfreadwrite.lib mfuuid.lib
& build/research/motion-evidence-audit/capture.exe build/research/ae-reference-bv1nuUnBmEXx/reference.mp4 build/research/motion-evidence-audit/clusters.csv build/research/motion-evidence-audit/published-mix.csv
python docs/research/experiments/spectrum-motion-audit.py
```

采集器见 [C++ 源码](https://github.com/Italink/SpectrumEngine/blob/a38de3ce71ef12f4610f02fe5b1fd16cb4b4a45e/docs/research/experiments/spectrum-motion-audit.cpp)，图表和指标脚本需要 Python、NumPy、Pillow 和 Matplotlib。CSV 留在 ignored 的 `build/research/`，不将原视频音频作为仓库素材发布。

## 当前有依据的下一步

1. 已确认默认输入共包络、七行共用时间响应，且本次没有明显截顶。先用谱形随时间变化的音乐检查现有方案；之后如调整默认展示，应依据这个具体问题，避免将参数实验称为七个独立成品方案。
2. 在可取得同一音频时，固定输入、频率范围、显示尺度和时间轴，再比较现有映射与空间处理；至少记录峰位置、半高宽、峰谷比例和逐峰高度变化。若使用不同音频，只能评价输出特征，不能作目标算法的归因。
3. 若既有处理仍不能解释目标，先明确可测差距，再增加一个变量。局部瞬态群峰目前是未验证的设计假设，不应直接替换现有方案，也不应预先选作修复方向。

本次审计不支持“直接改成三种完整方案”这个决定。现有事实支持先改善比较证据，尚不足以选定新的运动模型。
