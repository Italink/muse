# Native 实时分轨：验证与迭代记录

开始：2026-11-15 23:15:19（Asia/Shanghai）。计划结束：2026-11-16 05:15:19。原始时间与阶段状态保存在 `build/overnight-stems/state.json`。

原计划持续验证与优化六小时。2026-11-16 03:00 用户暂停长测，随后要求继续采用快速迭代；单轮验证改为 30–60 s，验证后直接启动客户端。六小时长测没有完成，不作为本轮通过结论。本轮在本机进行，不发布 Release、不推送 Git、不终止其他应用或用户的 GPU 进程。

## 目标与参照

- Qt 客户端自身完成分轨，不依赖 Python runtime、不启动 Python 分析进程。
- GPU 可以使用；通过质量与调度选项降低持续开销，同时保留真正的 `vocals / drums / bass / other` 和可调试的独立音频。
- 原高负载实现保存在 `codex/archive-htdemucs-qt-20261115`，commit `2b73979cebe49a68246cb03f310c50dc8245a2ab`；参见 [留档说明](htdemucs-qt-checkpoint.md)。
- 算法与替代模型证据集中在 [轻量方案研究](lightweight-realtime-separation.md)。

本机为 Ryzen 9 9950X、RTX 5090 D、32 GB 显存。已有 Unreal Editor、wallpaper engine 和其他用户 GPU 工作负载；整卡利用率与功耗不能直接视为本实验的独占消耗。记录背景进程，保留此证据边界。

## 已完成的验证

### 1. Split ONNX 与原模型的数值对照

保留 3.9 s / 171990-sample context，将原模型的 STFT / iSTFT 移至 C++ FFTW，神经网络核心使用 ONNX Runtime。Python 只用于开发时导出模型。

- 原始权重：`955717e8-8726e21a.th`，SHA256 `8726e21a993978c7ba086d3872e7608d7d5bfca646ca4aca459ffda844faa8b4`。
- 导出模型初始大小：176982863 bytes，约 169 MiB。
- Split PyTorch 与原模型一致；ORT CPU waveform 最大绝对误差约 `1.57e-5`，RMSE 约 `1.89e-6`。
- MSVC 编译的 C++ / FFTW / 动态加载 ORT 路径得到相同误差量级，无 Python 进程参与。
- 单次 CPU 功能样本约 642 ms，不能据此承诺四线程 CPU 能在 23–186 ms 内持续输出。
- DirectML 首次功能样本出现严重数值异常，暂不采信它的速度或音质结果。正在隔离子图融合行为，并准备官方 CUDA 13 Runtime 作备用。

上述是固定样本的实现一致性，不能替代分轨主观音质或低端机器性能验证。详细 manifest、parity 数据与 scratch artifacts 位于 `build/overnight-stems/native-export/`。

### 2. Qt 与调度

已建立进程内 worker thread，使用有界 PCM 队列与有界输出队列。切换 Audio Stream、输入缺口、暂停或配置修改会重置 context；结果携带 generation / streamId / sourceTime，阻止过期数据重新进入画面或录音。

每次网络推理输出 `K × 1024` 个连续样本，K 可选 1 / 2 / 4 / 8。右侧额外余量为独立参数。理论网络调用频率分别约为 43.1 / 21.5 / 10.8 / 5.4 次每秒；这只是调用数推导，实际 GPU、CPU、功耗与音质变化还需测量。

整体等待包含输出块、额外余量、resampler、推理、排队及显示/试听调度。界面不将资源挡位的块长直接标成完整端到端延迟。

### 3. 基础回归

首轮构建成功，CTest 13/13 通过。新增 Streaming Resampler 检查覆盖不同输入速率、输入块划分一致性、样本时钟、声道隔离、通带电平与超声混叠抑制。既有 PCM、Session、分析器、节奏与 Qt 参数联动检查通过。

### 4. GPU 数值与真实客户端

DirectML 的严重数值偏差已定位到其 graph fusion。普通 ORT graph optimization 开关不能修复；使用 `ep.dml.disable_graph_fusion=1` 后，HT 和 SCNet 的实曲 waveform 最大误差均回到约 `1e-7`。两种模型的 Native 默认均保持关闭该融合。

