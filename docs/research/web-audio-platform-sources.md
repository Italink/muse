# C++ 与 Web 音频引擎：平台能力来源核查

核查日期：2026-11-12。本文提供规范与官方实现文档证据，不提供性能倍数；同机基准应另行记录输入、算法范围、构建方式与运行环境。本次只做可逆实验，不据此确定最终架构。

## 本项目需要比较的工作

当前 `SpectrumAnalyzer` 使用 256-sample hop、2048-point Hann FFT，以及按频带带宽确定长度的因果 Hann tone bank。各声道分别计算再平均功率；频谱本体另有频率方向平滑、电平适应与时间响应。AVX2 backend 将四个 double 频带并行计算。来源：[公共参数](../../include/spectrum/Analysis.h)、[分析实现](../../engine/muse/Analysis.cpp)、[AVX2 kernel](../../engine/muse/private/ToneKernelAvx2.cpp)。

因此，公平比较应复用相同 PCM、频带布局、窗口长度、hop、声道功率聚合及显示处理；同时报告 `RhythmFrame` 是否实现。仅用浏览器 `AnalyserNode` 画柱子不能直接代表移植后的同等引擎：其规范算法先 down-mix 到 mono，再用 Blackman window、FFT、时间平滑及 dB 转换，和本项目的行为不同。[W3C Web Audio 1.0，§1.8.5–1.8.6](https://www.w3.org/TR/2021/REC-webaudio-20210617/#fft-windowing-and-smoothing-over-time)

## 实时分析

| 核查项 | 一手证据 | 对实验的含义 |
| --- | --- | --- |
| AudioWorklet 执行位置 | AudioWorkletProcessor 在音频 rendering thread 执行；同一 context 的 processors 共用该线程。[Chrome 官方设计文档](https://developer.chrome.com/blog/audio-worklet-design-pattern#recap-audio-worklet)、[Emscripten AudioWorklets](https://emscripten.org/docs/api_reference/wasm_audio_worklets.html) | 主线程绘制不能作为 DSP 实时性的替代测量；多建节点也不等于自动多核。 |
| Quantum | Web Audio 1.1 的默认 quantum 为 128 frames，`renderSizeHint` 是可能不被采纳的 hint；该版本仍是 Working Draft。[W3C 2026-09-22 WD，§1.2.5、§2.6](https://www.w3.org/TR/2026/WD-webaudio-1.1-20260922/#rendering-loop) | 记录实际 block 长度，处理逻辑读取数组长度；不要把128写成永久平台保证。 |
| 时间预算 | 所有 worklets 与内置节点共同消耗图的时间预算；Mozilla 官方明确把它们合并计算。[Mozilla AudioWorklet 实现说明](https://hacks.mozilla.org/2020/05/high-performance-web-audio-with-audioworklet-in-firefox/#real-time-programming) | 按 `blockFrames / sampleRate` 计算：128/48000 为2.667 ms，128/44100 为2.902 ms。这是计算截止预算，不是采集到画面的延迟。 |
| 聚合 hop | Ring buffer 可以协调128与512等 buffer 大小，但不会增加回调可用时间；Worker 处理不能同步阻塞 worklet。[Chrome ring buffer / Worker pattern](https://developer.chrome.com/blog/audio-worklet-design-pattern#handling-buffer-size-mismatch) | 本项目256-sample hop会在部分128-frame回调集中计算；只报平均耗时可能掩盖重回调，需同时看高分位与最大值。 |
| 分配与传输 | Mozilla 建议预分配、复用 buffer，并说明 MessagePort 通信涉及内存分配；GC 会增加不确定性。[Mozilla 官方说明](https://hacks.mozilla.org/2020/05/high-performance-web-audio-with-audioworklet-in-firefox/) | DSP热路径复用 TypedArray；降低快照发送频率，并把消息与绘制成本单独报告。 |

`latencyHint` 由浏览器解释。`baseLatency`、`outputLatency` 描述的是输出路径的不同阶段，不等于完整输入/分析/消息/显示链路。[W3C AudioContext 属性与选项](https://www.w3.org/TR/2026/WD-webaudio-1.1-20260922/#AudioContext)

分析观察窗也必须单列。本项目窗口长度在512–8192 samples内按频带计算，hop仅决定更新间隔；因果长窗仍然需要历史信息，不能把“计算一次只花0.x ms”解释为低频已拥有同样短的时间分辨率。[窗口计算源码](../../engine/muse/Analysis.cpp)

实验应分开记录：纯DSP耗时与预算比、实际AudioWorklet播放/捕获能否持续推进、输出设备延迟信息，以及经过硬件或外部同步测得的端到端延迟。前三项本身不能证明最后一项。此为上述平台定义所导出的测量设计。

## 离线处理

`OfflineAudioContext` 不向声卡输出，尽快渲染为 AudioBuffer，允许快于实时；规范没有承诺固定加速倍数。[W3C OfflineAudioContext](https://www.w3.org/TR/2026/WD-webaudio-1.1-20260922/#OfflineAudioContext)

另一条实验路径是在 Dedicated Worker 中遍历已解码 PCM，调用同一个 JS 或 WASM analyzer；Worker 与 Window 通过消息通道通信。[WHATWG Workers](https://html.spec.whatwg.org/multipage/workers.html#workers) 这是适合本项目离线分析基准的实现建议：把读取/解码、初始化、PCM复制、DSP遍历与结果导出分别计时。若只测 Worker DSP，应标为“离线PCM分析”，不可写成已测完整 OfflineAudioContext 渲染。

`decodeAudioData` 使用浏览器支持的音频格式，并可能把解码结果重采样到 context 的采样率。[W3C decodeAudioData 算法](https://www.w3.org/TR/2026/WD-webaudio-1.1-20260922/#dom-baseaudiocontext-decodeaudiodata) 因此，同一压缩文件经不同解码路径所得PCM未必能直接作为数值一致性 oracle；性能对比可先给双方同一份 float PCM，文件加载体验另测。

## JavaScript、WASM 与 native SIMD

WebAssembly 的标准 vector 类型是 `v128`；Emscripten 使用 `-msimd128` 启用 SIMD，并说明多数256-bit AVX2操作会拆成两条128-bit操作。[WebAssembly Core vector types](https://webassembly.github.io/spec/core/syntax/types.html#vector-types)、[Emscripten SIMD支持](https://emscripten.org/docs/porting/simd.html)

这对本项目四路double AVX2 kernel意味着需要重新选择WASM布局或接受拆分。不能仅凭128/256位宽推导“WASM慢两倍”：FFT实现、指令映射、编译器、JIT、边界调用与内存布局也在比较范围内。这里是对源码和平台机制的推论，实际差距必须由相同工作量测量。

Web平台允许把C/C++ DSP与AudioWorklet组合，不要求在“保留C++算法”和“Web界面”之间二选一。[Emscripten Wasm AudioWorklets API](https://emscripten.org/docs/api_reference/wasm_audio_worklets.html) 若采用共享内存/pthreads，部署还需要正确配置COOP/COEP；单线程WASM或普通Worker不因此自动要求pthreads。[Emscripten pthreads部署要求](https://emscripten.org/docs/porting/pthreads.html)

本轮若只实现JS版本，其实测结论应限定为该JS实现；不得把结果推广为已测WASM，也不得用官方“可运行C++”文档代替WASM实测。

## 系统声音与输入能力

Windows原生WASAPI Loopback可从rendering endpoint捕获正在播放的音频流；这是现有引擎设备选择路径对应的平台能力。[Microsoft Loopback Recording](https://learn.microsoft.com/en-us/windows/win32/coreaudio/loopback-recording)

浏览器标准 `getDisplayMedia` 是不同入口：调用需要用户激活，每次由用户选择共享面；授权不可保存为永久granted。规范拒绝audio-only请求，而且允许audio+video请求只返回video，所以调用成功后仍须检查audio track。[W3C Screen Capture，§5.1](https://www.w3.org/TR/2026/WD-screen-capture-20260827/#dom-mediadevices-getdisplaymedia)

Chrome的 `systemAudio` 控制共享界面是否提供系统音频选项，不等于按Windows endpoint ID打开任意输出设备；Chrome也不允许网站预选某个具体窗口或屏幕。[Chrome共享控制说明](https://developer.chrome.com/docs/web-platform/screen-sharing-controls#systemAudio) 浏览器、操作系统、用户选择共同决定实际音频来源，必须在目标部署环境人工验证；本文不从规范推导全平台兼容表。

对当前产品，需分别评估“浏览器里播放用户选择的文件”和“持续捕获Windows系统声音”。前者可用同一DSP做实时/离线实验；后者还有独立的平台入口差异，不能仅根据算力结果判定能完整替代现有 `AudioSession`。此为能力对照后的产品层推论，不构成最终架构决定。

## 结论边界

文献支持Web能够运行自定义实时DSP、离线处理及WASM移植；它们没有给出本项目在本机的性能倍数。评估结果至少应说明：是否与正式算法一致、是否包含RhythmFrame、是否为真正AudioWorklet运行、是否测文件解码和绘制、是否测系统音频入口、是否测端到端延迟。已有C++历史基准仅供复测线索，不能直接与另一时间/参数下的Web结果计算最终倍数。[既有性能记录](../design/engine-performance.md)

## 补充：通过 CDP Tracing 测量 AudioWorklet 回调

本机实验发现 Edge 157 的 AudioWorkletGlobalScope 中没有 `performance`；因此，本机不能用 `performance.now()` 在 `process()` 内打点。此为当前实验环境观察，不推广为所有浏览器的永久限制。

Chromium 自带的 native trace 可以提供不依赖该 JS 对象的计时。下表经核对 Chromium main 的固定 revision `d569e535cd109301a04b8f5d4ebb905732c5cec2`；Edge 实际构建仍须用 `Tracing.getCategories` 和捕获事件核验。源码中的 `TRACE_DISABLED_BY_DEFAULT("name")` 在配置中使用 `disabled-by-default-name`。

| JSON trace 的 name | category | 测量范围 |
| --- | --- | --- |
| `AudioWorkletHandler::Process` | `disabled-by-default-webaudio.audionode` | Handler 整段，包括输入输出准备、AudioParam计算、Processor调用和后续状态处理。 |
| `AudioWorkletProcessor::Process` | `disabled-by-default-audio-worklet` | Processor整段，包括V8作用域、buffer/topology处理、author回调、输出复制。 |
| `AudioWorkletProcessor::Process (author script execution)` | `disabled-by-default-audio-worklet` | 获取/检查process方法、绑定调用及用户process回调；是最接近单次author callback的现成span，仍含binding开销。 |

来源：[AudioWorkletHandler源码](https://chromium.googlesource.com/chromium/src/+/d569e535cd109301a04b8f5d4ebb905732c5cec2/third_party/blink/renderer/modules/webaudio/audio_worklet_handler.cc#120)、[AudioWorkletProcessor源码](https://chromium.googlesource.com/chromium/src/+/d569e535cd109301a04b8f5d4ebb905732c5cec2/third_party/blink/renderer/modules/webaudio/audio_worklet_processor.cc#446)。较早固定revision也有相同author span，可见名称并非本次新增实验代码：[2025 Chromium源码](https://chromium.googlesource.com/chromium/src/+/c3cb7e2bcae4f45427e46fe71222473ba26aa17a/third_party/blink/renderer/modules/webaudio/audio_worklet_processor.cc)。这些名称属于实现细节，不是Web标准API承诺。

可向支持该协议的 CDP session 发送以下 `Tracing.start` 参数；先注册事件接收器，再开始已预热的测量区间：

```json
{
  "transferMode": "ReportEvents",
  "traceConfig": {
    "recordMode": "recordContinuously",
    "includedCategories": [
      "disabled-by-default-audio-worklet",
      "disabled-by-default-webaudio.audionode"
    ],
    "excludedCategories": ["*"]
  }
}
```

协议提供 `Tracing.getCategories`、`Tracing.dataCollected`、`Tracing.end` 与 `Tracing.tracingComplete`，最终事件中的 `dataLossOccurred` 可检查已知丢失；若改用 `ReturnAsStream`，则从最终stream通过IO域读取。参数、返回值与事件以[CDP Tracing协议原始定义](https://github.com/ChromeDevTools/devtools-protocol/blob/master/pdl/domains/Tracing.pdl)为准。

测量脚本应一次只保留一个被测context/backend，收集 `dataCollected.value`，结束后等待 `tracingComplete`。精确匹配author span的完整name；父span与topology子span不可相加，否则重复计时。Chrome JSON trace的complete事件用 `ph: "X"` 和 `dur`（µs）；若导出为begin/end事件，则按进程、线程和嵌套栈配对。[Chromium Catapult格式入口](https://chromium.googlesource.com/catapult/+/HEAD/docs/trace-event-format.md)、[Chrome tracing格式定义](https://docs.google.com/document/d/1CvAClvFfyA5R-PhYUmn5OOQtYMH4h6I0nSsKchNAySU/edit)

建议同时报告author span和外层Processor span的P50/P95/P99/max，以及有效span数量、block长度、采样率、trace时长和数据丢失标志。trace开销及OS抢占可能进入wall time，不能把span当成纯DSP CPU time。没有span或已知丢失时应判为测量失败；主线程消息到达间隔、`currentFrame`、`currentTime`都不能替代单次回调耗时。这个边界来自源码中的计时位置与音频时钟含义；实际deadline miss、听感glitch及端到端延迟仍需独立证据。
