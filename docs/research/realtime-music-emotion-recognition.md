# 实时音乐情绪识别可行性

可以实时估计正在播放的音乐所表达的情绪。建议用连续的 Valence（情绪效价，负向到正向）和 Arousal（唤醒度，平静到激昂）驱动颜色和氛围，用已有的 onset、accent 和分轨能量驱动逐拍动作。动态音乐情绪识别已有公开基准。DEAM 提供 1,802 首歌曲或片段的标注，动态标注发布频率为 2 Hz。原论文观察到标注者在曲首有一段收敛过程，因此标签频率、听众反应时间和系统延迟需要分别评估。这些标注描述听众感知到的音乐表达。 [DEAM 基准论文](https://journals.plos.org/plosone/article?id=10.1371/journal.pone.0173392) · [DEAM 使用手册](https://cvml.unige.ch/databases/DEAM/manual.pdf)

## 策略比较

| 策略 | 在 SpectrumEngine 中的用途 | 证据与取舍 |
| --- | --- | --- |
| DSP 特征回归 | 用响度、onset 密度、spectral flux、频带能量和节拍置信度建立 Arousal baseline。有训练样本时，可加入 chroma、谐波变化和音色特征回归 Valence。 | 计算便宜，适合做实验对照和 Arousal 退化路径。响度与节奏容易受母带、风格和编曲影响，Valence 应保留未知状态。DEAM 基准的低层特征包括 loudness、spectral flux、harmonic change detection 等。 [基准论文](https://journals.plos.org/plosone/article?id=10.1371/journal.pone.0173392) |
| 预训练 embedding + 回归头 | 用完整混音以 16 kHz mono 输入 MTG 的 `msd-musicnn-1` 和 `deam-msd-musicnn-2`，先验证滑窗输出。 | 官方示例从音频提取 embedding 并逐行回归，metadata 明确输出顺序为 `(valence, arousal)`，模型目录标明量表为 1–9。MusiCNN 默认 187 帧 patch，约 3 秒输入证据。官方示例对文件运行，流式复刻需验证预处理、边界与时间戳。 [官方示例](https://github.com/MTG/essentia/blob/master/src/examples/python/models/scripts/classification-heads/deam/deam-msd-musicnn-2_predictions.py) · [模型 metadata](https://essentia.upf.edu/models/classification-heads/deam/deam-msd-musicnn-2.json) · [模型目录](https://essentia.upf.edu/models.html) · [MusiCNN 输入规范](https://essentia.upf.edu/reference/std_TensorflowPredictMusiCNN.html) |
| 因果时序模型 | 若滑窗在段落转换时抖动或迟滞，用只依赖历史的 TCN 或单向 GRU，在连续标注上训练。以完整混音为基础，再做分轨特征消融。 | 能显式调整历史长度并学习两轴随时间的变化。需要处理标注对齐、歌曲级数据切分和部署成本。已有基准工作将 Valence/Arousal 轨迹建模为时间序列滤波。 [MediaEval 状态空间模型](https://ceur-ws.org/Vol-1263/mediaeval2014_submission_28.pdf) · [DEAM 基准论文](https://journals.plos.org/plosone/article?id=10.1371/journal.pone.0173392) |

MTG 官方模型目录将其发布的模型标为 CC BY-NC-SA 4.0，同时提供专有授权。原型验证可先固定权重和版本。打包或商业发布前，分别确认模型、运行库与训练数据的使用条款。 [MTG 模型许可](https://essentia.upf.edu/models.html) · [DEAM 使用手册](https://cvml.unige.ch/databases/DEAM/manual.pdf)

如果首帧延迟是主要约束，可同时试 `audioset-vggish-3` + `deam-audioset-vggish-2`。VGGish 默认使用 96 帧 patch，约 1 秒音频证据，适合评估更短窗口的质量代价。Essentia 流式 VGGish 和 MusiCNN 的默认 batch size 均为 64，设置 0 或 -1 会积攒到流结束。实时原型可先用 batch size 1，并核对图的输入形状和实际结果发布时间。 [VGGish DEAM metadata](https://essentia.upf.edu/models/classification-heads/deam/deam-audioset-vggish-2.json) · [流式 VGGish](https://essentia.upf.edu/reference/streaming_TensorflowPredictVGGish.html) · [流式 MusiCNN](https://essentia.upf.edu/reference/streaming_TensorflowPredictMusiCNN.html)

## 接入 SpectrumEngine

1. **混音分支负责情绪。** 从 `AudioSession::pcmReader()` 在 worker 上读取最近 PCM，重采样并维护只看历史的窗口。第一轮用约 3 秒历史，每 0.5–1 秒取一次最新完整 patch，独立测试算力与实际效果。已有 native stems `OrtRuntime` 可作为 C++ 部署参考，选定模型仍需验证 ONNX 导出、输入特征、输出与官方实现的数值一致性。 [Session API](../../include/spectrum/Session.h) · [PCM API](../../include/spectrum/Pcm.h) · [Native OrtRuntime](../../engine/musestems/native/OrtRuntimePrivate.h)
2. **先保持逐拍响应，再验证分轨增益。** 用 `AnalysisFrame` 的频带能量、onset、accent 和 beat 估计驱动快速变化。情绪支路可用因果 EMA 平滑连续值，首轮试 1–2 秒时间常数。后续以同一混音窗口做三组对照：混音模型、混音加 rhythm 特征、混音加 rhythm 和 stem 特征。分轨可提取 vocals 能量占比、drums onset 密度及伴奏的和声特征。按照样本时钟对齐，分轨延迟、缺失或过期时沿用混音结果。 [Realtime API](../../include/spectrum/Realtime.h) · [Stems API](../../include/spectrum/Stems.h) · [实时分离研究](realtime-source-rhythm-separation.md)
3. **按样本时钟发布结果。** 记录输入窗口结束样本、结果可读时刻和 session/epoch。采用有界的最新请求队列，跳过积压窗口。PCM discontinuity 或 epoch 变化时重置历史和平滑，丢弃旧 epoch 的返回。静音、启动窗口未满或断流时输出不可用状态。Windows loopback 的 Media Session metadata 可辅助显示曲目信息，音频连续性仍以采集流时钟为准。 [有界 Reader ADR](../adr/0001-bounded-realtime-readers.md) · [流时钟 ADR](../adr/0003-stream-scoped-analysis-clock.md) · [Media Session ADR](../adr/0004-media-session-independent-of-audio-stream.md)

## 验证与首轮决策

- 用 DEAM 的动态标签分别计算两轴的 CCC 和 RMSE，按歌曲分割训练、验证和测试集，同曲的重叠窗口放在同一组。以输入窗口结束样本对齐预测。若对标签做偏移，先用验证集估计，再同时报告原始对齐和固定偏移结果。原基准因标注收敛剔除了曲首 15 秒，应用冷启动另外用实际播放样本听评。播放曲库还应覆盖纯器乐、不同语言、慢而响、快而阴郁及段落转换。 [DEAM 基准论文](https://journals.plos.org/plosone/article?id=10.1371/journal.pone.0173392)
- 单独量三种时间。首个结果需要累积约 3 秒完整历史。稳态记录窗口结束到发布的 P50/P95，包含调度、预处理与推理。另外记录已知段落切换到可见响应的耗时，覆盖窗口记忆、更新间隔和平滑。已有分离与渲染同时开启时，再观察丢窗、CPU 和现有分析是否退化。
- 首轮保留 DSP Arousal baseline，并用混音跑预训练 Valence/Arousal 滑窗。若 Valence 对实际曲库缺乏可用性，视觉只使用 Arousal。待混音与混音加分轨在同一评估集体现改善，再决定是否引入分轨依赖。这里的窗口、更新间隔和平滑参数都是实验起点，仓库尚无本轮推理或识别质量实测。