HT 3.9 s / K8 的 Range 路径约 40 ms：STFT 约 6.8 ms、网络约 31.7 ms、iSTFT 约 1.5 ms。区间重建与完整重建逐 float 相同，避免每次反变换整个历史。

真实 Qt 首轮运行通过，四轨各 160 柱、五路同步录音，无输入/输出丢弃或 stale 结果；recorded mixture 与原音频对应区间逐 float 相同。后续独立 Native Qt QA 覆盖缺模型错误、完整显示四轨、柱数 160→48→160、资源挡位切换、暂停不得发布旧结果、录制与重新启用，两种模型均通过。测试发现并修复了错误状态被空 worker 状态覆盖的问题。

### 5. 资源矩阵与候选

12 项 HT Native paced 矩阵每项 40 s。在当前有其他 GPU 工作负载的桌面上，3.9 / 1.95 s 的 K1 超出实时预算；其余 10 项保持连续音频、无输入/输出丢弃。3.9 s K4 / K8 的进程 CPU 约为整机 0.76% / 0.39%；这些百分比以本机 32 logical processors 为分母，不能直接换算成低端机器的相同百分比。

SCNet Native 同样完成 CPU / DirectML 对照；模型与权重有明确 MIT 分发确认。1.95 / 3.9 s 的 FP32 K8 Range 约 32 / 48 ms。两图共享同一权重后模型数据约 43.5 MB；FP16 / F32 I/O 的两图共享包约 22.5 MB。Native DirectML runtime 的三 DLL 合计约 35.9 MB，均无需 Python。

FP16 相对同配置 FP32 的实曲 RMS envelope correlation ≥0.999989，波形 relative RMSE 约 0.21–0.30%。本轮控制量 probe 的 trigger F1 除 bass 约 0.990–0.995 外均为 1.0；它们是相对估计的一致性，不能当成 ground truth 分轨准确率。FP16 未证明稳定显著提速。旧工具的 DXGI adapter 合计为 1.95 s 的约 1107→785 MiB、3.9 s 的约 1743→1147 MiB；随后发现本机同一 NVIDIA 显卡被枚举两次，这些绝对数含重复计数，不能作为独占显存。29–34% 仅保留为同旧口径下的相对变化。新工具改为所选硬件 adapter，另记录 Windows DedicatedUsage；后者曾在轻量 FP16 运行中采到约 405 MiB，两个 API 的口径继续分别保留。

CUDA 13 Native 路径也通过数值验证，但本机当前 FP32 Range 比 DirectML 更慢，已加载 ORT / CUDA / cuDNN / cuBLAS / cuFFT 依赖约 1.37 GB，故不作为默认分发路线。CPU FP16 可加载，但 ORT 会大量提升回 FP32，不宣称 CPU half 加速；现有 CPU 档也不承诺中低端机器实时。

10 项 Native 音频质量与资源对照均保持 continuous，另有 2 个 Python K1 估计参照。共同区间 3.9–20.8 s，所有 mixture 逐 float 对齐。可双击 `build/overnight-stems/native-quality-review/review.html` 对照试听与控制量曲线，默认暂停、不自动发声。原始数值位于同目录 `report.json`。

### 6. 静音与时钟边界

静音回归用例先观察到 4 s 内仍调用网络 21 次、输出全部为零；优化后 21 次均跳过，网络调用为零，连续音频仍为精确零值。只在整个历史 context 精确为零时跳过，不对低音量音乐设阈值。HT 原始网络的零输入也已独立验证为精确零输出。

SCNet 与 HT 的“静音→音乐→静音”17 s 验证均通过，时钟连续、mixture 零误差、无丢帧，恢复音乐自动进入推理。额外修复了多 hop 加右侧余量时首个 batch 丢弃部分有效音频的问题；现在逐 hop 丢弃负 source time，保留从 source time=0 开始的合法数据。

Windows GPU Engine / GPU Process Memory 计数器已能按 PID 持续记录，补充 DXGI 的当前进程 local / nonlocal usage，避免把后台其他模型的整卡负载误算给本客户端。采样范围与时长随原始记录保存。

后续连续运行和最终打包验证继续追加。

### 7. 三十分钟压力与实际集显边界

