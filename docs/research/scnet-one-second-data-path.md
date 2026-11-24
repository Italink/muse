# SCNet 约一秒 context：末端频域输出的数据路径

核查日期：2026-11-16。结论：**可做静态 tail20 输出图**，覆盖当前全部 K1/2/4/8 与 margin0/3/7；这是减少输出传输的方案，不是减少 SCNet 核心计算的方案。本次只读官方资料、本地固定 revision 与现有 native 实现，没有运行模型、应用、GPU 或桌面控制，也没有改产品代码。

## 已有证据

当前 0.975s SCNet 的 metadata 为 `N=42998`、right zero padding=1034、padded samples=44032、STFT frames=44。输入 `[1,4,2049,44]`，完整输出 `[1,4,4,2049,44]`，对外均 float32；NN core 可以是 FP16。采用 rectangular window、FFT4096、hop1024、centered reflect STFT 与 ortho scaling。具体契约见[现有 native 文档](../../engine/musestems/native/README.md)和 [NativeScnet](../../engine/musestems/native/NativeScnet.cpp)。

### tail20 的覆盖证明

使用 0-based 全局 STFT frame 编号。设 `H=1024`、`L=4096`、`T=44`，一批输出 `K*H` 个 PCM samples，额外右侧 margin 为 `m*H`。当前 Controller 读取的 PCM 半开区间为：

```text
a = N - (K + m) * H
b = N - m * H
```

centered iSTFT 的 frame `j` 对 PCM 的支持区间是 `[jH-L/2, jH+L/2)`。要重建整数 sample 区间 `[a,b)`，需要的首末 frame 为：

```text
j_min = max(0, floor((a + L/2 - L) / H) + 1)
j_max = min(T-1, floor((b + L/2 - 1) / H))
```

这与现有 `NativeScnet::Impl::separate` 的 `rangeStart/firstFrame/lastFrame` 计算一致。代入当前 N 得到下表，区间两端均包含。

| K | margin0 | margin3 | margin7 |
| ---: | --- | --- | --- |
| 1 | 39–43 | 36–40 | 32–36 |
| 2 | 38–43 | 35–40 | 31–36 |
| 4 | 36–43 | 33–40 | 29–36 |
| 8 | 32–43 | 29–40 | 25–36 |

保留尾部20帧即全局 **24–43**，包含全部区间。此 N 下尾部19帧已经足够，20帧额外保留一帧；不能把这个数字推广为任意 output range 的保证。尤其完整 `[0,N)` 重建需要更早帧，tail20 图不能继续冒充完整 context 输出。

### ONNX / DirectML 静态支持

