# Qt Native 实时四轨

“实时四轨分离”页在 Qt 进程内运行 C++ / ONNX Runtime / DirectML，估计 `vocals / drums / bass / other`，并保留对应 mixture。运行时不需要 Python、PyTorch、Triton、编译器或分析子进程。模型转换与研究脚本只用于开发。

## 使用

启用“实时四轨”后选择系统输出、麦克风或音乐文件。输入限单/双声道，采样率 8–192 kHz；单声道复制为 stereo，不同采样率在 worker 内转为 44.1 kHz。未知的多声道布局会明确报告不支持。

- **方案 / 质量**只显示已部署的模型。默认“SCNet · 1 s 低延迟 FP16”实际使用 0.975 s 历史，轻量使用 1.95 s，标准使用 3.9 s；历史越短，计算越少，但分离效果可能变化。它们不要求先等待完整历史长度才开始输出。此前手动保存的模型选择继续保留；需要明确进入新默认时可使用包内 `Start-1s-LowLatency.cmd`，或手动选择 1 s 档。
- **超轻量·实验**可选 0.4875 s 历史，供无可用 GPU 时尝试 CPU。当前样本中人声/鼓活动仍可用，但贝斯强度与触发一致性明显下降，不替代默认质量，也不保证所有低端 CPU 实时。
- **1 s 低延迟 FP16**在本机 DirectML 短测中同时降低处理时间和 GPU 占用，默认配合 K2。相对 1.95 s，短历史仍可能改变贝斯活动与独轨听感；既有单曲对照不是 GT。CPU 使用该 FP16 图不保证提速，可另选 CPU INT8 实验档。
- **CPU INT8·实验**提供 0.4875 / 0.975 s 两档，自动选择 CPU，分别使用 K4 / K8；离开预设恢复此前后端和挡位。只量化 LSTM 与 learned linear MatMul，保留 FFT、Conv 与外部 I/O 的 FP32，属于 mixed INT8。使用 reduced-range 权重以规避官方指出的旧 x86 U8S8 saturation 机制；尚未在真实旧 AVX2 机器验收。
- **CPU 线程**可选自动 / 1 / 2 / 4。自动最多使用四个可用逻辑处理器；减少线程可能限制并行负载，也会增加处理时间，不能当作低端硬件模拟。
- **FP16 / FP32**表示神经网络核心精度，前后 FFT 与输出仍为 FP32。本轮 FP16 的主要收益是包体和显存，未证明稳定提速；FP32 可用于数值对照。
- **资源挡位**依次为极速 23 ms、低延迟 46 ms、平衡 93 ms、节能 186 ms，每次推理输出 1 / 2 / 4 / 8 个连续 hop，网络调用约 43.1 / 21.5 / 10.8 / 5.4 次每秒。默认 K2 / 低延迟；显示的是每批音频长度，实际响应还包括计算等开销。更节能的挡位增加音频等待。
- **优先跟手**默认开启，直接读取最新已分析分轨帧，减少旧帧排队。节奏统计与录音继续处理所有音频；独轨试听时自动改用按 timestamp 推进的画面，保持试听对齐。
- **订阅声部 / 特征**可选全部或单个声部，以及频谱、电平、节拍组合；未订阅项显示“未订阅”。仅电平不做频谱或 Tempo，录音与试听独立申请所需音频。模型主体仍联合计算四轨，单轨订阅主要省下其余轨的重建与后处理。
- **附加上下文**为 0 / 70 / 163 ms，用已收到的后续音频帮助分离，画面相应延后。它可改善块边缘与触发稳定性，需与响应速度权衡。

总等待还包括音频块、resampler、推理、排队和 UI 调度。界面显示处理时间、软件画面落后量、排队和丢弃；不包括声卡与屏幕的物理延迟。处理跟不上输入时优先降低模型质量或选择更快后端，再决定是否接受更长批次等待。只有整个历史精确为零时才跳过神经网络，不用音量阈值截断安静音乐。

负载提示按新的推理结果平滑判断：处理耗时持续超出批次预算约 1 s，或持续出现积压/丢帧时提示负载偏高，恢复健康约 1.5 s 后解除。单次越线和重复 UI 轮询不直接切换提示；启动、暂停、静音和切挡位重新判断。K1 约 23 ms 的预算较紧，持续超时可手动切 K2 约 46 ms；提示不会自动更改挡位。状态日志的 `loadWarning/averageProcessingMs/statusText` 可用于核对。

上方公共参数对全部四轨生效，包括柱数、频段、增益、电平适应、峰宽与变窗响应。Qt demo 与 SDK 的默认变窗响应均为 1，保留原谱形；此前试用的默认 8 已撤回，因为它会显著展宽低频峰，尤其在高柱数下。手动增大该值会缩短观察窗，同时牺牲低频分辨率。各轨的频谱与节奏按连续音频时间推进。高柱数同时增加四个分析器的 CPU 工作量，可先用 64–160 柱调试。

