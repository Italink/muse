# 三个统一性能挡位

2026-11-23。Qt 和 SDK 统一使用 `LowLatency / Balanced / Quality`，界面只保留“低延迟 · 0.5 s / 平衡 · 1 s / 质量 · 2 s”。旧模型质量、资源挡位、附加上下文、CPU 线程数和慢 mask 模式不再作为公开配置。

| 内部设置 | 低延迟 | 平衡（默认） | 质量 |
| --- | --- | --- | --- |
| `StemPerformance` | `LowLatency` | `Balanced` | `Quality` |
| UI 历史长度 | 0.5 s | 1 s | 2 s |
| 实际 context frames | 21499 | 42998 | 85995 |
| 实际历史长度，约 | 0.4875 s | 0.975 s | 1.95 s |
| FP16 图 | `scnet-0.4875-fp16.onnx` | `scnet-0.975-fp16.onnx` | `scnet-1.95-fp16.onnx` |
| 每次完整分离的新音频 | 1024 frames | 2048 frames | 2048 frames |
| 处理周期，约 | 23.22 ms | 46.44 ms | 46.44 ms |
| 输入排队上限 | 60 ms | 120 ms | 120 ms |
| 附加上下文 | 0 | 0 | 0 |

UI 的 0.5 / 1 / 2 s 为简洁标识，沿用已有模型，不改写 metadata；日志保留精确 contextFrames/contextSeconds。历史是每次推理使用的已收到音频，不是固定等待时间。质量收益和实时能力仍取决于音乐与设备。

三档全部逐批完整分离，录音与试听不再引发计算模式回退。CPU 线程按可用硬件自动选择，最多四个；按需重建、Feature 订阅、缓冲复用和 overlap-verified STFT cache 始终开启。计算后端、GPU 设备与模型目录是部署配置，独立于性能选择。

映射仅在 `engine/musestems/StemPerformancePrivate.h` 定义。Qt 不复制模型与 batch 的映射，实际 modelPath/hops/contextFrames/inputQueueLimitMs 由 SDK 报告。输入超限丢弃最旧块并计数，保留正在消费的单块；上限不是端到端 deadline。输出仍最多 16 个 1024-frame packets。

## 使用与迁移

```cpp
spectrum::StemOptions options;
options.modelBundle = L"C:/MyApp/stems";
options.performance = spectrum::StemPerformance::Balanced;

spectrum::StemPatch patch;
patch.performance = spectrum::StemPerformance::LowLatency;
const auto revision = stems.configureSeparation(patch);
```

公开的 StemQuality/StemProfile/StemMode 及对应字段已移除；单模型路径覆盖改为模型目录，避免覆盖实际历史长度。Native controller 的研究调度保留用于历史实验，不作为正式 SDK 或 Qt 选项。

configureSeparation 在锁内校验并接收整组参数，返回一个 revision；相同挡位不重复更新，无效 enum 不改变已接受配置。切档重新准备模型、清旧结果并改变 generation，已有分析与音频 reader 继续有效；录音跨切档按处理段拆分。appliedRevision 不代表模型已准备完成，仍需检查 ready 与 Feature readiness。

Qt 保存 stems/performance。首次升级把旧 0.4875 s 选择映射为低延迟，旧 1.95 / 3.9 s 选择映射为质量，其余映射为平衡，然后移除旧模型选择键。普通频谱参数独立保留。正常可视化始终读取最新状态，文件独轨试听按音频 timestamp 对齐，无需额外的“优先跟手”配置。

CLI 统一为 `--stem-performance latency|balanced|quality`，部署目录用 `--stem-models`。旧 stem-model/stem-hops/stem-latency/stem-visual-hops 参数已移除。包内只生成 `Start-LowLatency.cmd / Start-Balanced.cmd / Start-Quality.cmd` 三个性能入口。

## 回归检查

覆盖无模型 Mixture 的三档切换、相同值不重置、无效值回滚；Qt 三选项与旧设置迁移；真实 DirectML 切换三个历史图，核对 context、batch、队列上限、单次 revision、柱数与订阅，并检查暂停、五轨录音和重启。Qt 测试使用临时 QSettings 与 offscreen，不操作桌面或修改用户偏好。

旧慢 mask 路线及性能测量保存在 [历史实验](fast-stem-visualization.md)，其旧接口示例与启动参数不再用于当前 SDK。