ONNX Slice-13 可在现有 opset17 图中表达 `starts=[24]`、`ends=[44]`、`axes=[4]`、`steps=[1]`，四项均用 int64 initializer，输出固定为 `[1,4,4,2049,20]`。`ends` 是半开上界，不需要动态 `Shape/Sub` 或负索引。[ONNX Slice 规范](https://onnx.ai/onnx/operators/onnx__Slice.html#slice-13)

与本项目包匹配的 ORT 1.24.4 revision `2d924974ef147392ced8409d36bd6d2e7fcc8a74` 明确注册 Slice-10/11/13 为 DML 支持，并要求参数输入1–4是 constant CPU inputs；这表示 slicing 参数在 CPU 端固定，不表示 data Slice 在 CPU 执行。其实现只将 data 输入0绑定到 GPU，创建 `DML_OPERATOR_SLICE1`。[注册源码](https://github.com/microsoft/onnxruntime/blob/2d924974ef147392ced8409d36bd6d2e7fcc8a74/onnxruntime/core/providers/dml/DmlExecutionProvider/src/Operators/OperatorRegistration.cpp#L753-L756)、[DmlOperatorSlice 实现](https://github.com/microsoft/onnxruntime/blob/2d924974ef147392ced8409d36bd6d2e7fcc8a74/onnxruntime/core/providers/dml/DmlExecutionProvider/src/Operators/DmlOperatorSlice.cpp#L9-L34)

DirectML 的 Slice1 支持所需5维 float32 tensor；官方 ORT 文档也建议 session 创建时就确定 shape。[DirectML Slice1 tensor constraints](https://learn.microsoft.com/en-us/windows/win32/api/directml/ns-directml-dml_slice1_operator_desc#tensor-support)、[ORT DirectML performance tuning](https://onnxruntime.ai/docs/execution-providers/DirectML-ExecutionProvider.html#performance-tuning)

### 输出传输能减少多少

现有 native 代码用 `Ort::MemoryInfo::CreateCpu` 包装完整输出 buffer。ORT 官方说明：未在设备上预分配的输出会按 CPU 请求处理，在 `Run()` 的末尾从设备复制到 CPU。[ORT I/O Binding](https://onnxruntime.ai/docs/performance/tune-performance/iobinding.html)

| 每次调用的 float32 输出 | Bytes |
| --- | ---: |
| 全44帧 | 5,769,984 |
| tail20 | 2,622,720 |
| 减少 | 3,147,264（54.55%） |

这是**请求输出 payload 的算术变化**。若 Slice 被分配给 DML，且模型只暴露 tail 输出，才有望避免完整张量的 GPU→CPU 复制。不能在 native 收到全量输出后再切片，也不能同时保留完整输出作为另一个 graph output；这两种做法仍会请求完整数据。若 Slice 回落 CPU，完整中间 tensor 仍可能先跨设备，传输收益不能保证。ORT 的 EP 分配以实际 `GetCapability` 结果为准，算子“支持”不能替代放置检查。[ORT execution providers](https://onnxruntime.ai/docs/execution-providers/)

## 不应简单缓存神经核心历史的依据

官方 SCNet 的 DualPathRNN 默认双向 LSTM，并分别沿 frequency、time 维执行。新的右端数据可改变旧位置的 backward hidden states；滑窗移除左端也改变原先从零状态开始的有限窗口计算。因此把上一窗的整段 hidden state 直接作为下一窗缓存，不等价于当前模型。[固定 revision separation.py](https://github.com/starrytong/SCNet/blob/5d95bf96b19c3eede63248d171efeca8e3abb948/scnet/separation.py#L44-L81)

同一文件的 FeatureConversion 对整个 time 维 `dim=3` 做 RFFT/IRFFT；本项目导出仅把它改为固定实数 DFT 矩阵乘法，没有消除全窗依赖。此外官方 forward 对完整 spectrum 求 mean/std，DualPathRNN 和卷积模块内也含 GroupNorm。旧 raw STFT frame 即使相同，新的全窗归一化与非因果层仍会改变其后续特征。[官方 FeatureConversion](https://github.com/starrytong/SCNet/blob/5d95bf96b19c3eede63248d171efeca8e3abb948/scnet/separation.py#L19-L30)、[官方全窗 normalization](https://github.com/starrytong/SCNet/blob/5d95bf96b19c3eede63248d171efeca8e3abb948/scnet/scnet.py#L331-L338)、[本地 DFT 导出实现](experiments/export-scnet-core.py)

上述限制不等于禁止所有缓存：PCM ring buffer、FFT plan、IO buffers 已可复用；raw STFT 的重叠内部帧可进一步研究，只重算新增帧和 reflect/zero-padding 边界。但它最多优化前处理，不能据此跳过原有双向 LSTM / DFT / 全窗 normalization 核心。

## 待验证假设与可执行建议

以下保留初次核查时的 Slice 接入建议；后续实现与实测结论见文末，不表示当前 Controller 仍使用旧 warmup 或已选择部署 tail-only 图。

1. **先新增研究副本图。** 只在完整 `stems_spec` 后追加上述静态 Slice，用 tail 输出替换原 graph output；保留全部输入、权重、F32 I/O 和 mean/std 计算。原完整图继续留作数值参照，不覆盖当前包。
2. **明确输出契约。** 建议 metadata 增加 `output_frame_start=24`、`output_frame_count=20`、`input_stft_frames=44`。native 仍以44帧计算输入与归一化，只将输出 frame `j` 映射为 `j-24`；不能把输入窗长或全局 frame 原点一起改成20。Range iSTFT 的 envelope 继续使用原全窗规则，越出 tail 覆盖的请求应显式拒绝。
3. **处理 warmup。** 初次核查时 Controller 用 `model.separate(history,N,...)` 做完整 context warmup；tail-only 图不再支持它。改为覆盖内的 Range warmup，例如 `[N-8H,N)`，并保留完整图供完整-context 调试。仅接受原 output shape 的 loader 也需要显式识别新契约。
4. **先数值，再放置，再短 A/B。** 比较 tail tensor 与完整输出的 `[...,24:44]`，以及表中12组 K/margin 的 waveform；检查 shape、finite、source clock 和 mixture 对齐。随后用 ORT verbose node assignment / profiling 确认 Slice 留在 DML、原完整输出未跨到 CPU，再进行单轮30–60秒内的同输入 A/B。继续沿用既有 `ep.dml.disable_graph_fusion=1`，避免把两个变更混在同一比较中。[ORT profiling](https://onnxruntime.ai/docs/performance/tune-performance/profiling-tools.html)

**尚未证实的收益：** DML `Run()` 墙时、CPU readback/内存占用或 GPU 占用是否可观下降。Slice 并不自然省去双向 LSTM 和 DFT；后端可能额外增加一次 GPU copy，优化器也可能改变布局。54.55% 只描述输出字节下降，不能写成 NN 计算、延迟或 GPU 占用下降54.55%。

## 后续只读复核：raw STFT 缓存

已对[当前 NativeScnet](../../engine/musestems/native/NativeScnet.cpp)新增缓存逐项核对，未发现确定的覆盖、边界或变更 `count` 失配问题。设本次 `count=dH`，`0<count<N`，且两声道均以 `memcmp` 确认 `new[0,N-count)==old[count,N)`；只有这些条件满足时才复用。

新 frame `j` 的 FFT 支持是 `[jH−2048,jH+2048)`；旧 frame `j+d` 的支持恰好整体右移 `count`。代码同时要求 `jH≥2048` 和 `(j+d)H+2048≤N`，所以新支持完全位于已比较的 `[0,N-count)` 内，旧支持完全位于原 PCM 的 `[count,N)` 内。每个 FFT 输入 sample 因而逐位相同，不接触新左侧 reflect、旧右侧 zero padding 或 reflect。上界允许等号是正确的：FFT 最后读取的整数 sample 是区间右端减一。

2026-11-16 的实现按 frame 升序原地复制。因 `d>0`，每次只从尚未处理的较大 frame `j+d` 读出并写入较小 frame `j`；同一 plane/bin 的未来来源不会被提前覆盖。重算 frame 也只写当前 frame，不会覆盖后续来源。`count` 每次重新参与移位和内容比较，不依赖上一批的 K；若跳过静音、断流、换 K 后重叠内容不符，整窗重算；即使内容恰好相符，复用也仍由上述 sample 等式保证。`length!=N` 会先拒绝，重新 load 会创建 `cacheValid=false` 的新实例，不跨 context 长度复用。

2026-11-23 将该原地复制改为每个 plane/bin row 的连续 memmove，一次移动同一可复用 frame 区间，然后重新计算边界；重叠复制由 memmove 保证，不再依赖逐 frame 赋值。上述复用范围与内容等式不变，补充实测见[缓冲性能记录](../design/stems-buffer-performance.md#后续stft-输入路径)。

在 `N=42998`、`T=44` 下，允许复用的 frame 是 `2…39-d`：

| K（`d`） | 每声道复用范围 | 每声道复用帧数 | 每声道重算帧数 |
| ---: | --- | ---: | ---: |
| 1 | 2–38 | 37 | 7 |
| 2 | 2–37 | 36 | 8 |
| 4 | 2–35 | 34 | 10 |
| 8 | 2–31 | 30 | 14 |

这里复用的是尚未 normalization 的 `rawSpectrum`；全44帧 mean/std、标准化输入和全部 NN core 仍逐次重算。收益仅针对 FFT 前处理，并伴随 PCM 比较/保存及频谱搬移成本，不能按复用帧比例推算整条 pipeline 加速。上面的结论来自本轮静态数学/源码核对；CPU/DML 的12组 Range、K切换及断流逐 float 相同是主任务已提供的独立实测，本轮没有重复运行。

主任务后续反馈已确认 Slice 在 DML 执行，但未取得稳定墙时收益，因此保留为研究，不据此部署 tail-only 图；当前默认方向为约一秒完整输出加 raw STFT 缓存。
