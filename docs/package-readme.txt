SpectrumEngine：实时音乐频谱

运行 bin/QtDemo.exe，在界面选择系统输出、麦克风或打开音乐文件。也可使用 bin/QtDemo.exe --microphone 直接采集默认麦克风。

“实时四轨分离”在 Qt 进程内运行 C++ / ONNX Runtime / DirectML，不需要 Python 或后台分析服务。新默认为约 1 s 历史与低延迟挡位（每批约 46 ms），复用重叠历史的原始 STFT，优先显示最新结果；变窗响应为原默认 1，保留窄峰谱形。双击 Start-1s-LowLatency.cmd 可明确进入该组合；直接打开 bin/QtDemo.exe 会保留此前手选模型。方案/质量、资源挡位和附加上下文分别控制模型、计算频率与等待时间；四轨可独立查看与录制。另提供两种 CPU mixed INT8 实验档及线程数选择。Native 说明位于 share/doc/spectrumengine/native-stems.md。

SCNet 用户端候选模型包保留 MIT、作者的权重许可确认与转换来源。HT-Demucs 旧实现及其权重仅为本机研究参照，不包含在此候选包中。实际占用与实时能力取决于设备及所选挡位，CPU 档用于功能调试。

正式 C++ 接口和构建文档位于 share/doc/spectrumengine；头文件位于 include，静态库位于 lib。
统一读取与热配置使用 AudioAnalyzer / AudioSession / AnalysisReader；独立 consumer 位于 share/doc/spectrumengine/examples/sdk-consumer。
分轨使用不依赖 Qt 的 StemAnalyzer，按声部与 Feature 订阅，独立读取分轨 PCM；Qt 增加声部/特征筛选。接口说明见 stems-api.md，独立 consumer 位于 share/doc/spectrumengine/examples/stems-consumer。只订阅人声可省其它轨的重建和分析，NN 主体仍联合计算四轨。
对应项目及 FFTW 源码位于 source/SpectrumEngine-source.zip。
第三方依赖授权位于 share/licenses/spectrumengine。

默认方案为已确认的“变窗 · 重叠覆盖”。用户音乐和本机研究缓存未包含在包中。