文件输入可选择单轨试听；系统输出与麦克风使用录制调试，避免试听声被重新采集。录制生成五路对齐的 FLOAT WAV 和 `events.jsonl`，带 source time / streamId / epoch；断流和重置会拆段。暂停、停用或切流后，不把旧结果继续送入画面或录音。

停用分轨会释放模型 session。精确静音时保持模型预热但不持续推理，恢复音乐可直接继续处理；显存不会因静音自动全部释放。

PCM reader 由原生 worker 独立消费，Qt 只读取分轨结果，短暂的界面停顿不会集中挤入输入队列。输入保留上限为 `max(120 ms, 2 × K × 1024 / 44100 s)`，输出最多 16 hops；超过缓冲仍会明确计数并丢弃旧数据。缓冲上限不等于固定增加同等延迟。

SCNet 复用已确认重叠的原始 STFT：只有新旧 PCM overlap 逐字节一致且按 hop 对齐时才复用中间帧，反射 / padding 边界重新计算，断流或切流校验失败时完整重算。1 s / K2 每声道通常复用 36 / 44 帧；全窗 normalization 和 NN 仍重新计算。该优化不改变频谱柱宽或变窗响应。

## 部署

Qt 使用正式 [StemAnalyzer 接口](../../../docs/design/stems-api.md)，原生实现位于 `src/stems/`。可设置 `SPECTRUM_BUILD_DEMOS=OFF / SPECTRUM_BUILD_STEMS=ON` 独立构建 SDK，安装消费者不需要 Qt 或 ORT headers。

目录结构示例：

```text
QtDemo.exe
stems/
  scnet-1.95-fp16.onnx
  scnet-3.9-fp16.onnx
  scnet-0.4875-fp16.onnx
  scnet-0.975-fp16.onnx
  scnet-0.4875-int8-lstm-linear.onnx
  scnet-0.975-int8-lstm-linear.onnx
  scnet-fp16.weights.bin
  scnet-int8.weights.bin
  manifest.json
  SCNet-LICENSE.txt
  ...许可与来源记录
  runtime/
    onnxruntime.dll
    onnxruntime_providers_shared.dll
    DirectML.dll
    licenses/
```

模型图与 external weights 必须一起复制，不能只拷贝 `.onnx`。六个图共用两个 weights blob，模型 payload 为 41,041,219 bytes，其中原四档 FP16 约 23.8 MB；DirectML 三 DLL 约 35.9 MB，另需 Qt / MSVC runtime。完整包以实际 manifest 为准。

Native SDK headers 与 runtime 使用固定版本、SHA256 校验的 NuGet 依赖；首次构建可自动获取。也可指定 `SPECTRUM_ORT_INCLUDE_DIR` / `SPECTRUM_ORT_ROOT`，使用已有 SDK。

```powershell
cmake --preset windows-msvc-release `
  -DSPECTRUM_STEM_MODEL_DIR=E:/Github/SpectrumEngine/build/overnight-stems/scnet-export/bundle-one-second-native `
  -DSPECTRUM_STEM_RUNTIME_DIR=E:/Github/SpectrumEngine/build/overnight-stems/native-export/runtime
cmake --build --preset windows-msvc-release --parallel 8
```

`SPECTRUM_STEM_MODEL_DIR` 与 `SPECTRUM_STEM_RUNTIME_DIR` 同时用于 build tree 及 `cmake --install`。客户端首次加载失败仅影响分轨，普通混音频谱仍可使用。CUDA 需要其单独的 ORT / NVIDIA 依赖包，本轮默认采用更小的 DirectML runtime。

```powershell
& .\QtDemo.exe --stems --bands 160 --stem-hops 2
& .\QtDemo.exe --stems --stem-model 'C:\Models\scnet-0.975-fp16.onnx'
```

高级调试参数有 `--stem-runtime`、`--stem-provider directml|cuda|cpu`、`--stem-device`、`--stem-log` 与 `--record-stems`。DirectML 使用 DXGI adapter index，CUDA 使用 CUDA device index。旧 `--stem-latency 23|93|186` 分别映射为附加上下文 0 / 70 / 163 ms，总延迟还取决于资源挡位。显式 `--stem-hops` 可覆盖 CPU 预设；减小批次前应检查推理能否跟上。CPU 档保持实验标记，不承诺中低端 CPU 实时。

## 权重与证据

SCNet 官方源码及作者发布的权重均已获作者明确 MIT 确认；保留 package 中的许可、作者答复快照与 DFT adapter 归属。HT-Demucs 代码的 MIT 不代表其权重获得相同授权；HT 权重及其派生图仅留作本机研究参照，不放入 SCNet 用户端候选包。

研究、实测边界与未完成项目见 [轻量方案研究](../../../docs/research/lightweight-realtime-separation.md)和[验证与迭代记录](../../../docs/research/native-stems-overnight.md)。本机是 RTX 5090 D / Ryzen 9950X，当前数据不能直接当成中低端机器的相同占用或性能承诺。
