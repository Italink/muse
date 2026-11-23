# Qt Native 实时四轨

实时四轨在 Qt 进程内运行 C++ / ONNX Runtime / DirectML，估计 Vocals / Drums / Bass / Other，并保留 Mixture。运行时不需要 Python、PyTorch、Triton、编译器或分析子进程。

## 性能挡位

界面只有一个性能选择，默认平衡：

| 性能挡位 | 显示历史 | 实际历史 | 完整分离周期 | 输入排队上限 |
| --- | --- | --- | --- | --- |
| 低延迟 | 0.5 s | 0.4875 s | 约23 ms | 60 ms |
| 平衡 | 1 s | 0.975 s | 约46 ms | 120 ms |
| 质量 | 2 s | 1.95 s | 约46 ms | 120 ms |

三档使用已有 FP16 图，附加上下文为0，CPU线程自动配置。模型质量、资源挡位、附加上下文、CPU线程和慢mask模式的旧配置入口均已移除。历史长度不是固定等待时间，挡位周期也不等于端到端延迟；实际日志保留精确 contextFrames。完整映射与迁移见 [三个统一性能挡位](../../../docs/design/stem-performance-presets.md)。

切档一次性应用整组参数，重新准备模型期间短暂中断；订阅与公共频谱参数保留。旧模型选择首次迁移到三个挡位之一。CPU/DirectML/CUDA是计算后端，模型目录是部署位置，独立于性能选择。CPU与低端GPU的实时能力需看实际耗时和drop，质量名称不保证所有音乐上的分离收益。

## 使用与调试

启用实时四轨后选择系统输出、麦克风或文件。输入限单/双声道8–192 kHz，内部转44.1 kHz stereo，多声道布局明确报告不支持。

- 订阅声部与分析内容独立配置；同声部多reader共享DSP。仅电平不做频谱/Tempo，仅节拍不生成柱高。未订阅项显示未订阅。单轨主要省其他轨的重建与分析，NN仍联合四轨。
- 普通画面始终显示最新结果；文件独轨试听自动按timestamp对齐。录音和试听使用完整分离，不改变性能挡位。
- NN输出完成会直接唤醒SDK，Qt通过合并通知及时读取最新结果，最多一个待处理通知；普通UI定时器继续负责其余控件和试听时序。阶段时间与验证边界见[结果通知延迟](../../../docs/design/stems-notification-latency.md)。
- 系统输出与麦克风用录制调试，避免试听声再次进入采集。录音生成五路对齐FLOAT WAV与events.jsonl，带sourceTime/streamId/epoch，切流或切档拆段。
- 默认256柱，启动、CLI默认与恢复默认保持一致。柱数、频段、增益、峰宽和变窗响应等公共配置对四轨生效，独立于性能挡位。变窗响应默认1，保留原谱形；增加会展宽低频峰。
- 界面显示处理耗时、软件画面落后、排队和丢弃，未包含硬件与屏幕延迟。负载提示使用持续判断，单次超时不反复切提示；不自动更改用户挡位。

PCM由原生worker消费，Qt只取结果。输入有界，输出最多16个1024-frame packets，超限丢旧并计数；缓冲上限不是固定等待时间。环形队列、共享音频Ring Buffer、compact FrameExchange和重采样复用见 [缓冲性能记录](../../../docs/design/stems-buffer-performance.md)。STFT仅在PCM overlap逐字节一致时复用，边界重算，保留DML disable_graph_fusion=1。

只有整个历史精确为零才跳NN，静音保留预热session，停用分轨释放session。缺模型或加载失败不会阻止普通混音频谱。

## 部署与命令行

原生SDK不依赖Qt，入口为 [StemAnalyzer](../../../docs/design/stems-api.md)。目录包含三个性能图、external weights、许可与runtime；旧研究图可能仍在历史bundle中，但不再提供旧质量入口。

```text
bin/AlgorithmConsole.exe
bin/stems/scnet-0.4875-fp16.onnx
bin/stems/scnet-0.975-fp16.onnx
bin/stems/scnet-1.95-fp16.onnx
bin/stems/scnet-fp16.weights.bin
bin/stems/runtime/onnxruntime.dll
bin/stems/runtime/DirectML.dll
```

```powershell
cmake --preset windows-msvc-release `
  -DSPECTRUM_STEM_MODEL_DIR=./build/overnight-stems/scnet-export/bundle-one-second-native `
  -DSPECTRUM_STEM_RUNTIME_DIR=./build/overnight-stems/native-export/runtime
cmake --build --preset windows-msvc-release --parallel 4
& .\AlgorithmConsole.exe --stems --stem-performance latency --bands 160
& .\AlgorithmConsole.exe --stems --stem-performance balanced
& .\AlgorithmConsole.exe --stems --stem-performance quality
```

包内三个启动入口为 Start-LowLatency.cmd / Start-Balanced.cmd / Start-Quality.cmd。其他调试参数包括 --stem-models、--stem-runtime、--stem-provider directml|cuda|cpu、--stem-device、--stem-log、--record-stems。旧 --stem-model/--stem-hops/--stem-latency/--stem-visual-hops 已移除。

SCNet代码与作者权重已获MIT确认，保留许可证据与provenance；HT-Demucs权重仅本机研究，不放入用户候选包。模型external weights必须与图一起部署。研究原始数据见 [验证与迭代记录](../../../docs/research/native-stems-overnight.md)，慢mask仅 [留档](../../../docs/design/fast-stem-visualization.md)。本机RTX5090D/9950X的短测不代表中低端设备保证。
