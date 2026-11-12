# RhythmFrame：流式节奏数据

日期：2026-11-12；任务：[GitHub #6](https://github.com/Italink/SpectrumEngine/issues/6)。基于正式引擎 `829bf9b`，初次接入版本为 0.3.0，当前 SDK 为 0.3.1。[锁定修复](rhythm-lock-fix.md)记录真实音乐反馈后的回归与算法调整。

## 目标与验收

为正式 PCM 分析器和音频会话同时输出独立的 `RhythmFrame`。频谱继续使用确认的“变窗 · 重叠覆盖”，节奏特征来自显示映射之前的 FFT power。

1. 公共 `RhythmFrame` 提供固定低/中/高频能量、音头强度、重音强度和事件计数，再提供 BPM、拍内相位与置信度。
2. 通过已确认的公共 PCM 输入和快照 seam 验证；不测试私有 helper，不依赖用户音乐。
3. 显示增益、峰宽、曲线、谷底、混合、电平适应及频带布局均不改变节奏输出。显示布局重建时节奏历史和时钟继续；显式 reset、切源及数据不连续时清空节奏状态。
4. 同一 PCM 的任意分块、反相声道得到一致结果；事件用累计计数与最后时间表达，低频 UI 轮询不依赖单 hop 的 bool。
5. 固定物理频段能量可由已知正弦 RMS 验证。音头与重音有已知时间的脉冲检查，持续音与静音不产生持续节拍。
6. 节拍跟踪仅依赖已收到的音频，验证多种已知速度、拍内相位、缺拍、速度变化、启动和静音后失效。置信度表示算法证据强弱，不是校准后的正确概率。
7. 节奏推断不等于鼓分类或小节首拍识别；不承诺无歧义的音乐学 BPM。文档说明倍/半速歧义、窗口与初始化时间。
8. 共用正常路径的 FFT；显示历史重建期间仍保持独立节奏分析。稳定处理不引入 C++ heap 分配，记录优化后开销，保持既有 SIMD/scalar 兼容。
9. Qt 展示分频能量、音头/重音反馈、BPM、相位和置信度；尚未锁定时明确显示状态，JSON 快照包含节奏数据。
10. 原型 oracle 与完整参考继续验证确认频谱不变；公共会话生命周期及 Qt 回归通过。
11. 完成算法来源记录、双轴审查、本地提交及可运行包。

## 接口与算法

公共类型为 [Rhythm.h](../../Src/Spectrum/Rhythm.h)。原始输入电平与展示电平分离，既有频谱默认值保持不变。

```cpp
spectrum::SpectrumAnalyzer analyzer(48000, 2);
analyzer.push(interleavedPcm, frames);
const spectrum::RhythmFrame rhythm = analyzer.rhythmSnapshot();

spectrum::AudioSession session;
const auto state = session.snapshot();
const auto sessionRhythm = state.rhythm;
```

分析器调用仍须串行；会话快照继续受 mutex 保护。`RhythmFrame` 不含动态容器，按值复制不会分配。显示频带重建不改变节奏时钟；`SpectrumFrame.samples` 仍按原契约重置。显式 `reset()`、新源、重播、循环起点和设备 discontinuity 会建立新的节奏历史。

| 字段 | 含义与范围 |
| --- | --- |
| bandPower[0..2] | 固定低/中/高频的原始均方能量；按 FFT bin 中心分组为 `[0,250)`、`[250,2000)`、`[2000,Nyquist]` Hz，低频包含 DC。不是 PSD，也不是经过显示增益的柱高 |
| rmsDb | 整个 Hann 观察窗的原始 power 对应的 dBFS 均方估计，不是最新一 hop 的时域 RMS |
| samples / audioTime | 最近完成的节奏 hop 的输入采样时钟；首帧在 2048 samples 后出现 |
| featureTime | FFT 窗中心的近似特征时间，最小为 0 |
| onsetStrength | 当前正向谱变化经过自适应阈值后的强度，`[0,1]` |
| accentStrength | 突出音头的短时反馈包络，`[0,1]`；时间常数 120 ms |
| onsetCount / accentCount | 已确认音头/重音的累计数；重音是相对近期电平突出的声音，不是小节重拍 |
| lastOnsetTime / lastAccentTime | 最近事件的窗中心近似时间；没有事件时为 `-1` |
| tempoBpm | 40–240 BPM 范围内的周期估计；证据不足、尚未锁定或失效时为 `0` |
| beatPhase | 已锁定节拍在当前 audioTime 的相位，`0` 为拍点；未锁定时为 `0`，需同时检查 tempoBpm |
| confidence | 周期相关性、折叠相位的局部峰支持及历史形成的启发式值，`[0,1]`，不是概率 |
| beatCount / lastBeatTime | 已到达的预测拍点累计数与最后时间；不将未来拍点提前计数，没有拍点时为 `-1` |

计数支持低频轮询，调用者可以比较前后计数差。快照只保留最后一次事件的时间，不是完整事件队列；大块 PCM 中若有多个事件，其全部时间戳不能从最后快照恢复。时间都相对于当前音频流；文件的曲目位置仍使用 `SessionSnapshot.position`。

## 算法依据与实现取舍

一手来源见[研究记录](../research/rhythm-frame-sources.md)。代码为本项目的轻量实现，没有复制上游算法源码，也不宣称等价于 aubio、Essentia 或 Ellis。

1. 对各声道分别计算已有的 2048 点 Hann FFT，再平均单边功率，避免反相抵消。节奏读取显示 gate、gain、adapt 和谱形处理前的数据。
2. 固定 32 个 log 频率区域覆盖可用的 30–16000 Hz，计算 `log1p(1000 * sqrt(power))` 的正向变化。首帧只初始化历史；自适应均值与偏差形成阈值，-75 dBFS 门限抑制极低输入，一 hop local peak 和 90 ms 最小间隔选择事件。
3. 音头相对于近期原始 RMS 的突出程度形成重音强度；这一启发式不识别鼓种、拍号或小节首拍。
4. Tempo 专用 ODF 使用 25 ms 因果平滑，再按固定 hop 的整数倍降采样到约 100 Hz；低采样率保持原 hop，使用最多 8 秒、1024 项固定历史。每约 250 ms 计算归一化 autocorrelation；至少积累 2.5 秒、候选的三个周期及四个实际音头后才尝试获取速度。
5. 使用四个周期倍数、按 `1/h` 加权的 harmonic comb 及四分之一 envelope sample 网格形成候选。将 ODF 折叠到 64 个相位区域，按采样曝光量归一化，以局部峰相对背景的支持评分，允许一拍内出现多个音头。选取与最强证据相差不超过 10% 的较短周期；超过 8% 的速度变化需要三次一致候选，已有相位只做有限校正，并补偿平滑的相位延迟。
6. 置信度达到 0.35 后输出 BPM/相位和预测拍点。没有新音头超过三个跟踪周期、且至少等待约 1.5 秒时，撤销节拍状态；音头和节拍证据始终分开，预测事件不回灌检测器。

默认路径共用频谱 FFT。为保持调参独立性，另保留每声道 2048 samples 的镜像原始 PCM 历史（16 KiB/声道）：显示历史重建期间，或重建后的显示 hop 与节奏 hop 不对齐时，使用同一个 FFT plan 在节奏 hop 补算 FFT。正常对齐时不重复变换。稳定 push、tempo acquisition 和复用快照均不进行 C++ new/new[] 分配；构造、重置和显示布局重建允许分配。

## 验证和边界

公共测试覆盖原始正弦能量、分离音头及时间、强弱事件、任意分块、反相声道、显示参数及非对齐布局重建、reset、缺拍、40/60/72/96/120/150/180/210/240 BPM、120→90 BPM 变化、静音和随机噪声。8 kHz 与 192 kHz 单独验证 120 BPM。Qt 测试通过实际 WAV 播放获取 120 BPM，再调整频谱布局验证跟踪持续。

这些合成测试证明上述行为，不代表在通用音乐数据集上的 BPM 准确率。强切分、持续音占主导、速度快速变化以及半速/倍速解释仍会造成不确定性；相位不等于 downbeat，低置信度时不输出有效 BPM。8 kHz 下 FFT 窗跨度为 256 ms、hop 为 32 ms；192 kHz 下频率 bin 间隔为 93.75 Hz。窗中心时间只近似定位声音事件，不能替代端到端延迟测量。

初次接入时，同机 Release 的连续 stereo 基准为：加入节奏前 30 秒分析耗时约 0.2492 / 0.2811 秒，加入后约 0.2634 / 0.2969 秒（44.1 / 48 kHz），约增加 6%。锁定修复后重新测得约 0.3190 / 0.3576 秒，RTF 约 0.0106 / 0.0119，额外的候选计算和相位折叠有实际开销。已知 120 BPM 稀疏脉冲约 0.1405 / 0.1470 秒；其精确静音区间触发既有优化，不能与连续输入直接比较。日志位于 ignored 的 `build/workflow/rhythm-frame/` 和 `build/workflow/rhythm-lock/`。

```powershell
cmake --build --preset windows-msvc-release --parallel 8
ctest --test-dir build/windows-msvc-release --output-on-failure
cmake --build --preset windows-msvc-release --target SpectrumEngineCheck
& ./build/windows-msvc-release/Tests/SpectrumEngineCheck.exe --benchmark-rhythm
```

## 本轮交付验证

| 检查 | 结果 |
| --- | --- |
| AVX2 Release 全部 CTest | 6 项通过，包括实际文件播放获取 BPM 后的 Qt 调参 |
| 关闭 SIMD、无需 Qt 的构建 | 4 项 CTest 通过 |
| 严格周期脉冲的速度矩阵 | 当前最终 BPM 误差均小于 0.5%，相位误差最大约 0.149 拍，出现在 8 kHz 输入；只代表上述合成输入 |
| 确认频谱 oracle 与完整 5009 帧参考 | 仍与原型一致，完整 CSV 时间/柱高最大差均为 0，导出为 9 位有效数字 |
| C++ new/new[] 分配计数 | 活跃/静音、复用快照及实际 tempo acquisition 均为 0；不拦截第三方 malloc |
| 独立安装的 SDK consumer | 显式包含 Rhythm.h、读取 rhythmSnapshot 与 SessionSnapshot.rhythm，编译运行通过 |
| WASAPI 实际输出设备 | 6 个设备的频谱/节奏时钟匹配；默认输出捕获已知脉冲得到约 119.84 BPM、置信度约 0.892 |
| WASAPI 最长窗压力配置停止 | 约 8.95 ms；时钟检查另记录于本机 clock.jsonl |
| Standards 审查 | 无未解决发现 |
| Spec 审查 | 无未解决发现 |

真实物理拔插、修改系统默认设备设置及通用音乐数据集准确率未在本轮测量。可运行包由现有 `tools/package.ps1` 生成，包含公共 Rhythm.h、静态库、Qt 面板、来源说明所在的对应源码归档及依赖授权；用户音乐和合成检查 WAV 仅位于 ignored 缓存，不进入包。
