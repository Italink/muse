# 原生 StemAnalyzer 按需分析接口

`<spectrum/Stems.h>` 提供可选的 `SpectrumEngine::Stems` module，使用 C++17，不依赖 Qt。分离、重采样和分析在库内线程运行，Qt 仅订阅结果；用户端不运行 Python 分析服务。

## 最小用法

```cpp
#include <spectrum/Session.h>
#include <spectrum/Stems.h>

spectrum::AudioSession session;
spectrum::StemAnalyzer stems;
spectrum::StemOptions options;
options.modelBundle = L"C:/MyApp/stems";
options.runtimeDirectory = L"C:/MyApp/stems/runtime";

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

示例中的 `consumeStereoPcm` 由调用方提供。`start()` 接受输入后异步准备模型；返回成功不代表模型已可用，需检查 `status().ready`、`status().failure` 与各特征的 readiness。`AudioSession` 仍保留自己的混音分析路径，订阅分轨不会关闭它。

## 声部与特征

| Stem | 含义 |
| --- | --- |
| `Drums` / `Bass` / `Other` / `Vocals` | 模型估计的鼓、贝斯、其他乐器、人声 |
| `Mixture` | 输入混音，经同样的采样率转换 |
| `Accompaniment` | `Drums + Bass + Other` 的派生伴奏；不保证等于输入减去人声 |

`Other` 只表示鼓、贝斯、人声之外的估计声部，不代表完整伴奏。

| Feature | 数据与计算 |
| --- | --- |
| `Level` | stereo 平均功率的 Hann 窗 RMS，单位 dBFS；不是 LUFS。单独订阅时不做 FFT 或 Tempo |
| `Spectrum` | 原有变窗频谱、频率和柱高；单独订阅时不运行节奏跟踪 |
| `Energy` | 显示处理前的低、中、高频能量 |
| `Onset` / `Accent` | 音头、重音强度、计数和事件 |
| `Beat` | 节拍跟踪、可选 BPM / phase、置信度和预测事件；不会自动向 reader 暴露 Onset |
| `All` | 全部特征；按需调用时建议显式指定需要的组合 |

同声部所有 reader 的需求取并集，只运行一套后处理，再对每个 reader 过滤字段与事件。节奏单独订阅只运行所需 rhythm FFT / tracker，不生成柱高；频谱与节奏同时订阅时复用频谱路径中的 FFT。多订阅不重复同声部 DSP。释放最后一个特征订阅后停止相关工作；不再需要分离声部时释放模型 session。只有 `Mixture` 订阅时直接处理输入，不读取模型或 ORT DLL。

声部分离模型仍联合计算四轨频域输出。只订阅人声能跳过其余轨的时域重建与分析，不能保证 NN 计算量或 GPU 占用降到四分之一。音频订阅仅申请所需 PCM，不隐式开启频谱、RMS 或节拍分析。

`AnalysisFrame.features.requested/ready` 分别表示此 reader 的请求与已准备数据。`featureState()` 返回 `NotRequested / WarmingUp / Ready / Failed`；未订阅与实际静音必须分开处理。暂停、停止或关闭时 readiness 清除，调用方同时检查 `input.state`；`WarmingUp` 本身不保证输入正在运行。Beat 只有形成 Tempo 估计才 Ready，不能把缺少 BPM 当作音频没有节奏。

## 配置、时间与资源

```cpp
spectrum::StemPatch separation;
separation.profile = spectrum::StemProfile::Fast;
const auto separationRevision = stems.configureSeparation(separation);

