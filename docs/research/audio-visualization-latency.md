# 音频可视化低延迟：第一轮研究

后续实施：NN结果完成唤醒SDK、Qt最新序列合并通知已落地，保持模型、256柱和谱形参数；同设置短测的Native输出就绪→paint入口p50约15.09→7.25 ms。范围、失败样本和连续性验证见[结果通知延迟](../design/stems-notification-latency.md)。以下第一轮观察窗与物理采集边界仍适用，不能把这约8 ms传递收益当成全部声画延迟。

日期：2026-11-23。范围是 Windows 系统输出、外部播放器、原生 WASAPI、Qt QWidget 与 ONNX Runtime DirectML。当前产品只保留 LowLatency / Balanced / Quality 三档；研究不增加用户性能开关，不操作桌面，不采集系统声音或运行 GPU 测量；本轮仅以离线合成输入测量后分析响应。

## 优先结论

1. 先测频谱本体的 step/onset 响应，再决定是否继续优化 NN。软件输出 timestamp 很新，不保证窄频带的长观察窗已经对新声音作出充分响应。
2. 优先去掉“等待下一次 UI 轮询”和重复队列，保留最新结果；不要用更频繁 repaint 代替延迟测量。
3. WASAPI 要保留 packet 首帧 QPC 和设备位置，测真实 packet age。事件等待的 10 ms timeout 不能直接算成固定增加 10 ms。
4. 本轮已做保持幅频响应的 minimum-phase Hann 原型；当前参数的能量重心改善仅约0.02–0.14 ms，没有可用的明显收益，不列为近期主要优化。理论与边界见下文。
5. 进一步减少分离成本应研究真正因果、逐块处理的小模型。降低声部身份更新频率会重新引入先前约 200 ms 的归属滞后，不适合本项目目标。

## 延迟要分开记录

| 指标 | 含义 | 不包含或不能证明的内容 |
| --- | --- | --- |
| 输入 packet age | 当前 QPC 与音频 packet 所属时间之差 | 不等于听众耳边声波的时间 |
| 分离处理时间 | 该次 NN、前后处理实际耗时 | 不含攒批等待、FFT 观察响应和屏幕 |
| 软件输出 lag | 最新已收到输入与输出 sample clock 之差 | 不等于声部正确识别时间或频谱充分起跳时间 |
| Feature 响应 | 已知信号变化后，频带达到稳态某比例所需时间 | 必须明确阈值、频率、窗、归一化和显示曲线 |
| GUI 等待 | publish 到 GUI 取帧、paintEvent 的时间 | paintEvent 完成不代表像素已经扫描显示 |
| 声画端到端差 | 实际可听声与屏幕变化的相对时间 | 需要屏幕/音频链路测量，offscreen 不能验收 |

本研究的工程推论是：一条统一的单调 wall-clock 时间线应与 sample clock 并行保留，避免把时间戳对齐误认为视觉响应已足够快。下面分别给出证据和可验证改动。

## 1. WASAPI：先测采集新鲜度，再动 engine period

