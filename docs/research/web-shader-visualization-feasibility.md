# muse：独立网页音频可视化可行性

核查日期：2026-11-13。用户本轮已将范围收敛为**单个可视化网页，暂不作为桌面壁纸**。本文区分当前实现、既有实验、本次验证和后续建议；不新增 SDK 或网页代码。

后续实现已落到 [Zippy Zaps Web Demo](../../examples/wallpaper/README.md)；本文保留研究时点的能力判断，当前运行与验证方式以 Demo 说明为准。

## 结论与建议

**引擎分析核心已经能在网页中运行，可以用它把音频实时映射到 shader 效果。** 当前仓库已有 `AudioWorklet + WebAssembly SIMD` 原型，使用正式 `SpectrumAnalyzer` 与 `RhythmTracker`。主要缺口是稳定的 JS 数据接口，以及把数据送入 WebGL shader 的 renderer/adapter；不需要先重写分析算法。[Web 原型说明](https://github.com/Italink/muse/blob/a94a26d53d02546fb78044db12d77f8182cd1215/examples/webbenchmark/README.md)、[Web 构建](https://github.com/Italink/muse/blob/a94a26d53d02546fb78044db12d77f8182cd1215/examples/webbenchmark/CMakeLists.txt)、[当前 Canvas 2D 页面](https://github.com/Italink/muse/blob/a94a26d53d02546fb78044db12d77f8182cd1215/examples/webbenchmark/index.html)

建议第一版沿用现有 WASM SIMD 路径，优先支持网页内音乐文件播放，增加一个 WebGL2 单 pass 效果；共享系统声音作为用户主动开启的可选输入。AI 根据明确的数据契约生成 GLSL、映射和参数，运行时由本地 DSP 与 GPU 执行。下面是建议的数据流，并非当前已全部实现：

```mermaid
flowchart LR
    A[音乐文件播放] --> C[Web Audio PCM]
    B[用户选择共享声音] --> C
    C --> D[AudioWorklet + WASM SIMD]
    D --> E[版本化 AudioFrame]
    E --> F[JS 参数映射]
    F --> G[WebGL2 shader]
```

此建议复用已有文件/共享音频入口与 Worklet；WASM 在 AudioWorklet 音频线程运行有官方实现依据，WebGL2 提供 canvas 的 GPU rendering context。[当前页面](https://github.com/Italink/muse/blob/a94a26d53d02546fb78044db12d77f8182cd1215/examples/webbenchmark/index.html)、[worklet](https://github.com/Italink/muse/blob/a94a26d53d02546fb78044db12d77f8182cd1215/examples/webbenchmark/worklet.mjs)、[Chrome AudioWorklet design pattern](https://developer.chrome.com/blog/audio-worklet-design-pattern)、[Khronos WebGL2 规范，当前 Editor's Draft](https://registry.khronos.org/webgl/specs/latest/2.0/)

## 当前能力与缺口

| 核查项 | 结论与来源 |
| --- | --- |
| 相同算法能否在 Web 运行 | 已有 Emscripten 独立构建，输出 WASM SIMD、WASM scalar 与 wasm2js JavaScript；编译正式 `Analysis.cpp`、`RhythmTracker.cpp` 和 FFTW，保留原分析方法。[构建](https://github.com/Italink/muse/blob/a94a26d53d02546fb78044db12d77f8182cd1215/examples/webbenchmark/CMakeLists.txt)、[README](https://github.com/Italink/muse/blob/a94a26d53d02546fb78044db12d77f8182cd1215/examples/webbenchmark/README.md) |
| 输入与运行方式 | 已有音乐文件播放、AudioWorklet 实时分析、Worker 离线 PCM 分析、用户选择共享声音，以及本地 HTTP server；Web 原型使用 Canvas 2D 画频谱。[页面](https://github.com/Italink/muse/blob/a94a26d53d02546fb78044db12d77f8182cd1215/examples/webbenchmark/index.html)、[Worker](https://github.com/Italink/muse/blob/a94a26d53d02546fb78044db12d77f8182cd1215/examples/webbenchmark/offline-worker.mjs)、[server](https://github.com/Italink/muse/blob/a94a26d53d02546fb78044db12d77f8182cd1215/examples/webbenchmark/server.mjs) |
| 可用分析数据 | 实验 bridge 输出 `bandCount` 个 heights 加17个数值，包括音频时间、RMS、gain、窗口时长、Tempo、Beat Phase、Confidence、Onset/Accent strength、事件累计计数和三频段 power。[Bridge.cpp](https://github.com/Italink/muse/blob/a94a26d53d02546fb78044db12d77f8182cd1215/examples/webbenchmark/Bridge.cpp) |
| Web 接口是否完整 | 尚非正式 Web SDK：接口名为 `bench_*`，输入最多256 frames；flat array 不包含正式接口的 stream/config 信息、typed event list，也没有 raw waveform 或线性 FFT texture。[bridge](https://github.com/Italink/muse/blob/a94a26d53d02546fb78044db12d77f8182cd1215/examples/webbenchmark/Bridge.cpp)、[正式 AnalysisFrame](../../include/spectrum/Realtime.h) |
| 更新频率 | Worklet 约每12个 render quantum 发快照；48 kHz、128-frame quantum时约32 ms/31.25 Hz。分析随 PCM 推进，画面刷新应单独驱动；累计事件计数不能恢复多个事件各自的时间。[worklet](https://github.com/Italink/muse/blob/a94a26d53d02546fb78044db12d77f8182cd1215/examples/webbenchmark/worklet.mjs)、[bridge](https://github.com/Italink/muse/blob/a94a26d53d02546fb78044db12d77f8182cd1215/examples/webbenchmark/Bridge.cpp) |
| 图形层 | 当前页面尚无 WebGL shader renderer、Shadertoy adapter 或多 pass graph；需要新增 shader 编译、uniform/texture 绑定、尺寸更新和绘制循环。[页面](https://github.com/Italink/muse/blob/a94a26d53d02546fb78044db12d77f8182cd1215/examples/webbenchmark/index.html)、[Khronos WebGL API](https://registry.khronos.org/webgl/specs/latest/1.0/#5.14) |
| 正式 Native 服务 | `AudioSession`/`AudioAnalyzer` 已有更完整的 clock、输入状态、config revision 和 typed Rhythm Events，Web 原型只移植分析核心；不能把已有 Windows Native library 直接当作浏览器模块使用。[Session.h](../../include/spectrum/Session.h)、[Realtime.h](../../include/spectrum/Realtime.h)、[主构建](../../CMakeLists.txt) |

### 性能证据与本次验证

既有同机报告中，48 kHz、64 bands 的 WASM SIMD author callback P99 为0.194 ms，160 bands 为0.450 ms；这些是2026-11-12固定源码快照的结果，包含实验 Worklet 的部分通信工作，不包含主线程绘图。实验覆盖17/64/160 bands，不能外推为当前2048 bands、4K shader 或所有设备的实时保证。[性能报告](web-audio-performance.md)

本次额外执行现有 WASM SIMD 产物：在 Node 中创建48 kHz、stereo、64 bands实例，以256-frame分块输入1秒、440 Hz、振幅0.2的双声道 PCM；81项输出全部 finite，最大height约0.61306，audioTime约0.99733秒，RMS约−16.9897 dB，实例销毁成功。两个 WASM 产物通过 `WebAssembly.validate`；临时本地 server 的页面、Worklet、SIMD module 与 WASM 请求均为200，WASM MIME 为 `application/wasm`。这是本次执行记录，只证明产物可执行和资源可达，**不是本次浏览器 AudioWorklet、共享声音或 shader 渲染测试**。[执行入口](https://github.com/Italink/muse/blob/a94a26d53d02546fb78044db12d77f8182cd1215/examples/webbenchmark/engine.mjs)、[bridge](https://github.com/Italink/muse/blob/a94a26d53d02546fb78044db12d77f8182cd1215/examples/webbenchmark/Bridge.cpp)、[HTTP 路由](https://github.com/Italink/muse/blob/a94a26d53d02546fb78044db12d77f8182cd1215/examples/webbenchmark/server.mjs)

## 共享系统声音的限制

普通网页的 `getDisplayMedia()` 需要 transient user activation，每次让用户选择共享面，授权不能永久保存；规范拒绝 audio-only 请求，即使请求 audio + video，也允许只返回 video。当前 Demo 已检查 audio track 是否存在。Chrome 的 `systemAudio` 是共享选择器选项，不是任意 Windows output endpoint 的直接访问接口。[W3C Screen Capture §5.1，2026-08-27 Working Draft](https://www.w3.org/TR/2026/WD-screen-capture-20260827/#dom-mediadevices-getdisplaymedia)、[Chrome screen sharing controls](https://developer.chrome.com/docs/web-platform/screen-sharing-controls#systemAudio)、[Demo 捕获入口](https://github.com/Italink/muse/blob/a94a26d53d02546fb78044db12d77f8182cd1215/examples/webbenchmark/index.html)

因此第一版采用“选择音乐文件 → 播放并实时可视化”最直接；需要响应其他应用时，再让用户点击共享声音并处理无 audio track、停止共享、输入切换等状态。这是基于已实现入口与平台限制的范围建议，不承诺所有浏览器和来源都能捕获系统声音。[当前输入入口](https://github.com/Italink/muse/blob/a94a26d53d02546fb78044db12d77f8182cd1215/examples/webbenchmark/index.html)、[已有平台核查](web-audio-platform-sources.md)

## Shadertoy 链接的核验边界

用户指定 [Shadertoy XXyGzh](https://www.shadertoy.com/view/XXyGzh)。本次无法获取原始页面与 shader source：网页抓取返回402，直接 HTTP 访问返回403，嵌入页和官方 howto 也未能读取。这不能据此解释为原作品需要付费或无法移植。**具体源码、render passes、iChannel 输入、是否原生响应音频及授权均未核验，不能承诺直接复制即可运行。**

通用适配方式可以核实：Three.js 官方示例把 Shadertoy 风格 `mainImage(out vec4, in vec2)` 包进 fragment shader 的 `main()`，由应用提供 `iTime`、`iResolution`，需要纹理时显式绑定 `iChannel0`。这些名字属于 wrapper 约定，GPU 使用的程序、uniform 和 texture 由网页应用创建、绑定。采用 WebGL2 时还需匹配其 GLSL 版本与 fragment output，不能机械照搬 WebGL1 示例。[Three.js 官方适配示例](https://threejs.org/manual/pages/shadertoy.html)、[Khronos WebGL2 规范](https://registry.khronos.org/webgl/specs/latest/2.0/)

拿到原 shader 后，应确认是否只有 Image pass，是否依赖 Common、Buffer A–D、feedback、外部纹理或音频 texture，以及各输入的采样设置。若它只依赖时间，还要新增音频参数映射。不能默认 `iChannel0` 就是声音；也不能把本引擎已做显示处理的 heights 冒充线性 FFT 或 waveform。本次未从 Shadertoy 一手来源核验“512×2 audio texture”的实现，不把这一常见约定视为该作品已确认的输入要求。[适配所需绑定见 Three.js 示例](https://threejs.org/manual/pages/shadertoy.html)、[当前 bridge 数据](https://github.com/Italink/muse/blob/a94a26d53d02546fb78044db12d77f8182cd1215/examples/webbenchmark/Bridge.cpp)

## 让 AI 编写效果需要什么

建议新增稳定的 JS `AudioFrame` adapter 与 effect uniform schema/manifest，并给出一份最小可运行效果。AI 据此生成 GLSL、映射曲线和参数，运行时只执行已生成代码与本地音频分析。现有 flat array 的字段顺序应封装在 adapter 内，效果本身读取具名字段。这是待实现建议，当前只有实验性 JS adapter。[engine.mjs](https://github.com/Italink/muse/blob/a94a26d53d02546fb78044db12d77f8182cd1215/examples/webbenchmark/engine.mjs)、[Bridge.cpp](https://github.com/Italink/muse/blob/a94a26d53d02546fb78044db12d77f8182cd1215/examples/webbenchmark/Bridge.cpp)

| 分析结果 | 可尝试的视觉映射 | 必须明确的语义 |
| --- | --- | --- |
| 频谱 heights、frequencies | 条纹、轮廓、局部形变 | heights 是处理后的显示结果；频率轴须显式传递，不能假设等间隔 FFT bins。 |
| bass/mid/treble power | 低频控制尺寸，中频控制扭曲，高频控制细节 | power 是线性功率，需要标定、压缩或归一化，不能直接假设0–1。 |
| RMS dBFS | 总体活力或亮度 | dB 是对数量，需规定映射区间与静音行为。 |
| Onset / Accent Events | 闪光、冲击波、瞬态脉冲 | 保留事件时间与丢失信息；事件累计计数不能替代完整事件记录。 |
| Tempo、Beat Phase、Confidence | 连续周期运动、旋转、纹理速度 | confidence不足时应退化；预测 Beat 不等于检测到新的声音。 |

表中视觉映射属于建议，分析含义以正式类型和领域文档为准。`AudioFrame` 还应明确 `schemaVersion`、`streamId`、音频 clock、`configRevision`、ready/state、单位/范围；完整 typed events 需按正式实时服务语义扩展 Web 导出。uniform schema 则说明参数 type、范围、默认值、映射曲线和时间响应，让生成效果具有可检查的输入输出。[Realtime.h](../../include/spectrum/Realtime.h)、[Analysis.h](../../include/spectrum/Analysis.h)、[CONTEXT.md](../../CONTEXT.md)、[有界 reader 决策](../adr/0001-bounded-realtime-readers.md)

## 网页 MVP 建议

建议第一版包含音乐文件选择、播放/暂停、一个音频响应 shader、音频响应强度和画质/分辨率参数，以及静音退化；系统声音共享作为可选入口。先用单 pass renderer 和少量具名 uniforms 验证映射，再按实际选定 shader 决定是否需要多 pass 或音频 texture。此为后续实现范围建议，不在本次研究中创建任务或确定架构。

验证时分别检查 DSP、数据发送、参数映射与 GPU 绘制；覆盖静音、暂停恢复、切换音频、不同长宽比、WebGL context loss，以及共享来源不提供音频的情况。已有 DSP 数字不包含 shader，不能直接承诺4K/60 FPS。[已有实验边界](web-audio-performance.md)、[WebGL context loss](https://registry.khronos.org/webgl/specs/latest/1.0/#5.15.2)

## 未来扩展：桌面壁纸

当前不需要壁纸宿主。以后若加入 Wallpaper Engine，其官方回调提供128个处理后频带值，协议为左64 + 右64、约30 Hz；Lively 的 `--audio`/`livelyAudioListener` 虽也返回128值，不能套用同一声道布局。这些都不是 PCM，无法直接送入现有 WASM PCM 入口以复现本引擎完整分析。若要持续复用本引擎系统采音与分析，可另行评估 Native AudioSession/WASAPI → bridge → 网页；这不是当前网页 MVP 的依赖。[Wallpaper Engine Audio Visualization](https://docs.wallpaperengine.io/en/web/audio/visualizer.html)、[Lively System Data](https://github.com/lively-community/lively/wiki/Web-Guide-V-%3A-System-Data)、[Lively 固定实现](https://github.com/lively-community/lively/blob/25a0a5f4ed1988ff42117d3a17feb321062237fe/src/Lively/Lively.Common.Services/NAudioVisualizerService.cs)、[Microsoft WASAPI Loopback](https://learn.microsoft.com/en-us/windows/win32/coreaudio/loopback-recording)