spectrum::ConfigPatch analysis;
analysis.spectrum.bandCount = 160;
const auto analysisRevision = stems.configureAnalysis(analysis);
const auto vocalRevision = stems.configureAnalysis(analysis, spectrum::Stem::Vocals);
```

配置先完整校验再提交；并发 patch 在锁内基于最新目标合并，返回 `ConfigRevision`。`StemStatus.targetRevision/appliedRevision` 属于分离配置，applied 表示调度已接收该配置，不代表新模型预热完成；以 ready/failure 判断可用性。分析配置在下一段音频处理时生效，`frame.config.revision` 给出该声部实际使用的 revision。不同声部可拥有不同配置，省略 Stem 时应用于全部六种声部；未订阅声部保存配置，订阅后再准备分析器。停止保留分析目标，重新 `start()` 使用传入的分离选项。

默认 `DirectML / Realtime / LowLatency`，对应 SCNet 0.975 s FP16、K2、附加上下文 0。历史 context 是每次推理的已收到输入范围，不是额外等候 0.975 s。`profile` 选择每批 K=1/2/4/8 hops，分别约 23/46/93/186 ms；实际响应还包含采集、重采样、推理和呈现。`extraContextHops` 为 0–7，增加相应等待。小批次更频繁调用模型，未必更省 GPU。

`quality` 在没有显式 `modelPath` 时从 `modelBundle` 选择部署图：

| StemQuality | 模型文件 |
| --- | --- |
| `Realtime` | `scnet-0.975-fp16.onnx` |
| `Balanced` | `scnet-1.95-fp16.onnx` |
| `High` | `scnet-3.9-fp16.onnx` |
| `UltraLight` | `scnet-0.4875-fp16.onnx` |
| `CpuRealtime` | `scnet-0.4875-int8-lstm-linear.onnx` |
| `CpuBalanced` | `scnet-0.975-int8-lstm-linear.onnx` |

显式 `modelPath` 优先；patch 切换 quality 时会清除旧显式路径，除非同一次 patch 又指定路径。CPU INT8 质量要求 CPU backend；SDK 不自动改变调用方 profile。`cpuThreads=0` 自动使用最多四个可用逻辑处理器。质量/后端可热切换，涉及模型变化时会释放旧 session、异步重新加载并报告中断；ORT DLL 目录的进程内切换仍受 native runtime 限制，不能用它热替换已加载的另一套 ORT。源码中的 `ep.dml.disable_graph_fusion=1` 保持启用。

输出固定为 44.1 kHz stereo，每块 1024 frames。`clock` 沿用源 `streamId` 并将位置换算到输出采样率；音频块指向起始时间，分析帧指向末端时间。源切换、暂停恢复、丢块、模型重建或需求变化可能导致分析器重置，`processingEpoch/discontinuity` 标出分析连续性，音频的 `generation/epoch` 标出对应处理段。不能只按数组长度将不同 generation 的轨道拼接。连续状态计数属于当前分析段；跨段累计需由调用方处理。

`status().tracks` 暴露每声部的 reader 数、需求位掩码与真实 `work` 计数。计数在一次 start 内累计，切换订阅不会归零，检查省算效果要比较切换稳定后的增量；`spectrumTicks/rhythmFftTicks/tempoTicks` 分别表示实际执行的相应工作，不代表模型内部 FFT 或 NN 工作。

## 线程与生命周期

- `start/stop` 串行管理 worker，`stop()` 同步等待释放；不得从音频硬实时回调调用。控制、创建 reader 和查询 status 可跨线程使用，销毁 module 前需结束其他成员调用。
- 每个消费线程持有自己的 move-only reader，同一 reader 的 `read/移动/销毁` 由调用方串行。分析帧引用有效到该 reader 下一次读取、移动或销毁。
- 每声部最多 16 个分析 reader，另外最多 16 个音频 reader。无效 Stem、空/无效 Feature 组合抛 `invalid_argument`，超过容量抛 `length_error`。配置错误通过 `Result` 返回；异步模型错误进入 `StemStatus.failure/error` 和分析帧 `input.error`。
- 分析 reader 只取最新状态；独立消费最多 256 条有界节奏事件，溢出通过 `eventsDropped` 报告。新 reader 不回放创建前事件。
- 每个音频 reader 最多保留 16 blocks，慢读者丢弃最旧块，下一次成功 `read()` 的 `droppedFrames` 报告自上次成功读取以来的队列溢出。重置清队列通过 generation 表示。音频块按值返回，多个 reader 的内部样本块共享。该路径有短 mutex 与分配，不是硬实时播放回调；播放应使用自己的缓冲适配。
- reader 可早于 start 创建，可跨 stop/start 存活。stop 清空旧音频并发布 Stopped；源永久关闭后不自动换源，需要再次 start。销毁 StemAnalyzer 后存活的分析 reader 报 Closed、音频 reader `closed()` 为 true。音频 reader 没有单独 error 通道，需查询 module status。
- 一个 AudioSession 同时只允许一个活跃 `PcmReader`，所有权交给 StemAnalyzer。PCM 事件唤醒独立于 Qt timer；状态、切流和控制变更可以打断等待。当前不新增公共自定义 PCM source。
- 库有界消费输入与输出，处理跟不上时显式丢弃旧音频并增加计数，不无限累积延迟。无订阅时仍排空输入，恢复订阅从新鲜输入开始。

## 构建与安装消费

```powershell
cmake -S . -B build/stems-sdk -G Ninja -DCMAKE_BUILD_TYPE=Release `
  -DSPECTRUM_BUILD_DEMOS=OFF -DSPECTRUM_BUILD_STEMS=ON -DBUILD_TESTING=OFF
cmake --build build/stems-sdk --parallel 6
cmake --install build/stems-sdk --prefix build/stems-install
```

仅构建 Stems 不查找 Qt；默认获取固定版本 ORT headers，也可设置 `SPECTRUM_STEM_FETCH_RUNTIME=OFF` 与 `SPECTRUM_ORT_INCLUDE_DIR`。公共头和安装 consumer 不需要 ORT headers。`SPECTRUM_STEM_MODEL_DIR/SPECTRUM_STEM_RUNTIME_DIR` 可选配置安装的模型与 DLL，模型 external weights 与许可必须一起部署。

```cmake
find_package(SpectrumEngine CONFIG REQUIRED COMPONENTS Stems)
target_link_libraries(MyApp PRIVATE SpectrumEngine::Stems)
```

不启用 Stems 的 core 构建保留原有依赖；缺少 Stems 的 SDK 在请求该 component 时明确失败。独立示例在 `tests/sdk-stems-consumer/`，安装后位于 `share/doc/spectrumengine/examples/stems-consumer/`。native 实现位于 `src/stems/`，Qt 适配位于 `demo/qtdemo/stems/`。

## 本轮验证边界

短时检查覆盖无模型 Mixture、按特征省算、共享 reader 与过滤、音频队列溢出、事件与音频跨重启、失败恢复，以及真实 DirectML 人声/鼓/派生伴奏。Qt offscreen 检查比较“仅人声＋仅电平”切换前后的工作计数，并检查恢复全部声部频谱、柱数、暂停、录音和重启。此次接口改造不重写此前 GPU 对照数据，不据此承诺中低端机器上的具体占用或延迟。

2026-11-16 本机结果：常规 CTest 14/14 通过，44.03 s；Qt 综合检查与额外 4.04 s K2 最新帧检查通过，输入、输出与传输 drop 均为 0。CPU / DirectML 分别核对 vocal-only 重建与四轨重建对应样本，误差不超过 `1e-6`，其余声部区间为零。关闭 demos 后独立构建、安装、从安装目录重新编译并运行 Stems consumer，通过真实 DirectML 特征与音频读取检查，contextFrames=42998；`dumpbin /DEPENDENTS` 没有 Qt 依赖。证据位于 ignored 的 `build/stem-demand/`。
