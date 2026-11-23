# muse Web 对照实验

此 Demo 把正式 `SpectrumAnalyzer` 与 `RhythmTracker` 编译到浏览器，保留相同变窗 tone bank、2048-point FFT、声道功率聚合、显示处理和节奏分析。它用于评估运行环境，不替代正式 `AudioSession`，也不决定最终架构。

五条执行路径：Native AVX2、Native scalar、WebAssembly SIMD、WebAssembly scalar、JavaScript。JavaScript 由相同 C++ 核心经 Emscripten wasm2js 生成，**不是手写 JS 算法的性能上限**。WASM SIMD 使用两个 `f64x2` 实现 Native AVX2 的四频带运算，保留 double 与运算顺序，不使用 fast-math。

## 构建

需要 Windows x64、MSVC、CMake、Ninja、Node.js，以及已激活的 Emscripten。本次使用 Emscripten **4.0.23**，工具链与生成产物保存在 ignored 的 `build/`，不随源码提交。

```powershell
git clone https://github.com/emscripten-core/emsdk.git build/toolchains/emsdk
python build/toolchains/emsdk/emsdk.py install 4.0.23
python build/toolchains/emsdk/emsdk.py activate 4.0.23
./examples/webbenchmark/build.ps1
```

已有 SDK 时传入 `-EmsdkPath C:/path/to/emsdk`。脚本自动加载 MSVC 环境；Ninja 仍需在 PATH，或使用 Visual Studio 附带的 Ninja。只构建 Native 对照可使用 `-NativeOnly`。

## 打开 Demo

```powershell
node examples/webbenchmark/server.mjs
```

浏览器打开 <http://127.0.0.1:8765>。页面支持音乐文件播放与实时分析、选择共享声音、Worker 离线分析、确定性输入基准和 JSON 导出。系统声音需要浏览器提供对应 audio track；来源选择与共享权限由用户操作。

默认仅监听 `127.0.0.1`。资源来自本地源码和 `build/web-benchmark/assets/`，不上传音频、不使用 CDN。请通过 HTTP 打开，不能直接双击 HTML。

## 复测

```powershell
npm install --prefix build/web-tools playwright
node examples/webbenchmark/run-benchmarks.mjs --quick
node examples/webbenchmark/run-benchmarks.mjs
```

默认使用本机 Edge；其他 Chromium 浏览器可设置 `SPECTRUM_BROWSER` 为 executable 路径。`--headed` 使用可见浏览器，`--offline-only` 只测离线路径；`--realtime-only` 保留已有离线数据及其环境记录，只复测实时路径。构建脚本的 `-ReuseSnapshot` 可复用上次固定的引擎源码。脚本会启动并关闭自己的浏览器与临时 HTTP server。`--quick` 用于检查环境与数值一致性，不能替代完整数据；默认每次运行覆盖原始结果文件，可用 `--output build/web-benchmark/quick-results.json` 将验证结果另存，保留历史报告。

结果写入 [web-audio-benchmark-results.json](../../docs/research/experiments/web-audio-benchmark-results.json)。构建脚本先固定 `build/web-benchmark/muse-source/` 源码快照，五条路径均使用该快照，避免并行编辑使比较失真。脚本记录环境、源码 SHA256、输入 SHA256、warmup 后重复样本、数值误差与实际 quantum。完整分析见 [性能报告](../../docs/research/web-audio-performance.md)，规范证据见 [平台来源核查](../../docs/research/web-audio-platform-sources.md)。已记录的完整基准早于 2048 柱与 Native AVX2 交错 batch 优化，性能倍数仅适用于 JSON 中记录的源码快照；浏览器实验当前验证范围为 17/64/160 bands。

## 测量口径

- 离线：同一份预生成 float PCM，256-sample 分块，包含输入复制与 `push()`，排除生成、磁盘、下载、解码、初始化、快照导出和绘图。一次不计时 warmup，正式负载五次运行取中位数。Worker 循环是离线 PCM 分析，未测试 `OfflineAudioContext` 的图渲染吞吐量。
- 数值：间隔检查所有频带和17项输出，包括窗长度、RMS、gain、Tempo、Beat Phase、Confidence、事件计数与三频段功率；同机 Native AVX2 为 oracle。覆盖44.1/48 kHz、64/160/17 bands、静音、反相 stereo、mono、8 channels和127-sample任意分块的末帧。
- 实时 Web：真实 `AudioContext` 调度 `AudioWorklet`，回调循环读取确定性的两秒 PCM，输出静音；两秒 warmup 后测八秒。使用 Chromium 的 `AudioWorkletProcessor::Process (author script execution)` trace 完整事件，不在 Worklet 内伪造高精度计时。它包含输入整理、WASM/JS、周期快照与 MessagePort 开销，并非纯 DSP 时间。
- 实时 Native：同一份两秒 PCM 循环，先推进两秒分析历史，再按音频时间以128-sample分块进行八秒 paced PCM replay，计时输入复制和分析；它不经过 WASAPI 或声卡回调，不能比较两种主机的调度可靠性。
- 超预算次数表示单次 callback wall time 大于实际 `quantum / sampleRate`，不等于已测可闻掉音次数。`currentFrame` 连续也不能证明底层设备未 underrun。`baseLatency`、`outputLatency` 是浏览器报告字段，不是端到端实测。
- 浏览器后台、移动设备、长时间运行、硬件 loopback 与输入到屏幕延迟需要进一步测试。当前测量可用于选择实验方向，不能外推成所有设备的实时保证。

依赖沿用项目的 FFTW 授权，见 [THIRD_PARTY_NOTICES](../../docs/THIRD_PARTY_NOTICES.md)。生成 Web 产物不能绕开原依赖的分发义务。