Windows 10 1703 起支持 event-driven loopback；loopback 限 shared mode。实现可能来自设备 loopback pin，也可能由音频引擎复制到 capture buffer，因此不能假定所有设备的 loopback 时间与物理输出完全相同。应使用事件通知及时排空可读 packet，并分别记录事件间隔、packet 帧数和读取时刻。[Microsoft：Loopback Recording](https://learn.microsoft.com/en-us/windows/win32/coreaudio/loopback-recording)

`IAudioCaptureClient::GetBuffer` 返回的 device position 与 QPC 对应 **packet 第一帧**；QPC 已转换为 100 ns 单位，不是原始 QueryPerformanceCounter ticks。处理 `AUDCLNT_BUFFERFLAGS_TIMESTAMP_ERROR` 时应把该次时间测量标为无效。可把 packet 首帧 QPC 与 sample offset 一起传到分析阶段，计算捕获、排队、处理各段年龄；这仍不是扬声器声学测量。[Microsoft：GetBuffer](https://learn.microsoft.com/en-us/windows/win32/api/audioclient/nf-audioclient-iaudiocaptureclient-getbuffer)

shared-mode 音频引擎按周期处理 endpoint buffer；`GetDevicePeriod` 返回引擎处理周期信息。因此 `WaitFor…(..., 10 ms)` 的超时值只是最大等待策略的一部分：事件提前到来就可能提前返回，实际新增等待取决于事件、packet 就绪和线程调度。应比较“读到首帧时的 QPC 年龄”分布，而不是把配置中的 10 ms 加进延迟预算。[Microsoft：GetDevicePeriod](https://learn.microsoft.com/en-us/windows/win32/api/audioclient/nf-audioclient-iaudioclient-getdeviceperiod)

**不要直接承诺 IAudioClient3 能降低外部播放器 loopback 周期。** `InitializeSharedAudioStream` 的官方支持 flag 列表只列 EVENTCALLBACK，没有 LOOPBACK；合法 period 还必须符合设备返回的 fundamental/min/max 范围。该页错误码虽然提到 LOOPBACK，也不能代替明确支持约定。可以只读查询当前/支持周期并留作设备证据；改变引擎 period 必须单独核实 loopback 路径、兼容性及对外部播放的影响。[Microsoft：InitializeSharedAudioStream](https://learn.microsoft.com/en-us/windows/win32/api/audioclient/nf-audioclient-iaudioclient3-initializesharedaudiostream)

## 2. Qt：减少取帧等待，不把 timer 当 vblank

`Qt::PreciseTimer` 尽量提供约 1 ms 精度，但所有 timer 都可能因负载而延后；超时积压也不会逐个补发 timeout。调小 timer 间隔不能给出调度或显示的硬 deadline。[Qt：QTimer accuracy](https://doc.qt.io/qt-6/qtimer.html#accuracy-and-timer-resolution)

`QWidget::update()` 只是排入 paint event，多次 update 通常合并成一次 paint；它不会立即重绘。`repaint()` 虽可立即调用 paintEvent，却会失去合并优化，也没有证明像素更早出现在屏幕上。[Qt：QWidget::update / repaint](https://doc.qt.io/qt-6/qwidget.html#update)

Qt 还明确不建议依据 `QScreen::refreshRate()` 设置 timer 来驱动动画，而建议 QWindow::requestUpdate。对当前 QWidget 路径，这表示“按屏幕 Hz 算出的 QTimer”不能被命名为垂直同步；切换显示路径需要验证其后端和实际 present 行为，不宜机械把 requestUpdate 套到 QWidget 后宣称无等待。[Qt：QScreen::refreshRate](https://doc.qt.io/qt-6/qscreen.html#refreshRate-prop)

可以直接进行的小范围实验是：worker 发布后只投递一个可合并的 GUI 通知；GUI 从共享槽取最新快照，绘制前再次确认最新 revision，避免多个过时通知排队。不要在 GUI 做 NN/DSP，也不要为每个 sample block 无界投递事件。在理想均匀相位假设下，消除一次 60 Hz 轮询等待最多有约一帧、平均约半帧的空间；这只是调度预算推论，必须由 publish→consume→paint 的实际分位数验证。

## 3. 观察窗：保留窄峰，研究更快的瞬态响应

频率分辨率取决于分析窗主瓣；延长窗口有助于分辨邻近频率。FFT 点数或画面柱数增加并不自动创造更短信号中不存在的信息。因此把所有窗口缩短、提高变窗响应，可能只是把同一频谱峰展宽，不能作为本项目的等质量低延迟优化。[Julius O. Smith：Frequency Resolution](https://www.dsprelated.com/freebooks/sasp/Frequency_Resolution.html)

**可研究的方向是改变时间权重分布，而不是直接缩短窗口。** 对具有相同幅频响应的因果系统，minimum-phase 系统把能量尽量前置，是 minimum-delay 性质的理论依据。把每个频带视为因果分析滤波器时，可研究保持目标幅频响应的 minimum-phase FIR，减小能量重心延迟；映射回“旧样本在前、新样本在后”的窗口数组时必须正确处理系数方向。[Julius O. Smith：Minimum-Phase Filters](https://www.dsprelated.com/freebooks/filters/Minimum_Phase_Filters.html)

这不是对现有可视化已经证明的提速：minimum-phase 会改变相位、瞬态与尾部；当前 RMS、非线性幅度曲线、电平适应和多频带组合的响应也可能改变。Hann 的零点、有限精度谱因子化与归一化都需处理。不能把能量前置定理直接换算成“低频延迟减半”，也不能据此替换 NN 训练时使用的 STFT window。

建议只对后分析做独立原型，保留现有实现作对照，同时检查：

- 频率固定的 step-on / step-off：记录 10% / 50% / 90% 稳态响应时间，另记录峰值、超调和衰减尾部。
- 单音稳态：核对峰位置、半高宽、幅度标定和邻带泄漏。
- 同幅及强弱双音：核对两个相近峰的可分辨性与弱峰保留，不能只看单音峰宽。
- 多频段同步瞬态：核对不同频带的相对时间，避免快慢权重造成新的视觉错位。
- 256 柱、既定 peakWidth/变窗响应下比较；区分原始频带功率与最终显示高度，避免增益或自适应把响应曲线伪装成更快。

如果只能改善起跳、却显著延长残留或改变谱形，应作为显式质量取舍记录，而不是默认等价替换。

## 4. 分离：先消除重复等待，长期才换因果计算图

DirectML EP 要求 ORT sequential execution、禁用 memory pattern，并禁止在同一 session 上多线程并发调用 Run。多 session 并行是另一种资源方案，不能自动减少每个结果的依赖延迟，还可能增加竞争与显存。现阶段宜先测 CPU 预处理、H2D、NN、D2H、iSTFT 的边界耗时，并维持一个受控执行队列。[ONNX Runtime：DirectML EP](https://onnxruntime.ai/docs/execution-providers/DirectML-ExecutionProvider.html#configuration-options)

真正因果的小模型有第一方研究依据：RT-STT 作者说明所有模块在时间维度采用因果实现，以小块处理为目标；论文也明确区分算法窗延迟与实测 GPU 计算时间。其报告不能直接当成本项目 DirectML/普通设备的结果，也不代表已经有可分发的原生 SDK。它支持后续研究“每块新输入推进状态”的架构，而不是让现有长窗模型少更新声部归属。[RT-STT 作者论文，§III-A / Table I / §V-B](https://arxiv.org/html/2511.13146v1)

对当前 SCNet，跨块缓存 latent/state、改 normalization 或去除双向依赖都属于模型级改造，需要数值、分离质量和许可/导出链验证；不能仅因 STFT overlap 可缓存就声称 NN 也能等价增量计算。先前慢 mask 路线已证明身份新鲜度会下降，不应重新作为低延迟默认方案。

## 下一轮建议顺序

| 优先级 | 工作 | 成功条件 |
| --- | --- | --- |
| P0 | 256 柱确定性 step/onset 响应，与软件输出 lag 分开 | 找到真正拖慢起跳的频段、窗或非线性步骤 |
| P0 | 增加 packet QPC、publish、GUI consume、paint 的同一时间线 | 软件各段年龄可解释，timestamp error / discontinuity 单独统计 |
| P1 | 最新槽＋可合并 GUI 通知原型 | publish→paint 分位数下降、无事件积压，谱形与处理需求不变 |
| P1 | NN结果完成后主动唤醒SDK结果消费 | 处理完成→SDK消费的实际等待下降，生命周期与音频连续性正确 |
| P3 | 其他分析核候选 | 当前Hann minimum-phase原型无明显收益，见5.1；其他候选仍需step、谱形与双音验证 |
| P2 | WASAPI 周期查询及设备矩阵 | 证实真实 packet age 改善，不影响外部播放器或引入drop |
| P2 | 真正因果分离的可用工件调查和增量状态导出 | 同样小hop下有持续算力余量，音轨与事件质量可验收 |

headless / offscreen 可验证软件时钟、Feature 响应与线程等待；最终声画同步仍需要单独的物理链路验证。本轮外部研究没有操作桌面、修改捕获设备或声卡周期，也没有把实验方向写成已实现收益。

## 5. 本地后分析响应：已测到的额外等待

这一节测量真实 SpectrumAnalyzer，未经过 NN、WASAPI、Qt 或屏幕。44.1 kHz stereo，固定相位的连续正弦波，在1 s处将振幅从0.02阶跃到0.08；预热1 s，再观察1 s。adapt=false，其余为现有默认：peakWidth=1.5、bandwidthOffset=1、toneWeight=0.85、contrast=1.2。以最近中心频带最终柱高的稳态增量为基准，测首次达到10%/50%/90%的样本时间。它不是声部识别或端到端延迟，也不是多曲统计分位数。

| 柱数 | 输入频率 | 柱高T10 | 柱高T50 | 柱高T90 |
| --- | ---: | ---: | ---: | ---: |
| 64 | 80 Hz | 21.68 ms | 44.90 ms | 62.31 ms |
| 160 | 80 Hz | 33.29 ms | 62.31 ms | 91.34 ms |
| 256 | 50 Hz | 44.90 ms | 79.73 ms | 120.36 ms |
| 256 | 80 Hz | 39.09 ms | 73.92 ms | 108.75 ms |
| 256 | 220 Hz | 27.48 ms | 50.70 ms | 73.92 ms |
| 256 | 1000 Hz | 15.87 ms | 21.68 ms | 33.29 ms |

256柱的最长观察窗为159.12 ms，64柱为109.73 ms。这里增加柱数会缩小对数频带间距，现有variable-window算法据此采用更长的低频Hann窗，因此256柱的低频充分起跳也会更晚。当前2048-point Hann RMS振幅在上述输入中T50约21.68 ms，和最终窄峰柱体响应有明显区别。

这说明先前软件输出lag约12–40 ms的短测并未覆盖全部可见响应。不能把本表简单相加成端到端保证，但可以确认：在某些低频输入中，即便没有分离与UI开销，最终柱体达到一半变化已需要约74–80 ms。256柱是频带数量，256-sample hop是独立的时间步长，二者不应混为同一性能参数。

代码依据：[variable window长度、Hann与显示曲线](../../engine/muse/Analysis.cpp)，[分轨后分析](../../engine/musestems/StemTrackAnalysis.cpp)。原始CSV为ignored的build/visual-latency/response.csv；可复现探针源码见[实验](experiments/spectrum-step-response.cpp)。单相位step仅定位第一轮问题，下一轮应扫输入相位、变化相位、频率、强弱比和step-off，并包含自适应开启的情况。

Txx以256-sample hop取样，时间有约5.8 ms量化；表中最长观察窗是全频带最大值，不是每个被测频率的独立窗长。可用已安装SDK复现：

```powershell
cmake -S docs/research/experiments/visual-latency -B build/visual-latency/reproduce -G Ninja `
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=./build/performance-presets/sdk-install
cmake --build build/visual-latency/reproduce --parallel 4
& build/visual-latency/reproduce/VisualLatencyProbe.exe
```

### 5.1 Minimum-phase Hann原型：未发现值得实施的收益

按当前256柱频带实际窗长，对Hann做full-magnitude homomorphic cepstrum谱因子化，NFFT=262144，log幅度floor为DC的1e-10；截回原窗长并保持DC归一化。50/80/220/1000 Hz对应窗长6774/6140/4288/1593 samples，能量重心仅提前0.139/0.114/0.081/0.021 ms。幅频绝对误差相对DC约9e-5–2.2e-4。

这不是minimum-phase理论失效，而是当前Hann及此数值构造没有显示有意义的额外前置空间。这里测的是分析核能量重心，不是柱高T50；仍不能从它严格证明所有非对称核都无效。但该结果不足以支持把minimum-phase替换列为近期默认优化，更不能声称可在当前Hann相同幅频响应下将约70 ms延迟减半。

原始数据为build/visual-latency/window-minphase.json，源码见[谱因子化实验](experiments/spectrum-window-minphase.py)。原型不修改production分析核、NN window或用户谱形。

## 6. 本地代码链路与下一步实施顺序

| 顺序 | 可验证改动 | 当前证据与限制 |
| --- | --- | --- |
| 1 | NN结果完成后主动唤醒SDK结果消费线程 | Native controller发布输出后，StemAnalyzer主要由新PCM事件或20 ms wait超时推进；结果完成本身未通知该等待。可能有额外等待，先加阶段时间戳再测，不能当作每块固定多20 ms |
| 2 | 共享最新帧槽＋合并GUI通知 | 当前ExampleWidget按约8–16 ms的QTimer读取，QWidget再排paint；有减少取帧轮询相位等待的空间，但不是显示deadline |
| 3 | 保留WASAPI packet QPC，串联统一单调时间线 | 当前GetBuffer将device/QPC位置参数传nullptr，现有sample clock不足以测采集年龄；不得用新的wall clock覆盖stream-scoped sample clock |
| 4 | 实验更短的电平观察与较长的谱形观察分工 | 可能加快声部整体起落，但新频率峰仍受长窗限制；需检查低频周期抖动、稳态谱形、双音与尾部，尚未实现或证明等质量 |
| 5 | 真正有状态、因果的小型分离模型 | 可能降低每块重复计算；属于模型级研究，需要可用权重、许可、原生导出和分离质量验证 |

当前代码依据：[NN发布与等待](../../engine/musestems/NativeStemController.cpp)、[SDK消费与waitForData](../../engine/musestems/StemAnalyzer.cpp)、[PCM事件](../../engine/muse/Pcm.cpp)、[WASAPI读取](../../engine/muse/Session.cpp)、[Qt轮询](../../examples/algorithmconsole/ExampleWidget.cpp)。20 ms、10 ms和显示周期均是不同阶段的调度/设备参数，不能按配置值机械求和。采集feed已先发布PCM再推进混音分析，因此没有证据支持把整套混音DSP串行时间都算在每个分离块之前。

本轮交付只改变Qt默认柱数：构造、CLI默认和恢复默认统一256；保留当前三个性能挡位与谱形参数。这是第一轮研究时的状态；后续NN完成通知与Qt合并更新已实施，见本文开头链接。观察窗与模型没有改变，没有据此声称端到端延迟降幅。
