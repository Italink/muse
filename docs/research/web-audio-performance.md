# muse：Native C++ 与 Web 同机对照

日期：2026-11-12。原型：[examples/webbenchmark](https://github.com/Italink/muse/blob/a94a26d53d02546fb78044db12d77f8182cd1215/examples/webbenchmark/README.md)；[原始结果](experiments/web-audio-benchmark-results.json)；[平台能力与一手来源](web-audio-platform-sources.md)。

本文数字对应原始 JSON 中记录的固定源码快照，早于 2026-11-13 的 2048 柱与 Native AVX2 交错 batch 优化。最新代码重新构建后的性能倍数需要复测，不能直接沿用本报告；快速验证可通过 `--output` 另存结果，保留本次历史测量。

## 建议

**保留 C++ 分析核心，需要浏览器产品时将核心编译成 WebAssembly SIMD。** 当前核心在本机浏览器中的离线耗时只比 Native AVX2 高约11%–15%，足以支持默认频谱和相当宽裕的离线分析。纯 Web 产品可以继续验证，当前证据没有要求把 DSP 全部重写成 JavaScript。

若产品的主要输入是 Windows 系统输出声音，Native `AudioSession` 与 WASAPI Loopback 仍有明显功能优势：浏览器共享声音需要用户操作和来源选择，且所选来源可能根本不提供 audio track。若主要输入是网页内播放或用户打开的音乐文件，Web + WASM 更有吸引力。相关限制来自规范与官方文档，见[平台来源核查](web-audio-platform-sources.md)。

此处是实验建议，尚未确立架构 ADR。结果限定于本机 Windows 桌面与 Edge，不是移动端或后台长期运行保证。

## 比较了什么

使用同一套正式 `SpectrumAnalyzer` 和 `RhythmTracker`：2048-point Hann FFT、256-sample hop、变窗因果 tone bank、各声道功率聚合、显示处理和 RhythmFrame 全部保留。没有改成浏览器 `AnalyserNode`，也没有减少频带、观察窗或节奏功能。[分析源码](../../engine/muse/Analysis.cpp)、[公共配置](../../include/spectrum/Analysis.h)。

| 路径 | 实现 |
| --- | --- |
| Native AVX2 | MSVC Release，运行时 CPU dispatch，四个 double 频带并行 |
| Native scalar | 同一算法，关闭手写 AVX2 tone kernel |
| WebAssembly SIMD | 相同 C++ 核心，两个 `f64x2` 实现四频带计算 |
| WebAssembly scalar | 同一算法，不启用 WASM SIMD |
| JavaScript | 同一 C++ 核心经 Emscripten wasm2js 生成 |

JavaScript 行用于隔离运行环境与 SIMD 的影响，**不能代表最优手写 JS 实现**。WASM 版本也是浏览器版本；“C++ 核心”和“Web 产品”可以同时成立。

环境：AMD Ryzen 9 9950X、Windows x64、32 logical processors、Edge 157、MSVC 19.44、Emscripten 4.0.23。Native 使用 `/O2 /fp:precise` 和 IPO；Web 使用 `-O3 -ffp-contract=off`，SIMD 版本另用 `-msimd128`。保留 double，不启用 fast-math。具体浏览器版本、源码 SHA256、资产 SHA256 和输入 SHA256 保存在原始 JSON。

构建时固定一份 `build/web-benchmark/source/`，五条路径均使用同一快照。开发期间工作区的节奏实现曾同时更新；未固定源码时出现的版本差异已排除，未用那些数据判断运行环境的数值差异。

## 离线 PCM 分析

同一份确定性 float32 stereo PCM，30秒。计时包含256-sample输入复制与 `push()`；排除输入生成、文件读取、下载、解码、构造、结果导出和绘图。每条路径一次不计时 warmup，再五次运行取 wall time 中位数。Web 在 Dedicated Worker 中遍历 PCM，**未测 `OfflineAudioContext` 整图渲染**。

### 默认64 bands

| 路径 | 44.1 kHz / 30秒 | 48 kHz / 30秒 | 48 kHz 相对 Native AVX2 耗时 | 48 kHz 离线速度 |
| --- | ---: | ---: | ---: | ---: |
| Native AVX2 | 269.24 ms | 305.99 ms | 1.00× | 98.0× realtime |
| Native scalar | 776.83 ms | 882.51 ms | 2.88× | 34.0× realtime |
| WebAssembly SIMD | 303.48 ms | 339.14 ms | 1.11× | 88.5× realtime |
| WebAssembly scalar | 801.59 ms | 921.34 ms | 3.01× | 32.6× realtime |
| JavaScript | 926.06 ms | 1048.52 ms | 3.43× | 28.6× realtime |

`RTF = wall time / 音频时长`，越小越快；表中“离线速度”为其倒数。默认48 kHz下，Native AVX2 的 RTF 约0.0102，WASM SIMD 约0.0113，JavaScript 约0.0350。

此处性能差距的重要来源是是否有显式 tone-bank SIMD：WASM scalar 比 Native scalar 只慢约4.4%，但比 Native AVX2 慢约3倍。不能把后者全部称为“浏览器开销”，也不能仅凭128-bit与256-bit位宽推导速度比。

### 160 bands 压力配置

48 kHz stereo，其余配置不变。

| 路径 | 处理30秒音频 | 离线速度 |
| --- | ---: | ---: |
| Native AVX2 | 917.91 ms | 32.7× realtime |
| Native scalar | 3436.53 ms | 8.7× realtime |
| WebAssembly SIMD | 1057.07 ms | 28.4× realtime |
| WebAssembly scalar | 3417.52 ms | 8.8× realtime |
| JavaScript | 3743.01 ms | 8.0× realtime |

WASM SIMD 在这组负载比 Native AVX2 多耗时约15.2%。离线快于实时仍不保证每次实时 callback 都在截止前完成，下一节单独检查尾延迟。

## 实时回调

双方使用相同的两秒 stereo PCM 循环、两秒分析历史 warmup，随后测八秒。48 kHz，实际 quantum 为128 frames，单次时间预算 **2.667 ms**；每组3000次回调。

Web 使用真实 `AudioContext` / `AudioWorklet`，通过 Chromium trace 的精确事件 `AudioWorkletProcessor::Process (author script execution)` 计时。计时包含输入整理、分析、周期快照与消息发送，不包含主线程 canvas 绘制；Native 为输入复制与分析的 paced PCM replay，不经过声卡回调。计时方式与对应官方源码见[来源核查](web-audio-platform-sources.md)。

| 路径 | 64带 P99 | 64带最大值 | 160带 P99 | 160带最大值 | 超预算次数：64 / 160带 |
| --- | ---: | ---: | ---: | ---: | ---: |
| Native AVX2 | 0.150 ms | 0.289 ms | 0.393 ms | 0.665 ms | 0 / 0 |
| Native scalar | 0.379 ms | 0.542 ms | 1.168 ms | 6.865 ms | 0 / 1 |
| WebAssembly SIMD | 0.194 ms | 0.487 ms | 0.450 ms | 0.700 ms | 0 / 0 |
| WebAssembly scalar | 0.416 ms | 0.607 ms | 1.150 ms | 1.245 ms | 0 / 0 |
| JavaScript | 0.490 ms | 1.361 ms | 1.035 ms | 2.207 ms | 0 / 0 |

默认64 bands下，WASM SIMD的P99约为预算的7.3%，Native AVX2约5.6%；160 bands下分别约16.9%与14.7%。这支持在本机继续使用 AudioWorklet + WASM SIMD。JavaScript本轮也在预算内，但160带最大值已达到预算约82.8%，需要在目标设备上继续观察尾延迟。

Native scalar的单个6.865 ms outlier是wall time观测，可能包含线程被调度出去的时间；不能由这一个样本推导平台整体更不稳定。所有超预算计数均不等于实际可闻掉音数，连续 `currentFrame` 也不能证明设备没有 underrun。Web trace没有报告数据丢失。

浏览器报告 `baseLatency = 10 ms`、`outputLatency = 40 ms`。这是输出路径字段，不是采集到频谱画面的端到端实测，也不能替换频带观察窗。

## 数值与页面验证

35组运行环境/输入组合完成 checkpoint 对照，另检查三条路径的127-sample任意分块末帧，共38项数值检查。覆盖44.1/48 kHz、64/160/17 bands、静音、反相 stereo、mono 和8 channels。

每个 checkpoint 比较所有频带及17项辅助输出，包括 RMS、gain、观察窗、Tempo、Beat Phase、Confidence、事件计数和三频段功率。与 Native AVX2 的最大绝对误差约 **8.24e-14**，阈值为1e-6；没有用截图相似代替数值核对。此检查按间隔采样 checkpoint，并非逐 sample 独立算法证明。

页面验证通过三个 backend 的文件播放、频谱绘制与停止、Worker 文件分析、离线基准按钮、JSON 导出，以及桌面/手机宽度布局；结果见原始 JSON 的 `uiValidation`。现有6项 CTest 全部通过。系统共享声音的用户选择弹窗未自动化验证。

## 需要继续验证的边界

- 当前实时 Web 输入是确定性 PCM 和静音输出，不是硬件 loopback，也没有测输入到画面的端到端延迟。
- Native paced replay 不经过 WASAPI；它能比较回调工作量，不能证明两种主机有相同的调度可靠性。
- 压缩音频解码、加载与初始化、文件内存峰值、WASM首次编译和 UI 绘制不在离线耗时内。Demo 有实际文件路径，但不能将PCM基准冒称完整文件导入速度。
- 原型固定64 MiB WASM linear memory，并为对照导入多个 backend；尚未优化首次加载和内存占用，不据本轮耗时推导内存优劣。
- 默认64 bands的观察窗约10.67–104.29 ms；5.33 ms的分析hop、2.67 ms的回调预算和0.x ms的计算耗时都不能消除低频观察窗的历史需求。
- 未测 Firefox、Safari、移动设备、浏览器后台、省电模式、长时间运行、并行多个分析器或多首文件批量分析。

若以桌面系统声音为核心，继续以 Native 为主；若以文件和网页内音频为核心，下一步可把这个 WASM 原型接入实际产品 UI，再测目标低配设备和输入到画面的延迟。无需先重写一套 DSP 才能验证 Web 体验。