SCNet 1.95 s FP16 Native Controller 已完成 1800.01 s，48 kHz 输入转单声道；期间 48 次切流、20 次暂停、14 次资源挡位切换。未发现恢复后同一 epoch 内的 source timestamp 缺口或非 finite 输出，队列最高 112 ms，保持有界。主动包含 K1 超预算阶段，因此存在预算丢弃；旧运行计数也包含重置清空，不能将总量全当性能溢出。当前源码已分开 reset discard 和 overflow。

工作集约 505–511 MiB、峰值约 513 MiB；harness 保存多项逐包统计数组会随样本数增加数 MiB，不能据此单独判模型泄漏。后续真实 Qt journal 不保留这些数组，用于观察长期资源趋势。

物理 AMD Radeon 集显的 SCNet 1.95 s FP16 功能样本约 0.93 s/次；相对 NVIDIA 同图的 waveform correlation 约 0.999991，relative RMSE 约 0.448%，数学路径可用，速度不满足 K8 的 186 ms 周期。极短 0.24375 s 也约 191–194 ms/次，仅为短时功能测量，未作为可靠实时默认。不能将高端独显结果泛化为所有集显。

### 8. 非默认 CPU 超轻量实验

0.4875 s FP16 / K8 在本机 CPU 4 线程完整 paced 22 s 通过，零输入/输出丢弃、source time 从 0 连续、mixture 零误差；处理 p50/p95/max 约 77.8/80.7/81.7 ms，平均约 1.12 logical cores，工作集约 216 MiB，全部 GPU adapter usage 为 0。额外 Native 2 线程功能样本约 89 ms/次，仍不能换算成低端 CPU 保证。

它相对 SCNet 1.95 s FP32 / K8 的人声/鼓/贝斯/其他 RMS correlation 约 0.906/0.890/0.587/0.802，trigger F1 约 0.700/0.800/0.890/0.786，均为估计参照而非 GT。保留为无可用 GPU 时的非默认实验档，明确存在贝斯强度与触发变化。三档共享 FP16 模型数据约 23.1 MB，只比两档增加约 626 KB。

### 9. 干净安装包

首轮候选在中文路径下通过启动：将 PATH 限为包内 bin 与 Windows，清除 Qt 开发插件路径，包内模型正常产生四轨与 160 柱；已加载模块没有 Python / Torch / Triton，Qt 未创建子进程，bin 无运行用 `.py`。安装后的 SDK consumer 也独立编译并通过 PCM / 文件 / legacy 接口检查。

包内保留模型、Native runtime、Qt、MSVC runtime、许可、源码与 SHA256 manifest；用户音乐及本机研究缓存不进入包。最新候选会随实际 Qt 长时间验证结果更新。

### 10. Qt 停顿引发的输入突发

首轮 Qt soak 在约 648 s 后主动中止以加仪表：GPU 标准档累计输入溢出 9135 frames，CPU 实验档 3615 frames；输出溢出、stale result 与 error 均为零。原 journal 和 `interrupted-summary.json` 保存在 `build/overnight-stems/qt-long-soak/`，该轮不能写成零丢帧通过。

带仪表的 GPU 标准档基线 75 s 零丢帧：推理峰值 55.3 ms，四轨分析器初始化约 11.6 ms，最大 Qt poll gap 45 ms。随后在真实 Qt 路径注入一次 180 ms 主线程停顿，稳定触发输入丢弃；观察轮丢弃 3033 frames，poll gap 195 ms，单次集中读取 8647 frames，而推理峰值约 44.3 ms。该实验确认了 Qt 消费 PCM 再集中提交的敏感路径，不能据此断言原长测每次溢出都来自同一原因。

修复包含两项有证据的调整：PCM reader 移入现有原生 worker，不增加分析子进程或新的常驻线程；输入缓冲由固定 120 ms 改为 `max(120 ms, 2 × K × 1024 / 44100 s)`，仍有界。原 120 ms 小于 K8 的 185.8 ms 周期；仪表也曾记录 167.2 ms 推理尖峰在旧上限下引发丢弃，因此仅移出 UI 尚不足以保护周期内尖峰。输出仍最多 16 hops，不靠无限排队掩盖过载。

