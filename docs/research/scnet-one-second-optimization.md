# SCNet 约 1 s 历史与数据路径优化

日期：2026-11-16。用户要求继续降低分轨延迟及 GPU 占用，允许缩短到约 1 s 历史。全程仅代码、命令行与 Qt offscreen，没有桌面操作或可见客户端启动。本轮没有重新开启长测，也不表示此前六小时目标已完成。

## 本轮采用的改动

1. GPU 新默认选择已有的 `scnet-0.975-fp16.onnx`，实际历史 42,998 / 44,100 ≈ 0.975 s，输入 STFT 从 1.95 s 的 86 帧降到 44 帧。沿用 K2 / 46.44 ms 每批、零附加上下文、latest visual。保存过的手选模型继续保留，包内 `Start-1s-LowLatency.cmd` 用显式参数进入新组合；该启动器不由 agent 执行。
2. 复用经完整 PCM overlap 验证的原始 STFT。仅当 count 是 hop 整数倍、新 prefix 与旧 suffix 逐字节一致时，才复用不接触反射或右侧 padding 的帧。1 s / K2 每声道复用 36 / 44 帧；只计算 8 个边界/新增帧。全窗 normalization 与 SCNet NN 仍完整运行，缓存失配直接完整重算。
3. 界面及状态新增实际 `contextFrames / contextSeconds`，显示真实已加载历史，减少模型名称与实际长度之间的猜测。

`response=1`、`peakWidth=1.5`、柱数配置和混音 DSP 不改。本轮优化作用于四轨路径，不将分轨软件时钟指标当作混音页或物理端到端延迟。

## 短时实曲与进程 GPU 观察

本机 RTX 5090 D / Ryzen 9950X、ORT 1.24.4 / DirectML 1.15.4。同一 44.1 kHz stereo 曲段逐块实时输入，每项 8 s，顺序运行；以同一构建的 1.95 s / 关闭 FFT cache 作为参照。模型加载、warmup 不进入 Controller 的处理/CPU 分布。后台用户负载不受控制，不把结果泛化为中低端硬件保证。

GPU 为 Windows **当前 PID 的最大 GPU Engine formatted utilization**，不是整卡 utilization 或各 engine 相加。取运行开始 2 s 后的一秒样本；首次 WMI 初始化导致首个参照只获得 3 个有效样本，所以又补一项参照复测，其余各 6 个。Dedicated 为该 PID 样本峰值，MiB；不与 DXGI local usage 混称。

| 方案 | 处理 p50 / p95 ms | 进程 GPU Engine 中位 | Dedicated 峰值 MiB | CPU logical cores | 输入/输出 drop、gap |
| --- | ---: | ---: | ---: | ---: | --- |
| 1.95 s / K2 / 无 cache | 27.69 / 34.19 | 23%（3 样本） | 403.28 | 0.56 | 全 0 |
| 0.975 s / K2 / cache | 20.06 / 23.33 | 14.5%（6 样本） | 309.59 | 0.43 | 全 0 |
| 0.975 s / K2 / cache / tail20 | 18.61 / 23.66 | 16%（6 样本） | 312.74 | 0.42 | 全 0 |
| 0.975 s / K1 / cache | 19.76 / 24.65 | 32.5%（6 样本） | 314.81 | 0.79 | 全 0 |
| 1.95 s / K2 / 无 cache，复测 | 34.29 / 49.59 | 23%（6 样本） | 405.46 | 0.63 | 全 0 |

K2 输出包携带相同 batch 推理耗时，所以表内分位数是 per-output-packet，342 包约为 171 次实际推理，不能称 342 个独立耗时样本。原始 report 同时保留 inferenceCount。输入/输出为零丢弃不等于所有调用都满足 deadline：复测参照 p95 超过 46.44 ms；K1 p95 也超过 23.22 ms，短时尖峰由有界队列吸收。

