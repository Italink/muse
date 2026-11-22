# 原生 StemAnalyzer 按需分析接口

`<spectrum/Stems.h>` 提供可选的 `SpectrumEngine::Stems` module，C++17，不依赖 Qt。分离、重采样和分析在线程内运行，用户端不需要 Python 分析服务。

## 最小用法

```cpp
#include <spectrum/Session.h>
#include <spectrum/Stems.h>

spectrum::AudioSession session;
spectrum::StemAnalyzer stems;
spectrum::StemOptions options;
options.modelBundle = L"C:/MyApp/stems";
options.runtimeDirectory = L"C:/MyApp/stems/runtime";
options.performance = spectrum::StemPerformance::Balanced;

auto vocalLevel = stems.reader(spectrum::Stem::Vocals, spectrum::Feature::Level);
auto drumBeat = stems.reader(spectrum::Stem::Drums,
    spectrum::Feature::Level | spectrum::Feature::Beat);
auto vocalAudio = stems.audioReader(spectrum::Stem::Vocals);

const auto accepted = stems.start(session.pcmReader(), options);
if (!accepted) throw std::runtime_error(accepted.error().message);
const auto source = session.start(spectrum::Source::systemOutput());
if (!source) throw std::runtime_error(source.error().message);

const auto& frame = vocalLevel.read();
if (frame.featureState(spectrum::Feature::Level) == spectrum::FeatureState::Ready) {
    const auto dbfs = frame.level.rmsDbfs;
}
spectrum::StemAudioBlock audio;
while (vocalAudio.read(audio)) {
    consumeStereoPcm(audio.samples.data(), audio.Frames, audio.clock);
}
```

consumeStereoPcm 由调用方提供。start 异步准备模型，返回成功后仍需检查 status().ready/failure 和各特征 readiness。AudioSession 保留自己的混音分析路径。

## 性能配置与热切换

唯一性能配置为 `StemPerformance::LowLatency / Balanced / Quality`，分别显示约 0.5 / 1 / 2 s 历史，默认 Balanced。完整参数表见 [三个统一性能挡位](stem-performance-presets.md)。旧 StemQuality/StemProfile/StemMode 及独立模型路径、CPU 线程、附加上下文和慢 mask 参数已移除。

```cpp
spectrum::StemPatch patch;
patch.performance = spectrum::StemPerformance::LowLatency;
const auto revision = stems.configureSeparation(patch);

spectrum::ConfigPatch analysis;
analysis.spectrum.bandCount = 160;
const auto analysisRevision = stems.configureAnalysis(analysis);
const auto vocalRevision = stems.configureAnalysis(analysis, spectrum::Stem::Vocals);
```

StemOptions/StemPatch 另有部署相关的 modelBundle/runtimeDirectory/backend/gpuDevice。后端为 Cpu / DirectML / Cuda，默认 DirectML。模型目录包含三个对应 FP16 图、external weights 与许可；CPU 线程自动选择，最多四个。保留 ep.dml.disable_graph_fusion=1。

配置在锁内完整校验后提交，返回 ConfigRevision；无效值不会部分应用，相同值不增加 revision。StemStatus.targetRevision/appliedRevision 属于分离配置，applied 不表示预热完成；切档重新准备模型并报告中断，已有 reader 保留。performance/modelPath/contextFrames/hops/inputQueueLimitMs 提供已接收配置及实际参数。ORT DLL 的进程内切换受已加载 runtime 限制。

configureAnalysis 使用全局单调 revision，指定声部的 frame.config.revision 可对应返回值。分析参数独立于性能挡位。

## 声部与特征

需要事件驱动消费时，可以用 `waitForUpdate(sequence, timeout)` 等待SDK输出、状态或配置变化；每个观察者持有自己的 `std::uint64_t` cursor。`interruptUpdateWait()` 只唤醒观察者，不停止分离。通知后仍读取status与Feature readiness，timeout返回false；负timeout抛invalid_argument。销毁模块前应打断等待并join所有调用方等待线程，stop会发布状态通知，但不代替调用方join。

`StemStatus.updateSequence` 跨start/stop单调；`nativeReadyAt/analysisPublishedAt` 为进程内steady_clock，`outputWaitMs` 表示Native结果就绪到SDK取出的等待。Qt使用合并通知读取最新状态。时间戳与前后实测范围见[结果通知延迟](stems-notification-latency.md)，它们不表示设备采集或屏幕扫描时间。

| Stem | 含义 |
| --- | --- |
| Drums/Bass/Other/Vocals | 估计的鼓、贝斯、其他乐器、人声 |
| Mixture | 经过相同采样率转换的输入混音 |
| Accompaniment | Drums + Bass + Other，不保证等于输入减去人声 |

Other 不表示完整伴奏。模型估计声部不等同于录音工程的原始独立音轨。