同一 180 ms 停顿回归：GPU 标准档 12 s、CPU 实验档 30 s 均通过 `--require-continuous`，输入、输出和 transport 丢弃均为零；实际 poll gap 分别约 187 / 193 ms。保留 `maxInferenceMs`、`maxInputQueueMs`、`maxPollGapMs`、`maxPcmDrainFrames` 供后续诊断。后续 Qt 轮换观察在用户暂停时已有 4985.5 s 状态样本，完成 27 次模式切换，输入 / 输出 / transport / stale 均为零；这是约 83 分钟的观察，不是完成原计划时长。

### 11. 受限 CPU 调度补充

最终客户端另以 `ProcessorAffinity=0x3` 只允许两个 logical processors，0.4875 s CPU / K8 / 160 柱无声循环运行 90 s，正常退出，输入 / 输出 / transport / stale 均为零。89 个有效一秒状态样本的推理 p50 / p95 为 147.1 / 159.5 ms，累计单次峰值 196.3 ms，队列峰值 199.2 ms；计数器工作集峰值约 266.6 MiB，DedicatedUsage 为零。此为本机进程的调度约束试验，不是低端硬件模拟，更不能推导任意旧 CPU 的实时保证。它也说明 CPU 实验档接近预算时需要尖峰缓冲，而不能以平均耗时替代余量判断。

### 12. CPU 中间质量档

补查 0.975 s 历史作为 0.4875 / 1.95 s 之间的候选，全部使用 CPU 4 线程、K8。FP32 / FP16 各 35 s 及交错追加各 30 s，四轮连续性检查通过，源时钟起点为 0，mixture 逐样本误差为 0，无输入 / 输出丢弃或意外 gap。单次处理 p95 范围约 127–143 ms；复测中 FP32 / FP16 均出现超出 185.8 ms 周期的尖峰，最大分别约 266.5 / 344.3 ms，由队列吸收，不能宣称每次均满足 deadline，也不能将尖峰归因于精度。

同曲段、同源时间的非 GT 对照中，bass RMS correlation 相对 1.95 s 参照由约 0.586 提高至 0.844，positive spectral novelty correlation 由 0.757 提高至 0.922；bass trigger F1 则由 0.890 略降至 0.873 / 0.869。人声 trigger F1 由 0.700 提高至 0.850。它说明曲线更接近该参照，不能当成真实分离准确率或全面改善。

紧凑四档共用 FP16 blob，总 payload 为 23,760,332 bytes，只比三档增加 632,823 bytes，原三图及 blob 哈希不变。0.975 s FP32 的独立权重会增加约 42.7 MB，保留作研究对照；选择 FP16 紧凑变体的理由是包体和权重复用，并非 CPU 提速。Native slice parity 的 maxAbs 均为 0。原始证据保存在 `build/overnight-stems/cpu-mid-context/`。

0.975 s FP16 / CPU / K8 / 160 柱实际客户端于 18:12:51 UTC 启动，在用户暂停时有 2863 s 状态样本，累计输入 overflow 为 7665 frames，输出 / transport / stale 均为零；首次输入 overflow 出现在 18:59:24 UTC，保留原始记录，不能记成零丢帧通过。CPU 两个短历史档均为非默认实验选项，标准 GPU 默认保持 1.95 s FP16。

在主长测的 CPU 阶段补做 0.975 s FP16 的 DirectML 功能样本，与同一输入的 Native CPU range 输出比较，waveform correlation 约 0.9999975、relative RMSE 约 0.227%，全部 finite。该结果仅为同图跨 provider 的一个样本，不是 GT 或持续吞吐保证；保持禁用 DML graph fusion。

## 重现实验入口

### CPU mixed INT8 补查

