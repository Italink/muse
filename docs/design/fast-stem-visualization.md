# 轻量声部可视化（实验）

本页记录历史实验。当前 Qt 和 SDK 使用[三个性能挡位](stem-performance-presets.md)，各挡位都进行完整分离。旧慢 mask 实现和诊断参数 `--visual-update-hops` 已移除，历史实现可在[迁移前的源码](https://github.com/Italink/muse/tree/34f108f0e70aae9a09e82a3da04addaf37b7927e/src/stems)查看。下文的 API 和启动入口对应实验版本。

2026-11-23。默认继续使用完整分离；新增的 `FastVisualization` 用声部分辨精度换取更低的持续计算量。它适合分别驱动人声、鼓、贝斯等画面，不能视为原有分离结果的等价缓存。

## 后续选择：优先低延迟

用户明确不能接受约 200 ms 的声部归属滞后后，慢 mask 路线改为留档实验，不再作为低延迟推荐。虽然快路径处理了当前声音，旧 mask 仍可能把新声音分到旧声部；只报告约 23 ms 的软件输出 lag 会遗漏这个问题。

低延迟入口改用已部署的 `scnet-0.4875-fp16.onnx`，保留完整分离并直接按每批输入更新 NN，不等待慢 mask。无新增模型、权重或后台服务，默认模型选择仍保留原行为。

- `Start-Reactive-LowLatency.cmd`：0.4875 s / K1 / margin 0 / `SeparatedAudio`，每约 23.22 ms 直接估计声部。
- `Start-Reactive-Efficient.cmd`：相同模型 / K2，每约 46.44 ms 推进，减少持续负载。

本机同一曲段的后续短测如下，每项约 8 s；GPU 仍为自有进程最忙 Engine 的格式化利用率中位数，不是整机 GPU。三个配置有效 GPU 采样分别仅 3 / 6 / 6 个，不能据此承诺稳定百分比。

| 指标 | 1 s 完整 K2 | 0.49 s 完整 K1 | 0.49 s 完整 K2 |
| --- | ---: | ---: | ---: |
| NN 调用次数 | 171 | 344 | 172 |
| 单次处理 p50 / p95 | 19.22 / 23.75 ms | 14.15 / 15.99 ms | 14.82 / 18.63 ms |
| 软件输出 lag p50 / p95 | 29.02 / 46.44 ms | 11.61 / 17.41 ms | 23.22 / 40.63 ms |
| 自有进程最忙 GPU Engine 中位数 | 17% | 27% | 15% |
| CPU 单逻辑核心百分比 | 40.81% | 59.55% | 31.83% |
| Dedicated VRAM，采样均值 | 313.88 MiB | 265.26 MiB | 266.85 MiB |
| input drop / output drop / gap | 0 / 0 / 0 | 0 / 0 / 0 | 0 / 0 / 0 |

K1 优先响应，持续 CPU/GPU 开销高于 1 s K2；K2 才是更省负载的折中。这里的 lag 不包含模型活动误判、分析窗响应、音频硬件与屏幕延迟，不能称端到端 12 ms。历史长度 0.49 s 也不是固定等待 0.49 s。

另一次 8 s K1 运行录制 6 s，按相同方法与 1 s K2 估计对齐，RMS dB envelope correlation 为 Drums 0.813 / Bass 0.749 / Other 0.730 / Vocals 0.889；仍不是 Ground Truth，Drums 中位电平高约 3.15 dB。短模型精度会变化，尚无多曲目和低端机器验收。0.24375 s 图也作了本机短测，但相对 0.4875 s 仅约 1 ms 的处理改善且声部活动偏差更大，因此未新增到包。

新增证据为 `build/semantic-visualization/direct-gpu-comparison.json`、`controls-direct-half-k1.json`、`controls-direct-quarter-k1.json`，以及 `Direct{FullK2,HalfK1,HalfK2}-gpu-final/`。下方保留慢 mask 路线原始记录。

## 数据路径

完整模式按资源挡位每 1 / 2 / 4 / 8 个 1024-sample hop 运行一次 NN，重建连续声部 PCM，再按订阅做分析。轻量模式拆成两个不同速率的 worker：

- NN worker 每 4 / 8 / 16 个 1024-sample hop 更新 stereo spectral masks，实际约 10.77 / 5.38 / 2.69 Hz。使用原 SCNet 模型及历史长度，从末端四个有效 STFT frame 的声部能量构造归一化 Wiener power ratios，跳过完整音频 iSTFT。
- CPU DSP worker 以 FFT 1024 / hop 256 处理新输入，使用最新 masks 分配各声部；44.1 kHz 下每约 5.80 ms 推进一次。mask 变化按 hop 平滑，只重建请求的声部，再复用现有按需 Feature 分析。

DSP 的 analysis/synthesis window 为 Hann，采用 overlap-add；四声部 PCM 之和可重建延迟后的输入。左右声道分别计算。固定 DSP 延迟为 768 samples，约 17.41 ms。首次 mask 尚未完成时不发布非静音的近似声部，因此首个结果不保证从输入 time 0 开始。

NN worker 只有一个 pending job，新请求覆盖尚未开始的过时请求。流重置使用 epoch 拒绝旧结果，并清空 DSP history、mask 与 overlap。输入仍按既有时间上限保留，输出最多 16 packets；轻量 packet 为 256 frames，完整 packet 为 1024 frames。缓冲上限不是固定增加的等待时间。

## SDK 与 Qt

```cpp
spectrum::StemOptions options;
options.mode = spectrum::StemMode::FastVisualization;
options.semanticUpdateHops = 8;
auto vocals = stems.reader(spectrum::Stem::Vocals, spectrum::Feature::Spectrum);
```

`StemPatch` 支持相同字段。间隔仅接受 `4 / 8 / 16`；当前轻量模式要求 SCNet。`SeparatedAudio` 是默认值；完整模式继续使用 `profile/extraContextHops`。

轻量分析帧的 `AnalysisFrame.approximate=true`。`StemStatus` 提供 `requestedMode/effectiveMode/audioFallback/outputFrames/semanticUpdateHops/maskAgeMs/routingMs`，区分用户选择、实际执行方式和结果精度。

任何 `audioReader()` 订阅（包括 Mixture）都会临时要求完整模式。公开 `StemAudioBlock` 始终为 1024 frames 的完整分离音频；不会把轻量近似 PCM 作为独立音轨交给录音或试听。释放全部音频 reader 后恢复所选轻量档。模式切换会重新准备 controller、清空旧结果并改变 generation；期间输出短暂中断，不承诺无缝切换。

Qt 的“计算方式”提供完整分离及轻量约 10 / 5 / 3 Hz，轻量带实验标记。轻量运行时资源挡位和附加上下文不参与快路径调度；录音、文件单轨试听时自动恢复完整模式。命令行使用 `--stem-visual-hops 0|4|8|16`，`0` 为完整。

包内 `Start-FastVisual-10Hz.cmd` 与 `Start-FastVisual-5Hz.cmd` 仅用于慢 mask 路线实验对照。`Start-1s-LowLatency.cmd` 保留原 1 s 完整分离；跟手需求优先使用上方 Reactive 入口。

## 延迟与识别新鲜度

软件输出 lag 是已收到的输入时间与声部输出末端的差，反映快路径何时交付当前声音。`maskAgeMs` 是声部分配信息的年龄，还包含模型观察窗中心的滞后。它们不能互相替代。

既有声部活动可以快速起落，但新乐器或人声出现后，仍需等待下一次 NN 更新才能重新分配频率能量。在 5 Hz 档，画面可能已使用新输入，而声部身份仍沿用约 200 ms 前的信息。不能据 23 ms 的输出 lag 声称声部识别延迟只有 23 ms。降低 NN 更新频率也不降低已有模型的显存占用。

## 短测证据

硬件为 RTX 5090 D / Ryzen 9950X，DirectML、SCNet 0.975 s FP16、同一 pipa 曲段；每档约 8 s。完整模式为 K2 / margin 0。加载与预热不计入资源区间。GPU 数据只跟踪测试进程，为其最忙 GPU Engine 的利用率，不是整机 GPU 利用率；每档仅 6 个有效 GPU 采样。

| 指标 | 完整 K2 | 轻量约 5 Hz |
| --- | ---: | ---: |
| 实际 NN 调用次数 | 171 | 43 |
| CPU，单逻辑核心百分比 | 44.50% | 11.71% |
| 自有进程最忙 GPU Engine 中位数 | 17% | 5% |
| 软件输出 lag p50 / p95 | 34.83 / 58.05 ms | 23.22 / 34.83 ms |
| Dedicated VRAM | 310.43 MiB | 309.59 MiB |
| input drop / output drop / gap | 0 / 0 / 0 | 0 / 0 / 0 |

独立首轮的 10 Hz 档为 86 次 NN 调用、CPU 22.44% 单核心，lag p50/p95 同为 23.22/34.83 ms；没有为 10 Hz 单独采集 GPU 计数。结果不能当成中低端机器的占用保证。

以完整 SCNet 估计为参照（不是 Ground Truth），按 source time 对齐 6 s PCM，用 Hann 2048 / hop 256 的 RMS dB envelope 比较：

| Envelope Pearson correlation | Drums | Bass | Other | Vocals |
| --- | ---: | ---: | ---: | ---: |
| 轻量约 5 Hz | 0.462 | 0.427 | 0.164 | 0.683 |
| 轻量约 10 Hz | 0.424 | 0.657 | 0.359 | 0.784 |

声部活动存在明显偏差，尤其 Other；提高频率不保证每个声部都单调改善。这是实验模式保留独立开关的原因。该指标不衡量 Onset/Beat 准确率，尚无多曲目或真实低端设备验收。

mask DSP 验证覆盖四轨和重建误差小于 `1e-6`、mixture 对齐、反相 stereo、mask 切换、reset 清旧样本与参数拒绝。常规 CTest 17/17 通过，41.86 s。真实 DirectML SDK 检查轻量标记、音频 fallback、释放后恢复、暂停及最后退订；Qt offscreen 检查柱数、需求切换、布局、五轨录音、恢复轻量、暂停和重启，另有 4 s latest/continuous 检查。

录音测试等待实际写满 1 s 音频，不再以点击后固定 1.3 s 作为成功信号；模型重载可能超过原等待区间。

原始证据位于 ignored 的 `build/semantic-visualization/`：`gpu-comparison.json`、`controls-comparison.json`、`controls-fast10-first.json`、`qt-record-signal/`、`qt-full-final/`、`sdk-install/` 与 `sdk-consumer/`。Python 仅用于开发阶段的离线数值比较，用户端处理不需要 Python 服务。
