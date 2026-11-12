SpectrumEngine：实时音乐频谱

运行 bin/QtDemo.exe，在界面选择系统输出、麦克风或打开音乐文件。也可使用 bin/QtDemo.exe --microphone 直接采集默认麦克风。

正式 C++ 接口和构建文档位于 share/doc/spectrumengine；头文件位于 include，静态库位于 lib。
统一读取与热配置使用 AudioAnalyzer / AudioSession / AnalysisReader；独立 consumer 位于 share/doc/spectrumengine/examples/sdk-consumer。
对应项目及 FFTW 源码位于 source/SpectrumEngine-source.zip。
第三方依赖授权位于 share/licenses/spectrumengine。

默认方案为已确认的“变窗 · 重叠覆盖”。用户音乐和本机研究缓存未包含在包中。
