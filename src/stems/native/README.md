# Native 四轨分离实验后端

此目录提供 Qt worker 可调用的 HT-Demucs 与 SCNet C++17 后端。应用运行时只加载 ONNX 模型、ONNX Runtime 和所选 GPU provider 的 DLL；Python 与 PyTorch 只用于开发阶段导出、数值对照，不属于发布运行时。

## HT-Demucs 模型边界

`tools/export_demucs_core.py` 将 STFT/iSTFT 移到模型图外，避免把 FFT 改写为大型 dense DFT convolution。该切分参考 [sevagh/demucs.onnx](https://github.com/sevagh/demucs.onnx/tree/81fa192e6fcc88e35e887f6e6ccce91227f4e6f5)，神经网络仍使用官方 HT-Demucs 权重。

44.1 kHz、3.9 秒固定 context 对应以下 float32 张量。其他 context 必须单独导出，不能在运行时直接改变 ONNX shape。

| 名称 | Shape | 含义 |
| --- | --- | --- |
| `waveform` | `[1, 2, 171990]` | planar stereo PCM |
| `spectrum` | `[1, 4, 2048, 168]` | stereo real/imag，移除 Nyquist bin |
| `frequency` | `[1, 4, 4, 2048, 168]` | 四轨频域预测 |
| `time` | `[1, 4, 2, 171990]` | 四轨时域预测 |

轨道顺序固定为 `drums, bass, other, vocals`。后端通过 FFTW 重建频域分支并与时域分支相加，保持 Demucs 的 reflect padding、periodic Hann、normalized FFT 及 overlap-add 规则。

## SCNet 模型边界

`NativeScnet` 接受官方 SCNet standard 导出的单频域图，输入 `mix_spec=[1,4,2049,T]`，输出 `stems_spec=[1,4,4,2049,T]`。它使用含 Nyquist bin 的 rectangular FFT，与 HT-Demucs 的 Hann 路径分别实现。

| Context | PCM frames | 右侧 zero padding | STFT frames |
| --- | ---: | ---: | ---: |
| 1.95 秒 | 85995 | 1045 | 86 |
| 3.9 秒 | 171990 | 1066 | 170 |

前处理在 zero padding 后执行 centered reflect STFT，使用 4096 点 FFT、1024 hop 与 ortho scaling；再对完整 spectrum 计算 unbiased std，输入归一化分母为 `std + 1e-5`。输出仅乘 `std` 并加 `mean`，随后 centered rectangular iSTFT 并移除右侧 padding。backend 从 ONNX custom metadata 读取精确 context 及这些约束，避免由频域 shape 或文件名猜测 PCM 长度。

SCNet 导出与数值验证脚本位于 `docs/research/experiments/export-scnet-core.py`。其权重 MIT 许可有[作者明确确认](https://github.com/starrytong/SCNet/issues/35#issuecomment-4999873539)，应与 HT-Demucs 权重说明分别记录。

## 构建与分发

上层 CMake 加入此目录后可链接 `spectrum_native_demucs`。默认从 NuGet 获取固定版本 ONNX Runtime DirectML 1.24.4 与 DirectML 1.15.4，校验 SHA256，只提取 Windows x64 headers、运行时 DLL 和许可证。`SPECTRUM_STEM_DEPENDENCY_DIR` 可指定复用缓存。

手工提供依赖时设置 `SPECTRUM_ORT_INCLUDE_DIR`，或通过 `SPECTRUM_ORT_ROOT` 指向含 `include/` 或 `build/native/include/` 的包。自动获取完成后，`SPECTRUM_ORT_RUNTIME_DIR` 指向应随应用复制的运行时目录；其中的 `licenses/` 也需要保留。CUDA 包可作为独立运行时目录提供，且必须匹配其 CUDA/cuDNN major version，不能混用不同版本 DLL。

应用通过 `LoadLibraryEx` 与 `ORT_API_MANUAL_INIT` 延迟加载运行时。普通 Qt 启动不需要预先安装 Python 或导入 ORT。ORT C++ API 指针在进程内共享，因此切换到另一套 runtime DLL 目录需要重启应用；同一套 runtime 内可重新创建不同 provider 的 session。

DirectML 默认设置 `ep.dml.disable_graph_fusion=1`。本次在 ORT 1.24.4 与 RTX 5090 D 上观察到 DML graph fusion 导致频域 encoder 输出严重偏离；关闭该项后，native waveform 与原 PyTorch 数值对照恢复正常。这与关闭普通 ORT graph optimizations 是不同开关，后者单独关闭未解决问题。

## 调用

上层使用 `NativeSeparator` 统一调用，由 ONNX metadata 与输入契约选择 `NativeDemucs` 或 `NativeScnet`。两者共用 `OrtRuntimeSession` loader，同一进程切换模型不重复加载另一套 runtime DLL；每个 backend 都保留各自的 FFT 数学。

在单一 worker thread 调用 `load()`、`separate()` 或 `separateRange()`；这些操作不适合音频回调线程。输入为完整 `[2,N]` planar context。`separateRange()` 仅重建 `[first, first+count)`，输出排列为 `[4,2,count]`，可减少频谱可视化只消费末端数据时的 inverse FFT 开销。

`lastTimings()` 分别报告输入准备/STFT、同步 ORT Run、iSTFT/输出检查耗时。实时调度、resampling、队列淘汰和音频时钟由上层 controller 负责，后端本身不把固定 context 模型变成 causal streaming 模型。

`OrtRuntimeSession` 对首次 DLL 初始化加锁，进程内始终保留同一 API table；独立 session 可以由各自 worker 使用。单个 separator 的 `load()` 和推理调用需要同一 owner thread，不能同时修改其 buffers。FFTW plan 创建与销毁和主引擎共用 `fftPlanningMutex()`，执行阶段使用每个 backend 的私有 plan 与 scratch buffers。

新模型先完整加载与核验，再替换当前 backend；加载失败保留原 backend。DLL 首次加载失败会释放临时句柄，成功后保留至进程退出，避免 ORT C++ 全局 API 指针悬空。同步推理尚不提供中途取消，停止 worker 时需要等待当前调用结束。

## 开发验证

导出脚本支持从已缓存的官方 `.th` checkpoint 加载，避免重新下载。

```powershell
python tools/export_demucs_core.py --output models/htdemucs-3.9.onnx --cache torch-cache --checkpoint torch-cache/hub/checkpoints/955717e8-8726e21a.th --seconds 3.9
```

脚本生成 `.json` manifest 与 `.parity.npz`，核验原模型、切分模型和 CPU ONNX 重建结果。启用 `SPECTRUM_BUILD_STEM_PROBE` 可构建 `spectrum_native_demucs_probe`，读取一个 planar float32 PCM context，对 native FFT 与 runtime 路径做独立验证。该工具的 `--provider` 支持 `cpu/dml/cuda`，`--first/--count` 选择重建区间，`--period-ms` 控制 paced 调用。数值正确性、单次延迟与长期资源占用需要分别验证。

多个 context 可用 `tools/bundle_demucs_models.py` 合并为共享 external-data 权重包：

```powershell
python tools/bundle_demucs_models.py --model models/htdemucs-3.9.onnx --model models/htdemucs-1.95.onnx --model models/htdemucs-0.975.onnx --output bundle --verify
```

该工具保留独立 ONNX graph，将相同 initializer 按 SHA256 去重，生成 `htdemucs.weights.bin`、manifest、源码许可证与 `WEIGHTS-NOTICE.md`。此 HT-Demucs 包用于本机研究；源码 MIT 不代表 HT4 权重授权已明确，依据见 [权重说明](licenses/DEMUCS-WEIGHTS-NOTICE.md)。移动本地研究包时，graph 和该 blob 必须位于同一目录；只复制某一个小 `.onnx` 文件会缺失权重。原始单文件模型不受影响。

同一工具也支持 SCNet，按其 metadata 识别模型，并保留来源 manifest 中明确的 MIT 权重许可证据。SCNet 的两个 context 可共用 `scnet.weights.bin`，随包保留 SCNet MIT 原文、OWNER 确认及转换代码 notice。

FP16 派生模型包使用独立的 `scnet-fp16.weights.bin`，保留 float32 I/O 和全部 metadata；因此与 FP32 graph 放在同一部署目录时不会覆盖其权重 blob。工具沿已校验 hash 的 conversion provenance chain 追溯原始权重与许可，并用相同 CPU provider 对照源模型和共享包，而不把 FP32 的输出当作 FP16 零误差基准。

SCNet FP16 core/F32 I/O 实验由外部 FFT 与归一化继续提供 float32 数据。它能减小模型文件，但当前 DML 样本未证明稳定显著提速。CPU ORT 1.24.4 可以装载本次 FP16 图，会将许多计算通过 `InsertedPrecisionFreeCast` 转为 float32；不能据此声称 CPU 半精度算力提升。