| Feature | 数据与计算 |
| --- | --- |
| Level | stereo 平均功率的 Hann RMS，dBFS，非 LUFS；单独订阅不做 FFT/Tempo |
| Spectrum | 变窗频谱、频率与柱高；单独订阅不运行节奏跟踪 |
| Energy | 显示处理前的低、中、高频能量 |
| Onset/Accent | 音头、重音强度、计数和事件 |
| Beat | 节拍、可选 BPM/phase、置信度及预测事件；不隐式向 reader 暴露 Onset |
| All | 全部特征 |

同声部需求取并集，共享一套 DSP，再按 reader 过滤字段和事件。节奏单独订阅不生成柱高，频谱和节奏同时需要时复用 FFT。音频 reader 仅请求 PCM，不隐式开启分析。模型仍联合计算四轨频域输出，单轨订阅主要省下其他轨的重建与后处理。

释放最后一个特征订阅后停止对应工作；没有分离声部需求时释放模型 session。仅 Mixture 时直接处理输入，不读取模型或 ORT DLL。录音与试听均使用完整分离，不改变性能挡位。

features.requested/ready 区分请求与已准备数据，featureState 返回 NotRequested / WarmingUp / Ready / Failed。暂停和停止清 readiness，调用方同时检查 input.state。Beat 形成 Tempo 估计才 Ready，缺少 BPM 不表示没有节奏。

## 时间、队列与生命周期

输入支持单/双声道 8–192 kHz，内部转为 44.1 kHz stereo。公开音频每块 1024 frames。音频 clock 指向块起点，分析帧指向末端，并沿用源 streamId。切流、暂停恢复、丢块和模型重建清旧结果，processingEpoch/discontinuity 标记分析段，音频 generation/epoch 标记音频段；不同段不可直接拼接。

status().tracks 的 reader 数、需求和 work 计数可检查按需计算。计数在一次 start 内累计，切订阅时比较稳定后的增量；spectrumTicks/rhythmFftTicks/tempoTicks 不表示模型内部工作。

- start/stop 串行管理生命周期，stop 同步释放，不得在硬实时回调调用。配置、创建 reader 和查询 status 可跨线程；销毁 module 前结束其他成员调用。
- 每个消费线程持有独立 move-only reader，其 read/移动/销毁由调用方串行。分析帧引用有效到该 reader 下次读取、移动或销毁。
- 每声部最多 16 个分析 reader 和 16 个音频 reader。无效 Stem/Feature 抛 invalid_argument，超过容量抛 length_error。异步故障通过 status.failure/error 和 frame.input.error 报告，音频 reader 的故障需查询 module。
- 分析 reader 读取最新状态，独立消费最多 256 条节奏事件，溢出通过 eventsDropped 报告。新 reader 不回放创建前事件。
- 每声部共享预分配 16-block Ring Buffer，音频 reader 持独立游标，按值返回 PCM。慢 reader 丢旧，droppedFrames 报自上次成功读取以来的溢出。重置清队列通过 generation 表示。稳态发布不逐块分配，但使用短 mutex，不是硬实时播放回调。
- reader 可早于 start 创建并跨 stop/start 存活。stop 清旧音频并发布 Stopped。销毁 module 后分析 reader 报 Closed，音频 reader.closed 为 true；永久关闭的输入需重新 start。
- 一个 AudioSession 只允许一个活跃 PcmReader，所有权交给 StemAnalyzer，PCM 事件唤醒独立于 Qt timer。无需求时仍排空输入，恢复需求从新鲜音频开始。

## 构建与安装

```powershell
cmake -S . -B build/stems-sdk -G Ninja -DCMAKE_BUILD_TYPE=Release `
  -DSPECTRUM_BUILD_DEMOS=OFF -DSPECTRUM_BUILD_STEMS=ON -DBUILD_TESTING=OFF
cmake --build build/stems-sdk --parallel 4
cmake --install build/stems-sdk --prefix build/stems-install
```

```cmake
find_package(SpectrumEngine CONFIG REQUIRED COMPONENTS Stems)
target_link_libraries(MyApp PRIVATE SpectrumEngine::Stems)
```

单独构建 Stems 不查找 Qt，公共安装头和 consumer 不需要 ORT headers。首次可自动获取固定版本 NuGet headers，也可指定 SPECTRUM_ORT_INCLUDE_DIR。部署模型和 DLL 使用 SPECTRUM_STEM_MODEL_DIR / SPECTRUM_STEM_RUNTIME_DIR，须包含 external weights 与许可。

独立示例位于 tests/sdk-stems-consumer，安装后位于 share/doc/spectrumengine/examples/stems-consumer；真实运行依次传入模型目录、runtime 目录和音频文件。缓冲与数值一致性见 [缓冲性能](stems-buffer-performance.md)。历史测试数据不代表新三档的跨设备性能保证。