Controller 软件 lag p50 / p95 在两次参照约为 46.44 / 69.66 ms 与更高负载下的变化；1 s / K2 为 34.83 / 52.24 ms，K1 为 17.41 / 29.02 ms。该 lag 仅指已输入音频时间与分轨输出时间之差，既不是 Qt 绘制时间，也不包括观察窗、声卡和屏幕延迟。

因此默认选择 **1 s / K2**：本轮同时减少计算、GPU 利用率、显存和 CPU 工作。K1 更低等待但增加每秒 NN 调用，在本机实际 GPU 占用超过 1.95 s / K2 参照，保留为用户手动选择。短样本及背景负载导致处理 p50 波动，表中不以不同轮次相减断言单项机制收益。

原始数据：`build/overnight-stems/one-second-data/resource-*/`、`resource-report.json`；监督命令与聚合在 `resource-short.ps1` / `summarize.py`。四项对照合计 32 s 音频，另补 8 s 参照，不运行小时级观察。

## FFT cache 的隔离对照与正确性

两个相同 1 s 图在同一进程预加载，以相同移动窗口输入，交替先后顺序，4 次 warmup、16 对正式样本。缓存前后输出逐 float 相同。STFT p50 **2.234 → 1.272 ms**，computed / reused 由 88 / 0 变为 16 / 72（stereo）；总处理 p50 **21.533 → 21.223 ms**。GPU 核心耗时波动抵消了部分 CPU 阶段收益，不把约 43% 的 STFT 降幅宣称为整体处理或 GPU 降幅。

`SpectrumScnetStreamCheck --mode parity` 在 CPU 与 DirectML 分别覆盖全部 K1/2/4/8 × margin0/3/7、5 种连续 shift、K 改变、断流后失配回退及不受支持 Range 的明确拒绝；每个输出差异 maxAbs=0，全部 finite。边界证明、`memcmp` 与升序拷贝不覆盖来源的论证见[数据路径研究](scnet-one-second-data-path.md)。

新测试为真实 Native 模型对照，不只模拟缓存字段。Qt offscreen 使用 1 s 图通过启动、缺失模型错误、160→48→160 柱数联动、资源挡位、暂停、五路录制与重启，再采样 8.029 s，最新显示时钟校验及 `--require-continuous` 通过。

## 未默认采用的 tail20

开发导出图只暴露全局 STFT 帧 24–43，可覆盖现有全部 K / margin。请求的 float32 输出由 5,769,984 降至 2,622,720 bytes，减少 54.55%。Native loader 明确校验 output offset / frame count；warmup 改用末端 Range，不伪装成整段输出。

实际 ORT profiling 证实 `StreamOutputTail` 分配给 `DmlExecutionProvider`，不是 CPU Slice；CPU 与 DML 的全图/裁剪图输出均逐 float 相同。但同进程交错对照的总处理 p50 为完整输出 21.031 ms、tail20 21.263 ms；实曲 GPU 16% 也没有优于完整图 14.5%。因此**没有证据称它稳定提速或更省 GPU，本轮不把该图加入用户包**。兼容代码、导出脚本及研究 artifact 保留，不能将输出字节减少量冒充 NN 运算减少量。

开发脚本为 `docs/research/experiments/scnet-stream-output.py`，只在开发环境使用 Python。用户包仍为 C++ / Native ORT，无 Python runtime 或后台分析服务。

## 质量和复现边界

1 s 使用此前验证过且未改 hash 的 0.975 s FP16 图，本轮 cache 不改变其输出。缩短历史可能改变 bass、vocals 的活动曲线或独轨听感；已有单曲非 GT 质量对照见 `cpu-mid-context/report.md` 及[既有验证记录](native-stems-overnight.md)，不能据计时宣称与 1.95 / 3.9 s 同质量。

模型 bundle 保留原六图、两个共享 blob 与许可，payload 41,041,219 bytes；不包含 tail20 或 HT 图。保存的模型选择可能覆盖新默认，可使用包内启动器或界面的“SCNet · 1 s 低延迟 FP16”明确选择；状态应显示约 0.98 s 历史。
