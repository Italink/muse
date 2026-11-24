# 实时分轨：降低算力开销与 Native 部署的候选路线

日期：2026-11-15–16。本文接续 [HT-Demucs Qt 留档](htdemucs-qt-checkpoint.md)，保留用户已经认可的四轨效果作为参照，研究更低负载的实时方案。

约束已更新：**GPU 可以使用，也接受继续优化 HT-Demucs；发布给用户的 Qt 客户端不能依赖 Python runtime 或启动 Python 分析子进程。** 开发、训练、转换模型可以使用 Python。目标仍是尽量保留可试听的 `vocals / drums / bass / other`，支持质量档位，并照顾中低端 Windows 机器。用户后续授权持续验证优化六小时；本文区分资料证据、工程假设和本轮已经完成的实测，均标注实际条件。

## 1. 当前判断

**近期优先做 Native HT-Demucs + 真正减少推理次数的档位。** 这条路线复用已有权重与用户已经认可的声部定义，主要不确定性是 Native 前后处理一致性、降低 cadence 后的时间响应，以及更短 context / mixed precision 的质量变化。换成 C++ 只解决交付依赖与部分调度成本，不会消除神经网络重复计算。[当前留档](htdemucs-qt-checkpoint.md)、[作者 Streaming 实现][mss-code]

**SCNet standard 的用户端分发优先级更高。** 它有作者代码和 pretrained checkpoint，作者直接确认 weights 为 MIT；本轮也已完成 1.95 / 3.9 s spectral-core 的 CPU 数值验证。当前 HT 权重的作者声明是 research purpose，不能从代码 MIT 推导出一般分发授权。SCNet 仍是双向时间建模的离线网络，短 context 滑窗的听感、节奏控制与资源预算需要实测，暂不替换已认可的 HT 默认效果。[官方仓库][scnet-code]、[作者权重许可][scnet-weight-license]、[HT 作者声明][demucs-weight-license]

**目前核查范围内，没有找到同时满足“公开且可复用的 code + pretrained weights + 连续 causal 四轨 + 中低端 Windows 低开销证据”的完整替代品。** HS-TasNet、RT-STT 和 Analog Devices 的 DSP 研究说明此方向成立，但公开交付材料仍有缺口。不能用“只有 383K parameters”替代 MAC/s、持续流式状态和目标设备测量。[HS-TasNet][hs-paper]、[RT-STT 仓库][rtstt-code]、[DSP 论文][dsp-paper]

HPSS、stereo center 和固定模板 NMF 适合做低成本的声学成分 / 鼓事件方案；其中也能重建可试听音轨。但它们的输出语义不同，不应作为同一质量滑杆的最低档，悄悄把“人声、鼓、贝斯”改成“中频、瞬态、低频”。[HPSS][hpss-doc]、[NMF][nmf-doc]

## 2. 当前版本为什么昂贵

