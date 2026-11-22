SpectrumEngine：实时音乐频谱

运行bin/QtDemo.exe，在界面选择系统输出、麦克风或打开音乐。默认256柱，恢复默认亦为256柱。分轨在Qt进程内运行C++ / ONNX Runtime / DirectML，不需要Python或后台分析服务。

性能只有三个挡位：低延迟（约0.5 s历史）、平衡（约1 s，默认）、质量（约2 s）。统一控制模型、处理周期与输入排队上限。历史是已收到的音频，不是固定等待时间；实际模型为0.4875 / 0.975 / 1.95 s，日志保留精确值。切档会短暂重新准备模型。

Start-LowLatency.cmd：优先跟手，约23 ms处理一批新音频，短历史可能增加串轨。
Start-Balanced.cmd：响应与计算折中，约46 ms处理一批新音频。
Start-Quality.cmd：使用更多历史，约46 ms处理一批新音频，单次计算更重。

旧模型质量、资源挡位、附加上下文、CPU线程和慢mask配置入口已移除。计算后端与部署目录独立设置，CPU线程自动配置。实际响应还包含音频采集、分析窗、推理与屏幕延迟，实时能力取决于设备。四轨仍支持按需分析与录制，公共柱数和谱形参数独立保存。正常画面始终显示最新结果，文件单轨试听按音频时序对齐。

说明位于share/doc/spectrumengine/stem-performance-presets.md、stems-api.md、native-stems.md。正式C++接口位于include，静态库位于lib；StemAnalyzer不依赖Qt，使用StemPerformance选择性能。安装示例在share/doc/spectrumengine/examples/stems-consumer。

SCNet用户端候选模型保留MIT、作者权重许可确认和转换来源。HT-Demucs权重仅本机研究，不包含在用户候选包中。源码及FFTW源码位于source/SpectrumEngine-source.zip，第三方许可位于share/licenses/spectrumengine。

分离结果完成后直接唤醒SDK，Qt以最多一个待处理通知读取最新结果。同设置短测中，NN输出就绪到paint入口中位数约15.1→7.25 ms；这不包含NN本身、观察窗、音频设备或屏幕延迟，也不代表端到端延迟减半。细节及失败样本见share/doc/spectrumengine/stems-notification-latency.md。