ORT 1.24.4 支持 LSTM / MatMul 的 dynamic quantization。本轮只量化 12 个 LSTM 和 12 个 learned linear MatMul，保留 DFT、Conv 与外部 I/O 的 FP32，使用 per-channel QInt8、`reduce_range=False`。这是 mixed INT8 / FP32，不是全 INT8 网络。官方依据见 [ORT quantization](https://onnxruntime.ai/docs/performance/model-optimizations/quantization.html)与固定版本的 [LSTM quantizer](https://github.com/microsoft/onnxruntime/blob/v1.24.4/onnxruntime/python/tools/quantization/operators/lstm.py)。

Native 固定输入测量中，0.975 s 处理 p50 从 122.0 ms 降至 94.5 ms；35 s 连续实曲中 p95 为 104.5 ms、约 1.39 logical cores，mixture 误差与 drop / gap 均为零。同 context F32 非 GT 对照的各轨 RMS correlation ≥0.99857，waveform relative RMSE 为 2.33%–3.58%；精确零、低电平与静音后恢复均通过。另一个 F32 对照首轮出现过 15104 frames 输入丢弃，独立复跑通过，失败原始证据保留，不用于证明量化更稳定。

独立实际 Qt INT8 观察在用户暂停时有 221 s 状态样本，累计输入 overflow 408 frames，其余输出 / transport / stale 为零；首次 overflow 为 18:59:28 UTC。该候选继续留在独立研究目录，未替换默认四档。冻结模型 SHA256 为 `837e9d461444af9bf7bf932ac9c24b03453817147aa446832e5ff16e1346dd5f`，F32 I/O 与 CPU-only / quantization metadata 明确保留。完整实验、脚本、官方来源快照和失败记录见 `build/overnight-stems/cpu-int8-trial/`。

本机支持 AVX512 / VNNI，未验证旧 AVX2 CPU。官方指出非 VNNI 的部分 U8S8 路径可能出现 saturation，需要另测 `reduce_range` 等配置；不能把本机收益直接换算成低端机器保证。

### 快速迭代验收

恢复工作后，新构建执行 30.036 s Qt 验证，包含 GPU 轻量 / GPU 标准 / CPU 0.975 s 三次模式切换、180 ms 主线程停顿，以及启动、缺失模型错误、160→48→160 柱数联动、暂停、五路录制和重启检查；`--require-continuous` 通过。当前以这类 30–60 s 验证作为改动后的反馈，长时间观察保留为独立证据。

- `docs/research/experiments/htdemucs-cadence.py`：开发用 PyTorch 调度对照，paced K=1/2/4/8、音频与边界差异、整卡 telemetry。K=1 只是估计参照，不是 ground truth。
- `SpectrumStemCheck`：仅开发构建的 C++ paced controller harness，记录推理、排队、延迟、时钟对齐、输入/输出丢弃、进程 CPU 和内存。支持周期性切流、暂停与资源挡位切换，不安装到用户包。
- `docs/research/experiments/native-qt-soak-summary.py`：按模型汇总实际 Qt JSONL 与 PID resource counters，区分重置后的累计计数；一秒采样分位数不冒充逐次推理分布。
- Qt `--stem-log`：真实客户端每秒状态快照；`--record-stems` 输出四轨与对应 mixture，保留事件时间。

### 低延迟优先的后续迭代

用户进一步要求节奏尽可能跟手，本轮停止小时级观察，改为短时命令行 / Qt offscreen 反馈，并遵守“不控制电脑”：不执行桌面自动化，不自动启动、关闭或切换可见客户端。

**默认 K2 + latest visual。** 每批 2 × 1024 / 44100 = 46.44 ms，附加上下文为零。Qt 不再逐帧回放旧 batch，而是显示最新分轨分析结果；最近相邻两个 hop 的柱高取最大值，降低短重音在抽帧时遗漏的机会。节奏统计与五路录音仍处理所有音频。独轨试听时自动恢复 timestamp-paced 画面，以保持音频对齐。`visualSourceEndTime` 必须与最新 `sourceEndTime` 一致的回归先失败、后通过；新增 `lowLatencyVisual`、`batchDurationMs`、`additionalContextMs` 状态字段。

同代码、同输入、K2，各 8 s 的 offscreen A/B：paced 的软件 `visualLagMs` p50 / p95 / max 为 88.12 / 93.92 / 99.73 ms；latest 为 69.34 / 80.95 / 86.76 ms。各 7 个有效一秒样本，输入与输出丢弃均为零。这是软件音频时钟与已发布画面的差值，不含声卡、屏幕的物理延迟，不是完整端到端测量。原始证据为 `build/overnight-stems/latency-paired-paced/` 与 `latency-paired-latest/`。

不直接将 K1 设为默认：固定输入各 12 次短测中，0.4875 s FP16 / K1 的处理 p50 / p95 / max 为 22.07 / 27.70 / 28.26 ms，5/12 次超过 23.22 ms 预算；1.95 s FP16 / K2 为 37.66 / 40.89 / 41.84 ms，0/12 次超过 46.44 ms。背景有用户 GPU 任务，样本仅用于本机挡位选择；K1 保留为激进选项。原始记录为 `build/overnight-stems/latency-short/`。

**Qt demo 默认 response=8。** 纯 C++ 的分析器探针使用 160 bands、adapt=false、hop256，在 0.3 s 开始输入正弦，统计达到稳态高度一半的时间：

| 频率 | response=1 | response=4 | response=8 |
| --- | ---: | ---: | ---: |
| 40 Hz | 77.32 ms | 25.08 ms | 13.47 ms |
| 80 Hz | 65.71 ms | 25.08 ms | 13.47 ms |
| 220 Hz | 42.49 ms | 19.27 ms | 13.47 ms |

最长分析窗约从 146.3 ms 缩至 22.45 ms，代价是低频分辨率下降。这里只测几个纯音，不能当作音乐 GT，也没有把两组独立实验的收益相加冒充实测。Qt 构造、CLI、恢复默认按钮使用同一工厂值；SDK `AnalysisConfig` 默认仍为 1。恢复默认回归在修复前失败，修复后基础 CTest 13/13 通过，36.77 s。探针源码与结果为 `latency-short/response-probe.cpp` / `.json`。

### CPU mixed INT8 与最终六档模型

前述 full-range INT8 是历史实验；当前候选采用 ORT `reduce_range=True`，只量化 LSTM 与 learned linear MatMul。官方说明部分旧 x86 U8S8 kernel 可能发生 16-bit saturation，`reduce_range` 是建议之一；参见 [ORT quantization](https://onnxruntime.ai/docs/performance/model-optimizations/quantization.html)与 [固定版本 quantizer](https://github.com/microsoft/onnxruntime/blob/v1.24.4/onnxruntime/python/tools/quantization/quant_utils.py)。实际 36 组权重在 [-64,64]、zero point=0，`2 × 255 × 64 = 32640` 满足该两项乘加的范围。此论证不代表整个 separator 无误差，也没有完成真实旧 AVX2 机器验收。

新增 0.4875 / 0.975 s CPU mixed INT8，分别自动 CPU / K4、CPU / K8；GPU provider 对这两个模型禁用。离开预设恢复进入前后端与挡位，并保留显式 CPU 请求；显式 CLI `--stem-hops` 在预设后仍可覆盖。新增 CPU 线程自动 / 1 / 2 / 4，自动按进程可用逻辑处理器最多选四个，实际值写入状态。原生推理仍为同一 Qt 进程，无 Python service。

短线程对照共 10.70 s：0.975 s INT8 的 1 / 2 / 4 线程处理 p50 为 173.08 / 129.99 / 108.20 ms，1 线程 1/8 次超过 K8 预算，2 / 4 线程未超过；减少线程并不保证更低延迟。实际 Qt 2 / 4 线程各 6 s 曾零 drop 通过，随后并行重载下捕获过 drop，失败记录保留，不能宣称所有 CPU 档稳定。线程限制也不模拟低端硬件。详细数据见 `build/overnight-stems/cpu-thread-short/`、`cpu-int8-compatible/`。

最终 bundle 为四个 FP16 历史档（0.4875 / 0.975 / 1.95 / 3.9 s）与两个 CPU mixed INT8，共六图、两个 external weights blob，模型 payload 41,041,219 bytes。INT8 两图共享数据，新增第二档只增加 702,554 bytes。Native 原图与 bundle 的输出逐 float 误差为零；FP16 四图原哈希不变。候选目录 `build/overnight-stems/scnet-export/bundle-low-latency-native/`，许可与 provenance 由 manifest 记录。它不包含 HT 权重。

### 干净候选包核对

新包：`build/overnight-stems/客户端验证/spectrumengine-windows-x64-2e41fdc-20261116-040153.zip`，126,387,889 bytes，SHA256 `0121B99B643FDD9D2FF2D1DF289DAE4D4A2128DD842B4B4B81EC3AF419251A71`。通过标准 `tools/package.ps1 -SkipBuild` 从 install 规则生成，未复制旧 app 目录，源码 zip 与许可同包保留。

对六个图和两个 blob 逐文件核对 hash；`bin/` 无 Python 文件和 HT 图。单独子进程环境将 PATH 限制为 package/bin 与 Windows，Qt 插件来自包内，10 s `-platform offscreen --silent` 使用真实音乐输入，自行正常退出。采样到的 Qt DLL 全部来自包内，无 Python / Torch / Triton 模块，无分析子进程。默认 K2 / latest visual，最新 source time 与显示 source time 一致，6 个有效一秒样本的输入 / 输出 / transport 丢弃均为零；软件画面落后量 p50 / p95 / max 为 40.09 / 74.92 / 74.92 ms。样本很短且有后台负载，不替代完整音乐 / 设备矩阵或长期 tail 检查，也不能与先前不同轮次直接归因比较。

审计脚本和原始模块 / 状态 / JSON 证据：`build/overnight-stems/clean-package-check.ps1` 与 `clean-package-check/`。此外，最终 CPU 预设策略检查以 `--policy-only` 通过，未以负载性能断言代替设置恢复功能。以上均为命令行和 offscreen 工作，没有启动可见窗口或操作用户桌面。

### 用户反馈后的谱形回退与混音链路纠正

用户反馈频谱峰明显摊宽、延迟感强；截图确认是 48 kHz / 1024 柱的系统输出混音页，变窗响应为 8。先前对分轨软件时钟的测量不能用来回答这条混音链路的跟手程度。混音页不经过 ONNX 推理、分轨 batch 或 latest visual 的两帧峰值合并；本次不把分轨挡位优化作为混音修复。

回归直接使用真正的 `SpectrumAnalyzer` 与 Qt demo 默认工厂，固定纯音、adapt=false、1 s 稳态，统计大于等于峰顶一半的柱数。初始 44.1 kHz / 160 柱用例失败：80 Hz 的原默认 1 为 7 根，错误默认 8 为 31 根；220 Hz 为 4 → 11 根。恢复默认 1 后，增加与用户相同的 48 kHz / 1024 柱覆盖，结果如下：

| 48 kHz / 1024 柱 | response=1 | response=2 | response=4 | response=8 |
| --- | ---: | ---: | ---: | ---: |
| 80 Hz 半高宽 | 26 | 50 | 100 | 201 |
| 220 Hz 半高宽 | 10 | 20 | 37 | 71 |
| 1000 Hz 半高宽 | 5 | 6 | 10 | 17 |

该回退恢复原谱形，没有改变 `peakWidth=1.5`、柱间距或 SDK DSP 算法。Qt 构造、CLI 与恢复默认按钮统一回到 response=1；新增 160 / 1024 柱、三种纯音的默认谱形回归，并检查启动 / reset 值。原 SDK 频谱 oracle、Qt effects、Qt startup 共 3/3 通过，9.61 s。`latency-short/shape-regression.cpp` 与 `shape-regression-green.txt` 保留探针及数据。

延迟方面，将 Qt 刷新改为 `Qt::PreciseTimer`，按屏幕刷新率选择 8–16 ms 周期，上限约 120 Hz，普通 60 Hz 屏幕维持原周期；仅减少界面刷新等待，不宣称消除低频观察窗的时间响应。状态行把“分析耗时”明确为“计算耗时”，并显示实际观察窗范围，避免把单次计算时间当作响应延迟。没有测量用户声卡与屏幕的物理端到端延迟，尚不能宣称其主观延迟已解决。response=1 的低频观察窗响应限制仍存在，不再以显著牺牲谱形换取默认数值改善。

此前 response=8 的包及测量保留为历史，不覆盖或改写原始记录。该修复没有启动可见窗口或操作用户桌面。

## 当前状态

长测及资源监控均已停止，日志完整保留，六小时目标未完成。后续按用户要求默认调整为约 1 s（0.975 s）FP16 / K2 / latest visual / response=1，并加入经 overlap 验证的原始 STFT 复用。六图与权重内容不变，尾部输出 Slice 因没有稳定性能收益而留研究。具体进程 GPU、内存、计时与质量边界见[约 1 s 优化记录](scnet-one-second-optimization.md)。CPU 短历史档保留实验标记。混音频谱保留原默认谱形；用户所感知的物理延迟尚未验收。后续以短反馈迭代，不将长测作为调试前置条件。用户明确禁止桌面控制，候选仅提供文件路径供用户自行启动。