已留档 worker 用 44.1 kHz stereo、3.9 s context，按模型的 1024-sample hop 推进，**每次重新运行整个 history window**；23 / 93 / 186 ms 选项改变输出读取位置，没有减少模型调用次数。[Qt worker](https://github.com/Italink/muse/blob/34f108f0e70aae9a09e82a3da04addaf37b7927e/docs/research/experiments/legacy-htdemucs-worker.py)

由此可以推导：每秒约 `44100 / 1024 = 43.07` 次 forward；每秒反复输入的 context 总长约为 `43.07 × 3.9 = 168 s`。这是输入窗口总量，不是 MACs、GPU 利用率或功耗。专用 causal 模型可以更新 recurrent state / convolution cache；当前 HT 滑窗没有将这些重复历史变成可复用状态。[作者实现][mss-code]、[DSP §3][dsp-paper]

既有 RTX 5090 D 的文件流式模拟 RTF 约 0.606，只证明该条件下平均吞吐能跟上输入。它不能证明持续运行省电，也不能外推普通显卡。用户在真实客户端报告 GPU 接近满载，是本轮优化的直接动因。[原试跑](realtime-source-rhythm-trial.md)

## 3. 继续优化 HT-Demucs：哪些旋钮真正改变预算

下面除标注的既有行为与文献数据外，均为工程假设，需由后续验证决定采用与否。

| 方向 | 能减少什么 | 必须付出的代价或核查项 |
| --- | --- | --- |
| 增大 inference step，每次输出连续多个 hop | 固定 context 下减少完整 forward 次数 | 一批样本到齐后才能发布该批；时间响应和块边界需要核查 |
| 缩短 context | 减少每次 forward 的输入及中间特征量 | 成本不保证线性变化；语义区分、低音持续性、边界伪影可能变差，输入长度须符合模型约束 |
| FP16 / BF16 mixed precision | 可能减少带宽、激活存储并使用适合的 GPU 算子 | 取决于 GPU、算子与导出结果；保留必要的 FP32 数值路径，不能预设加速倍率 |
| INT8 | 在覆盖的层和支持的硬件上减少计算 / 存储 | 需要代表性校准或训练，评估低电平、瞬态与串扰；量化不是任意图的一键无损转换 |
| Native FFT 与复用 buffer | 避免重复分配、传输及不必要的频时域往返 | window、padding、normalization、裁切和采样率必须匹配 checkpoint |
| 只计算视觉特征，调试时才输出音轨 | 可省部分 iSTFT、再次 FFT、buffer 与导出 | HT-Demucs 有 waveform + spectral 两支；不能只截中间 mask 就宣称等价，也省不掉主干 |
| 训练更小的 causal student / 更换模型 | 可以从结构上避免大量历史重算 | 是新增训练与质量验证工作，不能只剪层后沿用原权重 |

精度相关依据：[ORT FP16 / mixed precision][ort-fp16]、[ORT quantization][ort-quant]。官方只说部分 GPU 能从 FP16 获益；CPU 的 FP16 算子覆盖与执行类型有局限。本轮 ORT 1.24.4 实际能通过 FP32 promotion 运行本图，详见 §5.6，不能从“可加载”推导成 native half compute。INT8 的覆盖、校准与硬件路径也需要单独确认，不能把它们视为同一份模型的通用性能开关。

### 3.1 第一轮档位：先保持 context，隔离 cadence 的影响

建议以 3.9 s context 为首轮共同条件，先比较以下候选。这里的“调用预算”只计算 forward 次数；**不是测得的 GPU 降幅，也不是端到端延迟承诺**。

| 候选档位 | 每次推进 / 输出样本数 B | 调用间隔 @44.1 kHz | forward 次数 / 秒 | 相对当前次数 |
| --- | ---: | ---: | ---: | ---: |
| 参考 | 1024 | 23.2 ms | 43.1 | 1 |
| 高质量候选 | 2048 | 46.4 ms | 21.5 | 1/2 |
| 均衡候选 | 4096 | 92.9 ms | 10.8 | 1/4 |
| 省电候选 | 8192 | 185.8 ms | 5.4 | 1/8 |

必须从每次已有 context 中取出 **B 个连续、此前尚未发布的有效样本**。当前最低延迟 readout 靠近 context 右边缘，不能只在原 readout 处把 slice 加长；应调整输出区间，确保它完整处于模型结果内。块的第一部分比最后一部分等待更久，还要另加推理、排队和渲染时间。因此，增大 B 之后不能继续将整个输出称为“23 ms”。重叠发布、漏样本或把旧音频贴上新 timestamp 都会使调试听起来似乎连续、实际事件时间却错误。这是对现有 readout 行为的工程推论。[当前 worker](https://github.com/Italink/muse/blob/34f108f0e70aae9a09e82a3da04addaf37b7927e/docs/research/experiments/legacy-htdemucs-worker.py)

确认 cadence 影响后，再独立比较约 2 s / 1 s context；实际长度以模型的 valid-length / padding 约束为准。档位之间也可准备不同精度和固定 shape 的导出产物，避免在实时线程里编译、重新分配或构建 engine。用独立变量比较，才能知道质量损失来自 context、cadence 还是转换。

### 3.2 可以降低视觉延迟的另一种近似

可让分离器较慢更新语义权重，而快速 DSP 路径持续计算 mixture 的 Onset / Accent；或把已知 source estimates 转成短期复用的 spectral masks，再作用于新到的频谱。这样会产生“语义权重已有一定年龄”的近似：换和弦、鼓击、新人声进入时可能错误路由。它不是免费预测未来，也不等价于原 HT-Demucs 的独立音轨。HT 的 waveform 融合结果若被改成 magnitude mask + mixture phase，音频质量还会进一步改变。[HT / mask 区别见原研究](realtime-source-rhythm-separation.md)

因此它适合作为后续可视化实验，不作为首个保持原效果的优化。若最终采用，应同时保存真实模型输出、近似控制量和各自音频 timestamp，让试听能解释画面为何响应。

### 3.3 看似省事但不成立的改法

- **只关掉两个 stem 的显示或最终输出，不会省掉四轨共享网络的大部分计算。** Demucs 的 `--two-stems=vocals` 官方也明确不更省时间 / 内存。[Demucs README][demucs-code]
- **降低 UI FPS 不等于降低 separator cadence。** UI 可以插值已有控制量，但不能把插值帧写成新分析结果。
- **先把音频降成 22.05 kHz，再按 44.1 kHz checkpoint 解释，不是合法轻量化。** 它改变频率与时间标度；真正降低模型采样率 / 频率范围需要相应模型设计和权重。
- **压缩 FP16 权重下载包不等于 FP16 计算。** 某些导出包在运行时还原成 FP32；必须看图中 tensor dtype、实际 provider 和 fallback。[Demucs ONNX 导出说明][stemsplit-onnx]
- **限制 GPU memory arena 不等于限制总显存，更不等于限制 GPU duty / 功耗。** 资源档位首先需要改变实际执行的工作量。[ORT CUDA][ort-cuda]

## 4. Native 交付：把“能打包”和“低开销”分别核查

目标部署形态应是 Qt / C++ 调用 Native library 或 DLL，在分析 worker thread 内推理；开发阶段导出一次模型，用户端只携带模型文件和必要 runtime。Python 转换脚本不随播放流程运行。下面的候选 Native 路线仍需 Windows 构建和实际图验证。

| 路线 | 已有证据 | 对本项目的主要边界 |
| --- | --- | --- |
| `sevagh/demucs.onnx` + ONNX Runtime C++ | MIT；有实际 C++ 推理，Eigen 处理 STFT / iSTFT，神经图接收 waveform 与 complex-as-channels spectrum | README 主要给 Linux 构建；需 Windows、GPU provider、滑窗裁切和流式状态适配 |
| `StemSplit/demucs-onnx` + Native ORT | 有导出修补及预导出模型 | 其图内用 dense Conv1d / ConvTranspose1d DFT 代替 FFT；完整图可运行不自动代表前后处理低开销，下载权重精度也不等于计算精度 |
| ORT CUDA | 官方 Windows GPU runtime，可由 C++ 调用 | 按所选 ORT 版本锁 CUDA / cuDNN；cuDNN major 不互容，unsupported nodes 与传输开销需核查 |
| ORT DirectML | Windows / DX12 的多厂商 GPU 路径 | 禁用 memory pattern、sequential execution、同一 session 不并发 Run；目前处于 sustained engineering，仍需检查图覆盖 |
| TensorRT / ORT TensorRT | NVIDIA 的专门 GPU 优化方向 | 需要符合目标图的算子、shape、精度及插件；转换成功与性能需要在目标 GPU 上确认 |
| LibTorch C++ / TorchScript | 官方有 Windows LibTorch；TorchScript 产物可由 C++ 路径消费 | TorchScript 已 deprecated；Debug / Release ABI 不兼容，模型能否正确导出与运行仍需验证 |
| 手写 `demucs.cpp` | 有不依赖 Python 的 C++ / Eigen 实现 | 作者明确其低内存实现牺牲了 Torch 的速度；不是“换成 C++ 就更快”的证据 |

来源：[sevagh Native ONNX][sevagh-onnx]、[StemSplit 导出][stemsplit-onnx]、[ORT C++][ort-cpp]、[CUDA][ort-cuda]、[DirectML][ort-dml]、[LibTorch 安装][libtorch-install]、[TorchScript 导出说明][torchscript-export]、[demucs.cpp][demucs-cpp]。AOTInductor 的 Windows 交付支持在本次核查中尚未证实，不作可部署承诺；`torch.compile` 开发阶段能运行也不等于已经得到独立 Native 产物。

**优先保留 Native FFT + 神经图的边界作为比较项。** FFT 是已知 DSP 算法，STFT / iSTFT 拆到图外有机会减少 complex export 障碍；但需要完整匹配训练 / Python 前后处理。相反，将 FFT 展开成 dense DFT 虽可绕过部分导出问题，也可能增加大量乘法，应比较完整 pipeline。[两条导出路线][sevagh-onnx]、[StemSplit 说明][stemsplit-onnx]

当前 TensorRT 的算子支持应按版本查询。最新 onnx-tensorrt 支持表已经列出有条件的 STFT / DFT，DFT 涉及 cuFFT plugin，不能笼统写成“TensorRT 不支持 STFT”。PyTorch 复杂数导出、模型内部算子和目标版本支持仍是另外的问题。[TensorRT 支持表][trt-operators]

### 4.1 本轮已经完成的导出验证

在用户授权的持续验证阶段，已用当前官方 HT-Demucs 权重导出 **3.9 s split ONNX neural core**，STFT / iSTFT 在图外。ORT 1.24.4 的 CPUExecutionProvider 对该次输入重建 waveform，与 PyTorch 的 max absolute error 为 `1.57e-5`、RMSE 为 `1.89e-6`；拆分 PyTorch 两支的误差为 0。这是数值一致性结果，**不是 Native 完整 pipeline 的性能、低占用或长期流式验证**。

复现材料：[导出脚本](../../engine/musestems/native/tools/export_demucs_core.py)、[本机数值 manifest](../../build/overnight-stems/native-export/models/htdemucs-3.9.json)。完整 parity arrays 与首次导出日志在 ignored 的 `build/overnight-stems/native-export/`；Native C++ FFT / iSTFT 和播放时钟验证仍需单独完成。

### 4.2 DirectML 数值问题与 CUDA13 备用路径

本轮遇到 HT FP32 图在 DirectML 上数值异常，已通过 **`ep.dml.disable_graph_fusion=1`** 隔离并解决该次错误；这不是关闭普通 ORT graph optimization 的同义开关。Native waveform 对照 maxAbs=`3.09e-7`、RMSE=`2.33e-8`。[实测 parity](../../build/overnight-stems/native-export/models/native-dml-nofusion-parity.json)、[ORT 1.24.4 官方 session key][dml-session-keys]

一手源码不支持把这个错误直接归因为“FP32 输入被默认偷偷改成 FP16”：普通 DML operator 只在存在 float16 且不存在 float32 tensors 时允许 half computation；DML fused graph 的 flags 从 NONE 开始，也没有自动加入 ALLOW_HALF。应按首个偏离的 tensor、fusion 与 driver / operator 路径定位。主动转换 FP16 则另有 overflow、reduction / normalization 精度风险，需要保留选定 FP32 节点并验证，不能拿它当数值异常的通用修复。[DmlOperator][dml-operator-source]、[DmlGraphFusionHelper][dml-graph-source]、[ORT mixed precision][ort-fp16]

本机 RTX 5090 D、存在其他桌面 GPU 负载时，3.9 s / FP32、8192-sample Range 重建、186 ms paced 间隔的 60 次 Native DML 完整 pipeline：median 约 40.24 ms、p95 42.48 ms、max 43.55 ms；其中 STFT 约 6.75 ms、ORT 31.71 ms、iSTFT 1.51 ms。只重建所需输出区间把全 context iSTFT 的约 20 ms 降至约 1.5 ms，仍完整计算神经图。CPU Range 对照仅两次约 663–680 ms，不能作为当前档位的实时 fallback。这些数据不证明中低端设备上的同等表现。[DML 记录](../../build/overnight-stems/native-export/native-dml-range.log)、[CPU 记录](../../build/overnight-stems/native-export/native-cpu-range.log)

**ORT 1.24.4 有官方 Windows CUDA13 Native ZIP**，文件名为 `onnxruntime-win-x64-gpu_cuda13-1.24.4.zip`；不能只看默认 PyPI / NuGet CUDA12 矩阵而判定它不存在。CUDA12.8 本身也支持为 Blackwell 构建，但现有 CUDA13 DLL 不能随意混入默认 CUDA12 包。本轮 CUDA13 Native 路径数值正确，实测 Range 完整 pipeline 约 88–94 ms，暂比所测 DML 慢。[官方 release assets][ort-1244-release]、[Blackwell 指南][blackwell-guide]、[CUDA 记录](../../build/overnight-stems/native-export/native-cuda13-range.log)

官方 CUDA13 ZIP 约 288 MB 压缩；去掉 PDB、`.lib` 后，ORT 核心 / CUDA provider / shared 三个 DLL 本身约 215.5 MiB，仍不包含 NVIDIA 依赖。本机实际加载的可分发候选 DLL 合计 `1,368,159,864 bytes`，也不含模型；对应 DML runtime 约 35.88 MB，HT 模型约 176.98 MB。因此当前默认 DML、按需附加 CUDA 是更实际的体积取舍，不能将“只带几个 ORT DLL”写成完整 CUDA runtime。按所需 ops 自编 reduced build 是进一步缩小方向，但尚无本项目最终大小证据。[DLL 清单](../../build/overnight-stems/native-export/native-cuda13-distribution-dependencies.json)、[ORT custom build][ort-reduced-build]

## 5. 模型候选：真实四轨优先，明确公开材料缺口

| 候选 | Code / weights | 算力与实时证据 | 本轮定位 |
| --- | --- | --- | --- |
| 当前 HT-Demucs | 已有可回退 checkpoint、四轨试听和 Qt adapter | 本机效果获认可，但持续 GPU 开销过高；历史窗口重算 | 首先优化 cadence / Native / precision，保留效果参照 |
| **SCNet standard** | 作者 MIT 代码与 MUSDB checkpoint 链接；社区有 Native ONNX spectral core | 原论文 Xeon 单线程文件 RTF 约 0.669，对比 HT 1.38；非低延迟 / GPU 预算实测 | **第二学习型候选**，先确认短 context 能否保持可用声部 |
| HS-TasNet Small | 原论文；有社区实现，但本次未核实公开可复用的训练好四轨权重 | 作者 16M params，i7-12850HX 单核平均 forward 3.98 ms，23 ms algorithmic latency | 值得结构研究，不能算即装即用替代品 |
| RT-STT | 作者仓库仍写 `The code will be released soon.` | 作者 383K params，RTX 3080Ti 5.80 ms，FP16 TensorRT 1.01 ms；缺本次核实的 CPU 数据 | 跟踪发布，不按 parameters 直接推断低耗 |
| Analog Devices DSP separator | 论文写 profiler / runtime 将发布；未核实完整公开 code + weights | 131K params，1.89 GMAC/s；SHARC-FX 10.43 ms / 11.6 ms hop | 低资源架构和连续状态训练的强参考，非可立即下载的 SDK |
| Moises-Light | 原论文；社区 MIT 复现明确非作者代码，未核实 pretrained weights | 约 5M 级模型但使用较长片段；没有本次核实的低端 CPU / causal 证据 | “Light”不构成立刻替换的依据 |
| DTTNet | 作者代码、checkpoint 链接和 ONNX 导出相关代码 | vocals 配置 6144 FFT / 1024 hop / 256 frames，时间分支 BiLSTM；每目标独立模型 | 有真实预训练替代物，但短延迟四轨要四模型预算，低优先级 |
| SpleeterRT | C / MKL / JUCE、VS2019 工程和压缩权重，GPL-3.0 | 作者自报 VST 约 6 s latency；四轨约 700 MB RAM | 说明 Native 可行，也说明文件吞吐快仍可能延迟很大；不满足当前低延迟目标 |

上述论文平均耗时、RTF 与资源数字均为对应作者报告，不是本机测量；各自的数据集、精度、前后处理和评价指标不同。来源：[SCNet][scnet-paper]、[HS-TasNet][hs-paper]、[RT-STT][rtstt-paper]、[DSP][dsp-paper]、[Moises-Light][moises-paper]、[社区复现][moises-code]、[DTTNet][dtt-code]、[SpleeterRT][spleeter-rt]。

### 5.1 SCNet 为什么值得保留

SCNet standard 为 10.08M parameters，按信息密度对频带做不同压缩；官方配置是四轨、44.1 kHz、4096 FFT / 1024 hop，训练 segment 为 11 s。原论文在 Intel Xeon Platinum 8372HC @3.40 GHz、single thread 上给出 RTF；作者“推理耗时是 HT 的 48%”来自该文件处理比较，不能表述成“本项目 GPU 占用直接减半”。[论文 Table 1 / §3–4][scnet-paper]、[官方配置][scnet-config]

官方代码为 MIT，README 提供 checkpoint 下载链接。补充许可核查已找到作者 `starrytong` 的明确答复：released SCNet / SCNet-large **pretrained weights 同为 MIT**，允许再分发原 checkpoint 与格式转换产物，包括 ONNX，并保留 attribution。这是针对权重的作者确认，不是从代码许可推断。本轮已取得官方 standard 权重并记录 hash，短 context 导出见下文。[官方仓库][scnet-code]、[作者权重许可确认][scnet-weight-license]

论文不同 sparsity operating points 的 RTF 约 0.255–0.676，分离质量也不同。这说明结构压缩能换资源，但这些结构需要对应训练权重；不能运行时任意改 stride / 裁掉频带，仍把原 checkpoint 的结果当成论文结果。优先 standard，不优先 41.2M 的 large。[SCNet §4][scnet-paper]

`demixr/scnet-executorch` 已给 Native CPU ONNX export，固定输入 spectrum `[1,4,2049,338]`、对应 7.8 s；它将 STFT / normalization / iSTFT 留给应用。作者应用侧 50 曲文件评估称比其 HT ONNX 快 25%，平均 per-stem median SDR 高 0.34 dB，bass 低 0.74 dB；没有给出本项目 Windows live 流的结果。该模型的 12 个 bidirectional LSTM 与全片段处理使“有 Native 产物”和“低延迟分轨”之间仍有明显距离。[导出与测量说明][scnet-native]

### 5.2 小参数模型真正给出的启发

Analog Devices 论文 Table 1 对 RT-STT 的复现计数是 **383K parameters / 11.39 GMAC/s**，部署模型则为 **131K / 1.89 GMAC/s**。前者的 compute 来自该文复现，并非 RT-STT 作者本机测量。参数主要影响权重存储；频带展开、激活、循环次数及层复用影响每秒计算，硬件向量化与带宽又影响实际时间。[DSP Table 1、§6][dsp-paper]

该文使用跨帧延续的 GRU state 与 convolution cache，并专门训练连续 context。其反例很实用：某 checkpoint 在 block-wise 评价中正常，但连续携带状态约 2 s 后接近沉默。只有把输入改成小块、变量名写成 `causal`，不代表正确的长期 streaming。部署测量还明确包含未来 deep-filter taps；Q=0 的 ablation 才是严格 causal，不能把最终部署数字称为零 look-ahead。[DSP §3.3、§5.2–5.4][dsp-paper]

SCNet 的分频压缩、HS-TasNet 的双路建模、DSP 模型的 state/cache 都能用于未来 student 设计，但蒸馏需要数据和训练。面向可视化还可同时学习 source activity / Onset 相关目标；这属于新实验，不是本次发现了现成统一控制模型。

### 5.3 公开材料核查补充

- `lucidrains/HS-TasNet` 有训练、streaming API 与 MIT 代码；核查时 README 使用自备 checkpoint，仓库 tree 未见权重，GitHub releases 是代码版本、无模型 assets。`25ohms/HS-TasNet-NeutoneFX` 虽称有 checkpoints，但当前 tree / releases 未找到可下载权重；同时存在 streaming 实现和另一 export 路径，不能仅凭 export 文件名断言它已导出相同的 stateful streaming 模型。[lucidrains][hs-community]、[25ohms][hs-neutone]
- `Yash-Bhake/RT-MSS` 有 experimental checkpoint 和 temporal states，但 README 为空、配置中的“CPU friendly”谈的是训练耗时，推理脚本主要是完整文件分块；未核实其跨歌质量或低资源连续实时表现。输出头是单目标 estimate，不应列成已交付四轨。[仓库][rtmss-code]
- `tommy-fox/streaming-source-separation` 有 sung-vocals 权重和单向 LSTM 状态传递，输出是人声 / 伴奏方向；当前仓库 tree 无 LICENSE，GitHub metadata 的 license 为 null。不能因它派生自 Open-Unmix 就默认社区改动与权重已经有合适的再分发授权。[仓库][stream-umx]
- 官方 Open-Unmix 的 `unidirectional` 是结构选项；双向训练权重不能仅打开选项就变成训练好的 causal separator，长期流式调用仍需处理 hidden state 与前后处理。[官方模型实现][umx-model]

这些是截至核查日期的材料状态，不是断言模型永远不发布。单独给出 source code、TorchScript exporter 或未训练模型的 benchmark，均不能补齐 pretrained quality 的证据。

### 5.4 代码与模型权重的许可分别记录

| 方案 | 代码 | 权重的一手声明 | 对本轮取舍的影响 |
| --- | --- | --- | --- |
| HT-Demucs / `955717e8` | MIT | 作者在针对 HT v4 的 issue 明示 research purpose；当前维护 README 说明 weights license 不清、无法授予许可 | 当前继续本机研究包，附上游原文；不将权重 / 转换 ONNX 标成 MIT 或宣称已获一般再分发授权 |
| SCNet standard / large | MIT | OWNER 明确已发布 weights 为 MIT，允许 checkpoint / ONNX 等格式转换再分发并 attribution | 面向用户端分发的主要学习型候选 |
| Spleeter 官方 models | MIT | 作者自己的 JOSS `paper.md` 明确 source code **and pre-trained models** 均为 MIT；README 只写 code | 有更明确的权重来源，但其原始 buffering 与本项目低延迟目标仍需另解 |
| Open-Unmix 默认 `umxl` | MIT | README 明确 weights 为 CC BY-NC-SA 4.0，仅 non-commercial | 不能将默认权重跟代码一起归为 MIT；其他 checkpoint 要分别核查 |

来源：[HT v4 作者回复][demucs-weight-license]、[维护 repo 许可段][demucs-current-license]、[SCNet owner 回复][scnet-weight-license]、[Spleeter 作者论文][spleeter-paper-source]、[UMXL README][umx-readme]。`htdemucs.yaml` 将模型名映射到 `955717e8`，官方 remote 文件表将其映射到 `hybrid_transformer/955717e8-8726e21a.th`；留档 SHA256 与本轮实验始终记录该具体文件。[映射][demucs-ht-config]、[remote 文件表][demucs-remote-files]

SCNet 许可原文、owner 回复快照与下载证据已附在本机 `build/overnight-stems/scnet-export/`；MIT notice 为官方原样副本。FFTW / Qt 等既有依赖许可仍使用项目原记录，此处只补模型与新导出来源，不从数据集名称自行推导新的许可结论。

### 5.5 本轮 SCNet 短 context CPU 导出验证

官方 standard checkpoint 已由 README 指向的 Google Drive 取得，大小 `42,434,545 bytes`，SHA256 `f8aff3bc8dd816aad392800d9d69519add719a2fbd22550af6f8cb2138d25ff5`；当前官方代码实际计数 `10,578,768` parameters，论文的“10.08M”作为原文数字保留。未从社区镜像替代权重。

| Context | 原始 PCM samples | 右 zero padding | 输入 `mix_spec` | 输出 `stems_spec` | ONNX 音乐 waveform maxAbs / RMSE |
| --- | ---: | ---: | --- | --- | --- |
| 1.95 s | 85995 | 1045 | `[1,4,2049,86]` | `[1,4,4,2049,86]` | `6.50e-5 / 6.20e-6` |
| 3.9 s | 171990 | 1066 | `[1,4,2049,170]` | `[1,4,4,2049,170]` | `8.47e-5 / 9.66e-6` |

保留作者完整 `forward` 作为参照；只外置 STFT / scalar normalization / iSTFT 的 split 对照 maxAbs 均为 0。为避免内部 complex RFFT / IRFFT 的导出问题，ONNX core 内三组 feature transforms 使用固定小实数 DFT 矩阵表示，单独重建 waveform 的最大差异小于 `6.7e-7`；其方法参考 Demixr 并保留 MIT notice。表中 ONNX 结果是在 CPUExecutionProvider 运行后恢复 waveform，与原始官方 forward 比较，音乐 fixture correlation 均大于 `0.99999999`。这证明转换一致性，**不证明短 context 听感、流式低延迟或目标 GPU 开销**。

Native 合约尤其要注意：4096 **rectangular** window、hop 1024、center / reflect、orthonormal FFT；F=2049 包含 Nyquist；复数通道为 `L.real,L.imag,R.real,R.imag`；global std 使用 correction=1，输入除以 `std+1e-5`，输出只乘 `std` 再加 mean。iSTFT 先恢复 padded PCM，再去除右 zero padding。不能复用 HT 的 Hann / 去 Nyquist / normalization 约定。精确 context、padding 与上述参数也写入 ONNX custom metadata，避免根据文件名猜。

复现：[导出脚本](experiments/export-scnet-core.py)、[1.95 s manifest](../../build/overnight-stems/scnet-export/models/scnet-1.95.json)、[3.9 s manifest](../../build/overnight-stems/scnet-export/models/scnet-3.9.json)。每档约 42.8–42.9 MB，noise / music 两类 `.parity.npz` 留在同目录，供 Native C++ 前后处理逐项核查。

后续 Native C++ 已核对 rectangular FFT / normalization / iSTFT：CPU 完整 waveform 与 Python ONNX 恢复的 maxAbs 小于 `5.9e-7`；DirectML 关闭 graph fusion 后，该音乐 fixture 与原始官方 forward 的 maxAbs 约 `5.36e-7`。SCNet 打开 DML graph fusion 同样出现明显数值异常，因此当前两类模型都保留此 provider 开关。[Native CPU parity](../../build/overnight-stems/scnet-export/native-cpu-parity.json)、[Native DML parity](../../build/overnight-stems/scnet-export/native-dml-parity.json)

在同一有背景负载的 RTX 5090 D 上，8192-sample Range、186 ms paced 间隔、各 40 次：SCNet 1.95 s 完整 pipeline median / p95 为约 `32.16 / 35.80 ms`，3.9 s 为 `47.96 / 50.14 ms`。小参数并不保证同 context 比 HT 更快；SCNet 当前的主要分发优势包括明确 weights MIT 与更小模型文件，时间响应 / 控制量的后续实曲结果见 §7.4–7.5。[Range 测量](../../build/overnight-stems/scnet-export/native-dml-range-summary.json)

### 5.6 SCNet FP16 core 的实际收益与限制

另用隔离 venv 的 `onnxconverter-common 1.16.0` 转换两档 NN core，`keep_io_types=True`；输入 / 输出仍为 FP32，外置 FFT、mean / std、iSTFT 保持 FP32，原 custom metadata 全部保留。输出 `scnet-1.95-fp16.onnx` / `scnet-3.9-fp16.onnx` 约为 21.74 / 21.82 MB。先完成 strict shape / type inference 与完整 `onnx.checker`，再由 Native 验证 provider 数值与时间；转换本身不运行推理，也没有升级全局 PyTorch。

默认 converter 对极小常量使用 `1e-7` 下限，对若干近零 DFT 系数产生 clipping warnings，原日志已保留。DirectML 关闭 graph fusion 后，音乐完整 waveform 相对 FP32 的 RMSE 为约 `0.294% / 0.171%`（1.95 / 3.9 s），maxAbs 为约 `0.00363 / 0.00169`；silence 输出为 0，`1e-6` 输入保持 finite。40 次 Range paced 测量 median 为约 `32.45 / 45.83 ms`，前测 FP32 为 `32.16 / 47.96 ms`，还没有稳定显著提速的证据。模型文件减半是已证实的收益，流式控制量与当前进程 GPU memory 结果见 §7.4；未以 FP16 自动替换默认。[FP16 数值](../../build/overnight-stems/scnet-export/native-dml-fp16-parity.json)、[Range 测量](../../build/overnight-stems/scnet-export/native-dml-fp16-range-summary.json)

CPU 侧也不宜绝对写“FP16 图不能运行”：本机 ORT 1.24.4 可以加载，但 optimized graph 有 190 个 Cast，其中大量 `InsertedPrecisionFreeCast` 将数据提升为 FLOAT，initializers 变成 312 FLOAT / 21 FLOAT16；单次 1.95 s Range 约 221 ms。它证明 promotion 路径可运行，不能证明低开销 CPU FP16 计算。[CPU optimized graph 记录](../../build/overnight-stems/scnet-export/cpu-fp16-optimization.json)

另有不改变精度的体积优化：两档 SCNet FP32 图共用 external weights 后，bundle 为 `43,502,975 bytes`，低于两个完整 ONNX 的约 85.71 MB；两档 CPU 神经输出与 Native slice 对照逐 float 一致。这与 FP16 是独立选项。[共享权重 manifest](../../build/overnight-stems/scnet-export/bundle/manifest.json)、[slice parity](../../build/overnight-stems/scnet-export/bundle/native-cpu-slice-parity.json)

复现：[转换脚本](experiments/convert-scnet-fp16.py)、[1.95 s FP16 manifest](../../build/overnight-stems/scnet-export/models/scnet-1.95-fp16.json)、[3.9 s FP16 manifest](../../build/overnight-stems/scnet-export/models/scnet-3.9-fp16.json)、[转换日志](../../build/overnight-stems/scnet-export/fp16-convert.log)。

### 5.7 物理集显反例与极短 context 实验

本轮开始核查实际低资源 GPU：本机 AMD Radeon 集显 / DirectML GPU1 的 SCNet 1.95 s FP16 单次完整输出约 934 ms，明显超过 K8 的约 186 ms 输入推进间隔；与 NVIDIA 路径的固定 core 数值对照 relative RMSE 约 0.448%、correlation 约 0.9999906。它说明该设备上数学可运行仍不代表实时，不把 NVIDIA 5090 D 的结果外推集显。934 ms 是主线程单次功能测量，不是长期运行分位数。[集显数值对照](../../build/overnight-stems/scnet-igpu-parity.json)

为测量真实下限，另用同一官方 standard 权重准备以下**极短实验图**。所有生产候选模型保持不变；这三档远短于训练的 11 s segment，CPU 数学一致性不证明短 context 听感或视觉活动仍可用。

| Context | 精确 PCM N / 右 pad / STFT T | FP32 CPU core p50 | FP16 图 CPU core p50 | FP16 音乐 waveform relative RMSE |
| --- | --- | ---: | ---: | ---: |
| 0.975 s | 42998 / 1034 / 44 | 104.2 ms | 120.1 ms | 0.151% |
| 0.4875 s | 21499 / 5 / 22 | 70.7 ms | 71.7 ms | 0.922% |
| 0.24375 s | 10749 / 515 / 12 | 49.7 ms | 51.6 ms | 0.185% |

表内 CPU 为本机 9950X、4 threads、7 次 warmed CPUExecutionProvider NN core 调用；FP16 仍可能使用 promotion，不能当作 CPU half 加速或集显耗时。加上 Python FFT / normalization / 完整 waveform iSTFT 的 FP32 pipeline p50 分别约 108.6 / 74.3 / 52.0 ms，它也不是 Native Range pipeline。

每档保留 F32 I/O、精确 metadata、noise / music fixture，原始官方 forward 与外置 FFT split 的 maxAbs 均为 0；FP32 ONNX 音乐 maxAbs 约 `1.11e-5 / 1.37e-5 / 8.05e-6`。FP16 的 noise relative RMSE 约 0.326–0.389%，所有结果 finite；表中较大的 0.4875 s 音乐误差也原样记录，不把这些派生图称为无损。

最短图的 N 仅为 10749：K8 输出 8192 samples 后只剩 2557 samples 的左侧历史余量，margin3 / margin7 会超过 context，当前 Native 校验会明确拒绝；物理集显实验先使用 K8 / margin0。该条件可能产生明显的分离 / 块边界问题，不新增默认承诺。

完整 artifacts 在 `build/overnight-stems/scnet-short-export/models/`：`scnet-{0.975,0.4875,0.24375}.onnx` 及各自 `-fp16.onnx`、manifest、parity arrays 与许可证据。复现继续使用前述导出 / FP16 脚本，CPU 独立验证见 [scnet-cpu-validate.py](experiments/scnet-cpu-validate.py)与[CPU 数值 / 耗时记录](../../build/overnight-stems/scnet-short-export/cpu-validation.json)。本准备阶段没有使用 GPU。主线程后续测到集显最短 0.24375 s 仍约 192 ms，略超 K8 预算、缺少抖动余量，暂不部署该档；0.4875 s 的 CPU 实验见 §7.5。

## 6. 低成本声学成分：作为可选 backend，而非偷偷降级的四轨

### 6.1 HPSS + stereo center

HPSS 分的是 harmonic / percussive 结构。FluCoMa 官方用吉他的攻击与持续成分演示，已经说明 percussive 不等于鼓，harmonic 也不等于人声 / 贝斯。它的 C++ client 实际可输出 harmonic / percussive / residual 三路音频，使用 mixture phase 重建。[官方说明][hpss-doc]、[C++][hpss-code]

该实现公开延迟为 `((harmFilterSize - 1) * hopSize + windowSize)` samples。例如明确指定 H=17、hop=256、window=1024、48 kHz 时为 106.7 ms；这不是声称其默认组合，也不含采集、队列与渲染。缩小 median 或改成纯历史变体会改变分离结果，不能借用离线 HPSS 的质量来证明低延迟变体。[HPSS latency()][hpss-code]

`M=(L+R)/2`、`S=(L-R)/2` 给出声像线索；中心可能同时有人声、kick、bass、snare。偏置、叠唱与混响人声会泄漏，mono 没有可用的 stereo 差异。Audacity 官方旧插件也明确列出 stereo / near-mono 等限制；源码 GPL-2.0，可作原理与边界参考，不能直接当成 BSD / MIT 源码复用。[Audacity 插件][center-code]

此路径建议命名为 `center / harmonic / percussive / residual` 等声学成分，另给 low-band onset 强度；可以试听，但不向用户承诺独立人声、鼓和贝斯。

### 6.2 FluCoMa NMF：能同时给 activation 与重建音轨

`NMFMatch` 是 `AudioIn / ControlOut`，输出每个预定义 spectral basis 的 activation；`NMFFilter` 则是 `AudioIn / AudioOut`，为每个 component 形成 estimate / mask 并重建。两者不能混用名字。C++ core 为 BSD-3-Clause，NMFFilter 的公开默认值包括 iterations=10、FFT window=1024；`latency()` 返回 window size。[NMFMatch][nmf-code]、[NMFFilter][nmffilter-code]、[许可][flucoma-license]

固定字典推理的主要矩阵计算随 `F × K × I` 增长，按秒还乘 `sampleRate / hop`；F 为频率 bins、K 为 spectral bases 总数、I 为迭代数。这是依据源码循环与矩阵维度的量级推导，不是本机 CPU% 或能耗测量。[NMF 算法][nmf-algorithm]

下面是可验证的候选预算，**不是已验证档位，不保证 K / I 越大视觉效果越好**。同一乐器可以需要多个 bases，因此 K 不是显示音轨数。

| NMF 候选 | FFT / hop @48 kHz | K | iterations | 调试音频 |
| --- | --- | ---: | ---: | --- |
| 省电 | 1024 / 512 | 6 | 2 | 只重建选中的 component |
| 均衡 | 1024 / 256 | 12 | 5 | 选中或少量分组 |
| 增强 | 2048 / 512 | 24 | 10 | 按需重建全部分组 |

FFT 改变时需要匹配的 template bank；NMFFilter 也检查 bases 的频率维度。正常画面可直接消费 activation / estimated source power，试听和录制时才做必要 iSTFT；这只省重建部分，NMF 求解仍需运行。[NMFFilter][nmffilter-code]

模板的来源是额外工作。官方 kick / snare / hi-hat 示例同时明确其他声音可能进入这些 components；适合同一鼓手、已知音色或用户提供片段，跨歌曲泛化不能保证。先用整曲离线适配模板再宣称“纯实时”也不成立。[NMF 官方说明][nmf-doc]、[NMFFilter 示例][nmffilter-doc]

## 7. 后续验证如何形成可用的质量档位

建议将 **backend / 输出语义** 与 **资源质量档位** 分开：`HT-Demucs Native`、`SCNet Native`、`声学成分 DSP`、`模板 NMF` 是不同 backend；同一 backend 内再有省电 / 均衡 / 高质量。跨 backend 切换时要让用户知道声部名称与能力发生变化。

验证先使用同一 PCM、同一起点、连续 source timestamps，对照已留档四轨；文件内容按播放时钟推进与 unpaced 文件吞吐分别记录。首先检查漏样本、重复样本、换流残留、Native / Python 数值与波形差异，再看人声休止、kick / bass 重叠和块边界是否产生假 Onset。

资源结果至少同时给出每次 forward / 完整 pipeline 的 p50 / p95 / p99、推理次数、backlog / dropped samples、CPU / GPU 持续占用和内存。记录硬件、provider、dtype、context、B、导出版本与预热；GPU 测量时避免并发任务污染。RTF 小于 1、占用峰值和持续 duty 分别说明，不能只给其中一个数字。[实时性定义与原始证据](realtime-source-rhythm-separation.md)

调试音轨保留四轨与 mixture 的同步录制；loopback 不直接把试听声音反馈回采集。对低延迟可视化而言，即使历史 timestamp 正确，晚到的事件也无法让外部播放器已播放的声音倒退。自有播放器可以延迟音频对齐，loopback 主要依赖降低分析等待与明确分开快 / 慢控制路径。[原研究的时钟边界](realtime-source-rhythm-separation.md)

本阶段不以编造的“CPU 占用小于 5%”选择候选。最终默认档位应由用户可接受的视觉时间响应、试听串扰与真实目标设备预算共同决定；六小时验证期间的运行记录另补，未获得结果的路线继续标为候选。

### 7.1 隔离的 cadence 实验

新增开发用脚本 [htdemucs-cadence.py](experiments/htdemucs-cadence.py)，不改 Qt 产品代码。它保持 3.9 s / FP32 + high matmul precision，比较 K=1/2/4/8，默认按 44.1 kHz 的真实输入时钟 paced 推进；每次正确输出 B=K×1024 个样本及同一区间的 mixture，检查覆盖连续性与 mixture 对齐。输出 FLOAT WAV、逐次 timeline、forward / pipeline 分位数、process CPU、全设备 `nvidia-smi` GPU / memory / power 采样，以及相对 K=1 的波形差异和边界差异。K=1 是当前算法参照，不是分离 ground truth，差异更小也不自动等于听感更好。

脚本先完成语法 / CLI 检查，再按本轮统一安排的 GPU 测量窗口执行，结果见下一节。示例在已初始化 MSVC x64 Native Tools 的仓库根目录执行；该 Python 仅用于开发实验，不进入客户端发布：

```powershell
& .\build\research\realtime-source-rhythm\venv\Scripts\python.exe -X utf8 -u .\docs\research\experiments\htdemucs-cadence.py --compile --output build/overnight-stems/cadence/run-01
```

编译与预热不计入 profile telemetry，音轨写盘和相对误差计算也在采样窗口外。GPU utilization 是整张 GPU 的采样，不是该进程的专属占用；默认仅对预先准备好的 44.1 kHz stereo 文件模拟输入，不包含 WASAPI capture、实时 resampler、Qt 绘制和试听延迟。音轨已按音频源时间对齐，直接播放它们不会体现实际等待；应结合 timeline 的 output age 判断时间响应。

### 7.2 已完成的两轮 cadence 基线

同一 RTX 5090 D / 32 logical CPU、3.9 s、compiled FP32 + high matmul precision、21 s 音乐片段，各测一轮 base readout 23 / 93。每轮编译与 30 次预热在计时窗口外；实验没有终止任何用户进程。启动前整卡已在约 54–94% GPU、约 22.9 GB 显存、约 193–260 W，清单包含 UnrealEditor、gaussian_splatting Python 与其他桌面应用。因此这是**有背景负载的 paced 结果**，不能拿整卡 utilization 的差值作为该模型节省的独立 GPU 占比或功耗。

| Base readout | K | forward p50 / p99 | 完整 pipeline deadline misses | 约 21 s 输入的 wall time | 整卡 GPU 均值 |
| --- | ---: | --- | --- | ---: | ---: |
| 23 | 1 | 26.47 / 34.89 ms | 808 / 904 | 24.819 s | 76.7% |
| 23 | 2 | 26.39 / 32.96 ms | 0 / 452 | 21.024 s | 72.6% |
| 23 | 4 | 26.53 / 33.36 ms | 0 / 226 | 21.021 s | 62.1% |
| 23 | 8 | 26.86 / 32.59 ms | 0 / 113 | 21.024 s | 61.4% |
| 93 | 1 | 27.09 / 105.13 ms | 771 / 904 | 28.491 s | 80.7% |
| 93 | 2 | 27.44 / 34.08 ms | 0 / 452 | 21.020 s | 77.5% |
| 93 | 4 | 27.30 / 34.46 ms | 0 / 226 | 21.024 s | 67.2% |
| 93 | 8 | 27.60 / 33.76 ms | 0 / 113 | 21.022 s | 64.4% |

所有配置 source 区间连续、mixture 逐样本对齐误差均为 0；23 / 93 轮有效输出分别为 925696 / 922624 samples。K1 在该背景负载下无法跟上；K2 / K4 / K8 已降低完整 forward 次数并跟上模拟输入。CUDA-event elapsed 的累计值 / 源音频时长比随 K 显著下降，但它受 GPU 竞争与调度影响，不是实际 kernel busy duty；脚本保留原字段，解释以此为准。process CPU 仍测得约 25–43% 整机占比，尚未定位线程池 / 调度原因，不能将此 Python 基线称为低 CPU 方案。

在 startup 后，23-base 的 K2 / K4 / K8 输出块最旧样本到达时年龄 p50 约 75.7 / 122.3 / 215.8 ms，最新样本约 29–30 ms；93-base 则最旧约 146.9 / 192.9 / 286.6 ms、最新约 100–101 ms。这正是降调用频率带来的批等待，不能继续仅用旧“23 ms / 93 ms”标签描述完整输出。

相对各自 K1、排除最初 3.9 s 后，人声 waveform correlation 在 23-base 的 K2 / K4 / K8 为约 0.970 / 0.957 / 0.951，在 93-base 为约 0.9989 / 0.9982 / 0.9973。额外 lookback 使多 hop 输出更接近相应参照，但增加年龄；这些是相对估计的差异，不能推导成分离 accuracy，也不替代试听 / 视觉控制量评价。

数据与同步 FLOAT WAV：[23-base results](../../build/overnight-stems/cadence/run-latency23/results.json)、[93-base results](../../build/overnight-stems/cadence/run-latency93/results.json)。每个 `k1 / k2 / k4 / k8` 子目录保留四 stem、mixture 与逐次 timeline；前 / 中 / 后进程清单和 baseline GPU 采样也随记录保存。此轮没有把录音播放或回送到 Loopback。

### 7.3 相对 K1 的视觉控制量 probe

另用纯 CPU [cadence-controls.py](experiments/cadence-controls.py) 分析已导出的 WAV：每 1024 samples（23.2 ms）计算 RMS，使用 trailing 2048-sample Hann FFT 的 positive log-magnitude change，并以历史 median / MAD 阈值形成 causal trigger；不等待未来 peak。它是固定参数的研究 probe，**不是产品的 Onset detector，也没有真实音头标注**。事件一对一匹配容差为 2 hops（46.4 ms），F1 仅表示与同一 probe 的 K1 结果接近。

这段音乐上，23-base / K4 的 vocals RMS correlation 约 0.954，但 spectral novelty correlation 约 0.639，trigger 数从 K1 的 48 变成 92。93-base / K4 的 vocals 则约 0.9979 / 0.9872，drums 约 0.9989 / 0.9996；相对 trigger F1 分别约 0.889 / 0.976。可见 waveform correlation 或强度相近并不保证事件驱动稳定。bass 的 novelty 在两种 base 下都较不稳定，不能只看某个总体分数选择默认档位。

按 paced timeline 推导，93-base / K4 的 vocals / drums trigger 可用年龄中位约 124 / 127 ms；23-base / K4 约 99 / 96 ms。年龄取决于事件在块内的位置，不代表整块所有样本同一延迟。93 readout 值得保留为稳定性对照，23 作为低等待对照；最终档位仍需 Qt 实曲观察，而不是按本 probe 的 F1 单项排名。

原始数据：[controls.json](../../build/overnight-stems/cadence/controls/controls.json)；可切换 base / stem 的[交互曲线与指标](../../build/overnight-stems/cadence/controls/review.html)。曲线按 source time 对齐，播放 WAV / 查看重叠曲线不会显示批等待，需同时读 event age。

### 7.4 Native 候选的共同区间、试听与精度对照

本报告目前包含 11 个 Native 配置的实曲 WAV 录制与两组 Python HT K1 估计参照。新脚本 [native-candidate-review.py](experiments/native-candidate-review.py) 只在对应 `matrix.json` 已记录 process exitCode=0 后读取音频，避免把较早写出的 summary 当作 WAV 已关闭的标记。所有 Native 录音 source 起点为 0，无 gap / input drop / output drop；13 组 mixture 在共同区间逐 float 一致。新增 CPU 实验通过 `--include-short-cpu` 可选纳入，不改旧录音。

统一比较源时间 `3.9–20.8 s`，排除最长 context 的 startup。指标直接计算原 FLOAT WAV；试听另生成同起点 / 长度的 PCM16，所有方案与声部共用 gain=`0.8736028`，不逐轨 normalize。报告可以选择 A / B、同一 stem / mixture、同一时间点，切换后保持暂停，**不会自动播放声音**；随目录的本地音频使其可双击使用，无需 server。

部分本机 Native 结果如下。**旧工具把重复的两条 NVIDIA adapter 条目合计，导致 GPU local 绝对值偏高约两倍**；下表保留原始旧数，不把它称为单 GPU 或独占显存。新版工具按指定 adapter 统计并记录各 adapter。CPU 为 32 logical CPU 机器上该进程的整机占比；背景 GPU 应用仍存在，不将这些结果外推中低端显卡。

| 方案 | 完整处理 p95 | summary lag p95 | process CPU | GPU 原始值 / 口径 |
| --- | ---: | ---: | ---: | ---: |
| HT FP32 3.9 s / K8 / margin0 | 44.01 ms | 203.2 ms | 0.38% | 2761 MiB，旧 adapter 合计 |
| HT FP32 3.9 s / K8 / margin3 | 44.41 ms | 272.8 ms | 0.41% | 2761 MiB，旧 adapter 合计 |
| SCNet FP32 1.95 s / K4 | 34.74 ms | 116.1 ms | 0.98% | 1107 MiB，旧 adapter 合计 |
| SCNet FP32 1.95 s / K8 | 35.10 ms | 203.2 ms | 0.49% | 1107 MiB，旧 adapter 合计 |
| SCNet FP16 1.95 s / K8 | 35.29 ms | 203.2 ms | 0.53% | 785 MiB，旧 adapter 合计 |
| SCNet FP32 3.9 s / K8 | 50.39 ms | 220.6 ms | 0.68% | 1743 MiB，旧 adapter 合计 |
| SCNet FP16 3.9 s / K8 | 49.44 ms | 214.8 ms | 0.73% | 1147 MiB，旧 adapter 合计 |
| SCNet FP16 图 CPU 0.4875 s / K8 | 80.73 ms | 249.6 ms | 3.50% | 0，新版所有 adapter 均为 0 |

对于**相同 context / K8 的 SCNet FP16 与 FP32**，该片段各 stem waveform relative RMSE 约 0.21–0.30%，RMS correlation 不低于 0.999989，32 log-band 动态谱形的 mean total variation 约 0.0007–0.0014；trigger F1 除 bass 约 0.990–0.995 外均为 1。旧 DXGI 口径两边同样重复合计，因此约 29–34% 的相对变化仍可保留，绝对数不能作为独占显存预算；当前没有稳定的速度收益，也不据该片段自动切换默认。

Windows `GPU Process Memory / DedicatedUsage` 是另一套口径。例如根日志中 `2026-11-15T16:55:54.6947392Z` 的 `SpectrumStemQtCheck` / PID 67492 约为 405.3 MiB，与旧汇总约 790 MiB 的量级不同；不把不同记录与计数器当作精确等价转换。原始 GPU 汇总未重写，新报告逐行标明“旧重复 adapter 合计”“指定 adapter DXGI”或“所有 adapter 均 0”。[PID 计数器日志](../../build/overnight-stems/process-gpu-counters.jsonl)

跨模型的低 correlation 不能直接解释成更差分离：模型残留、相位与学习目标本来不同。例如 SCNet 对 HT K1 的部分谱形 / activity 差异明显，报告只显示估计之间的差异。实际“人声是否能独立驱动画面、鼓是否错误触发、bass 是否被 kick 支配”还需结合试听与产品控制量观察。

交付：[可双击的 Native 试听 / 曲线报告](../../build/overnight-stems/native-quality-review/review.html)、[完整差异与原始 summary](../../build/overnight-stems/native-quality-review/report.json)。页面提供 RMS、spectral novelty、causal trigger、32 log-band 平均谱形，以及全部候选的 process / timing 摘要；页面不把 source-aligned 音轨播放当作实时延迟演示。

### 7.5 非默认 CPU 超短 context 实验的取舍

SCNet 0.4875 s FP16 图 / CPU / K8 已完成 22 s paced 实曲运行，记录完整 21 s 五路音频，source 起点为 0、无 gap / drop、mixture 逐 float 对齐。本机 4 threads 的完整处理 p50 约 77.8 ms、max 81.7 ms，平均 CPU 约 1.12 logical cores（本机整机 3.5%），working set 约 216 MiB，全部 DXGI adapter 的 local / nonlocal usage 均为 0；CPU 内部仍有 FP32 promotion。[运行摘要](../../build/overnight-stems/native-quality/scnet-short-cpu/context-0.4875-k8/summary.json)

共同区间仍为 3.9–20.8 s。与 **SCNet 1.95 s FP32 / K8 / DirectML 估计参照**比较如下；它同时改变 context、图精度与 backend，不把所有差异单独归因于 CPU，也不称为 ground truth accuracy。

| 声部 | RMS correlation | RMS relative error | Novelty correlation | Trigger F1 | 谱形 mean TV |
| --- | ---: | ---: | ---: | ---: | ---: |
| vocals | 0.9065 | 0.2668 | 0.8225 | 0.700 | 0.2265 |
| drums | 0.8904 | 0.3112 | 0.8611 | 0.800 | 0.2309 |
| bass | 0.5865 | 0.2971 | 0.7574 | 0.890 | 0.1413 |
| other | 0.8017 | 0.2753 | 0.7938 | 0.786 | 0.2187 |

与 HT K1 23-base 参照相比，vocals RMS correlation 约 0.829、drums novelty correlation 约 0.765；不同模型之间的差异更大。声音与触发是否更符合用户感知仍须试听，不能以较低 correlation 自动判定更差，或以相似强度自动判定声部独立。

**有理由保留为非默认 CPU 实验档**：该机器上能持续供给可调试四轨，GPU usage 为 0、内存较低，人声与鼓的主要活动与较长 SCNet 参照仍有一定一致性；但 bass 强度变化明显，vocals / drums trigger 也发生变化。它适合在没有可用 GPU 时供用户试听权衡，不替代默认，也不代表低端物理 CPU 已通过实时验证。0.24375 s 集显方案仍略超预算，未因这个 CPU 结果而部署。

报告现默认先选择此 CPU 候选与 SCNet 1.95 s FP32 / K8 参照，保持全部声部 A/B 同时间试听且默认暂停；通过同一页面仍可切到 HT 参照。原 GPU / Python 录音均未修改。

## 参考来源

GitHub 源码优先固定到实际核查的 revision；论文数字均保留其原实验条件。本次下载的原文缓存位于 ignored 的 `build/research/lightweight-separation/`，Native runtime 的官方资料缓存位于 `build/research/native-separation-sources/`。

[mss-code]: https://github.com/dylansechet/mss_streaming/tree/2f8ab68714dec929d5bb6a9456c230d7d4d5cb05
[demucs-code]: https://github.com/facebookresearch/demucs
[scnet-code]: https://github.com/starrytong/SCNet/tree/5d95bf96b19c3eede63248d171efeca8e3abb948
[scnet-paper]: https://arxiv.org/html/2401.13276v1
[scnet-config]: https://github.com/starrytong/SCNet/blob/5d95bf96b19c3eede63248d171efeca8e3abb948/conf/config.yaml
[scnet-native]: https://github.com/demixr/scnet-executorch/tree/89f043bb939eb8726e9875d05e480b2a007fabc0
[scnet-weight-license]: https://github.com/starrytong/SCNet/issues/35#issuecomment-4999873539
[hs-paper]: https://arxiv.org/html/2402.17701v1
[hs-community]: https://github.com/lucidrains/HS-TasNet/tree/6c8ca96f14a561654a5b0dcd1021fac4e740d49c
[hs-neutone]: https://github.com/25ohms/HS-TasNet-NeutoneFX/tree/099b3acb5516bdfd7d7420206acb4734b66a3253
[rtstt-paper]: https://arxiv.org/html/2511.13146v1
[rtstt-code]: https://github.com/Jundo26/RT-STT
[dsp-paper]: https://arxiv.org/html/2609.12201v1
[moises-paper]: https://arxiv.org/html/2510.06785v1
[moises-code]: https://github.com/crlandsc/moises-light/tree/b5e11a6c965d10625d1293450adc4dd996958ac5
[dtt-code]: https://github.com/junyuchen-cjy/DTTNet-Pytorch/tree/890a25ea4b8e0433d5e1fe5acf92a4eab781de61
[spleeter-rt]: https://github.com/james34602/SpleeterRT/tree/d818fb9ca826d31cb7dda60409f3f14e6e789597
[rtmss-code]: https://github.com/Yash-Bhake/RT-MSS/tree/279480d3cacd8e79682a8be265ac3242c444dd94
[stream-umx]: https://github.com/tommy-fox/streaming-source-separation/tree/e6fa38d901e35ae6c4cd49b5138dea4defbf1430
[umx-model]: https://github.com/sigsep/open-unmix-pytorch/blob/master/openunmix/model.py
[sevagh-onnx]: https://github.com/sevagh/demucs.onnx/tree/81fa192e6fcc88e35e887f6e6ccce91227f4e6f5
[stemsplit-onnx]: https://github.com/StemSplit/demucs-onnx/tree/85db5c80aba33f0f2bdf88034a4be6539feec85b
[demucs-cpp]: https://github.com/sevagh/demucs.cpp/tree/4edae497a114de1ccb17ac9b4a2b8fc0144714d7
[ort-cpp]: https://onnxruntime.ai/docs/get-started/with-cpp.html
[ort-cuda]: https://onnxruntime.ai/docs/execution-providers/CUDA-ExecutionProvider.html
[ort-dml]: https://onnxruntime.ai/docs/execution-providers/DirectML-ExecutionProvider.html
[ort-fp16]: https://onnxruntime.ai/docs/performance/model-optimizations/float16.html
[ort-quant]: https://onnxruntime.ai/docs/performance/model-optimizations/quantization.html
[ort-1244-release]: https://github.com/microsoft/onnxruntime/releases/tag/v1.24.4
[ort-reduced-build]: https://onnxruntime.ai/docs/build/custom.html
[blackwell-guide]: https://docs.nvidia.com/cuda/blackwell-compatibility-guide/index.html
[dml-session-keys]: https://github.com/microsoft/onnxruntime/blob/v1.24.4/onnxruntime/core/providers/dml/dml_session_options_config_keys.h
[dml-operator-source]: https://github.com/microsoft/onnxruntime/blob/v1.24.4/onnxruntime/core/providers/dml/DmlExecutionProvider/src/Operators/DmlOperator.cpp
[dml-graph-source]: https://github.com/microsoft/onnxruntime/blob/v1.24.4/onnxruntime/core/providers/dml/DmlExecutionProvider/src/DmlGraphFusionHelper.cpp
[demucs-weight-license]: https://github.com/facebookresearch/demucs/issues/508#issuecomment-1663033356
[demucs-current-license]: https://github.com/adefossez/demucs/blob/829d21890023800713e5dd231c67e43ecc06069b/README.md#license
[demucs-ht-config]: https://github.com/facebookresearch/demucs/blob/main/demucs/remote/htdemucs.yaml
[demucs-remote-files]: https://github.com/facebookresearch/demucs/blob/main/demucs/remote/files.txt
[spleeter-paper-source]: https://github.com/deezer/spleeter/blob/master/paper.md
[umx-readme]: https://github.com/sigsep/open-unmix-pytorch/blob/master/README.md
[libtorch-install]: https://github.com/pytorch/pytorch/blob/v2.11.0/docs/cpp/source/installing.rst
[torchscript-export]: https://github.com/pytorch/tutorials/blob/main/advanced_source/cpp_export.rst
[trt-operators]: https://github.com/onnx/onnx-tensorrt/blob/8f60063873ddc9cc69125c60425fb93189851f18/docs/operators.md
[nmf-doc]: https://learn.flucoma.org/reference/nmfmatch/
[nmffilter-doc]: https://learn.flucoma.org/reference/nmffilter/
[hpss-doc]: https://learn.flucoma.org/reference/hpss/
[nmf-code]: https://github.com/flucoma/flucoma-core/blob/2770434b8e93acfa4fc798367ba67184fd8146c8/include/flucoma/clients/rt/NMFMatchClient.hpp
[nmffilter-code]: https://github.com/flucoma/flucoma-core/blob/2770434b8e93acfa4fc798367ba67184fd8146c8/include/flucoma/clients/rt/NMFFilterClient.hpp
[nmf-algorithm]: https://github.com/flucoma/flucoma-core/blob/2770434b8e93acfa4fc798367ba67184fd8146c8/include/flucoma/algorithms/public/NMF.hpp
[hpss-code]: https://github.com/flucoma/flucoma-core/blob/2770434b8e93acfa4fc798367ba67184fd8146c8/include/flucoma/clients/rt/HPSSClient.hpp
[flucoma-license]: https://github.com/flucoma/flucoma-core/blob/2770434b8e93acfa4fc798367ba67184fd8146c8/LICENSE.md
[center-code]: https://github.com/audacity/audacity/blob/Audacity-3.4.2/plug-ins/vocalrediso.ny
