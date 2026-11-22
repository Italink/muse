# 实时分轨缓冲与内存优化

日期：2026-11-23。此次优化保持公开接口、采样时钟、模型质量和批次挡位语义，集中减少 CPU 数据搬移、无效数组复制与逐块堆分配。

## 结果交换

原 `FrameExchange` 每个实例将全部交换槽位内嵌为最大 2048 柱与 256 条事件的完整 snapshot。即使仅订阅 Level，单个实例也接近 1.9 MiB，发布时还会复制未使用的频谱与事件数组。

现在保留固定大小的 producer snapshot，交换槽位分成 header 与有效 payload，只复制 `bands/eventCount` 指定的部分。Stems 使用 compact 模式：交换槽位的频谱与事件 payload 按实际需求增长，未使用槽位不分配这些数组。普通 AudioAnalyzer / AudioSession 使用预分配模式，构造时为最大 payload 预留空间，保留稳态音频线程无 C++ new/delete 的约束。

reader 容量、最新状态、有界事件历史、慢读者丢失计数及 metadata 的引用生命周期保持原语义。compact 模式在首次使用、柱数增加或事件历史增长时允许分配，不能据此声称整个 StemAnalyzer 全程零分配；容量达到当前需求后复用。交换池仍有固定槽位上限，payload 受最大柱数与事件容量约束。

## 音频与输入队列

- 音频订阅使用每声部共享的 16-block Ring Buffer。每个 reader 有独立游标与累计丢块数，新 reader 从创建位置开始。慢读者只影响自己的丢失计数；清队列保留既有溢出计数，并通过 generation 表示处理段变化。
- producer 直接填写预分配的音频槽位，取消逐块 `make_shared<StemAudioBlock>`、每个 reader 的 deque，以及每次发布时临时建立的 reader 列表。音频订阅仍使用短 mutex，不承诺硬实时回调安全。
- 原生模型 controller 的输入/输出改为复用槽位的环形队列，输出在槽位中直接生成。输入只存单/双声道有效 PCM，不再为每个待处理块复制八声道数组。输入突发超过已有容量时扩容，继续遵守原有按音频时间丢旧块的上限；输出上限仍为 16 hops。停止后释放 controller 队列存储。
- 音频共享 Ring Buffer 在最后一个 reader 与临时 producer 引用释放后销毁，不为未订阅声部永久持有音频块池。

## 重采样与待处理数据

重采样 FIR 输入与待处理 stereo PCM 使用镜像 Ring Buffer，消费数据只移动游标，不再从 vector 头部 erase。镜像让滤波窗口连续，不必在每个 tap 中处理回绕；正常小块输入下保留较短的 FIR 历史。

重采样输出一次计算所需长度并 resize，避免每个 sample 的 push_back 与容量判断。x64 使用 SSE2 并行处理左右声道，保留原来的 float 乘积与 double 累加顺序；相同采样率配置恢复时复用 FIR 系数，不重复执行整张系数表的三角函数计算。

模型输入仍使用连续 planar context 和 memmove，保留已有 STFT overlap 的逐字节校验。默认 K2 每秒搬移的 context 约 6.7 MiB；将其直接改为镜像 planar buffer 会额外占用同量 PCM 存储并涉及模型读取方式，此次优先优化实际内存占用更大的结果交换与持续产生分配的队列。历史 context 并非等待队列，未增加缓冲时长。

## 本机测量

Windows x64 / MSVC Release，沿用当前构建优化。微基准运行三次，表中为耗时中位数。分配量通过 C++ new/new[] 计数，包含构造与 64 次预热，是请求分配的累计字节，不是进程 RSS 或 ORT / GPU 的总内存。结果交换采用单个 reader、空事件历史；事件增长、多读者和高柱数下的容量会相应增加。

| 场景 | 优化前 | 优化后 |
| --- | ---: | ---: |
| Level 交换实例构造及预热分配 | 1,975,200 B | 34,464 B |
| 160 柱交换实例构造及预热分配 | 2,008,046 B | 74,990 B |
| Level 发布与读取 30,000 次 | 20.77 ms | 7.06 ms |
| 160 柱发布与读取 30,000 次 | 21.58 ms | 7.67 ms |
| 16 s stereo，48 kHz → 44.1 kHz 重采样 | 27.35 ms | 17.10 ms |
| 3,000 个音频块、4 个 reader 的逐块分配 | 3,008 次，25,008,320 B | 0 次，0 B |

结果交换对应 CPU cycles 约下降 64–65%，重采样约下降 37%。cycles 来自 `QueryThreadCycleTime`，不是硬件 retired-instruction 计数。音频微基准用于核对分配，旧路径省略了 mutex，不能用该项墙时直接推断实际播放性能。以上均是局部路径收益，不能当作整机 CPU 或 GPU 占用的相同比例降幅。

## 验证与复现

- CTest 16/16 通过，46.42 s；原频谱 oracle、节奏、配置、PCM、并发 reader、稳态分配检查继续通过。
- 新缓冲回归覆盖 ring 回绕、扩容、槽位复用、独立音频读者的溢出、清空与关闭、并发样本完整性，以及 compact snapshot 在 16 / 160 / 2048 柱和 16 个读者之间切换。
- 旧/新重采样对照覆盖 8 / 32 / 48 / 96 / 192 kHz、随机分块、左右声道与相同配置重置，共 881,228 个样本值，maxAbs=0。
- 真实 DirectML controller 在 48 kHz 输入、K2 下各运行 4 s，输入/输出 drop 与 gap 为 0；五路 2 s FLOAT WAV 共 882,000 个样本值，优化前后 maxAbs=0。
- Qt offscreen 综合检查覆盖按需切换、柱数、暂停、录音与重启，另 4.046 s K2 检查 latest visual 与 continuous 均通过。公共 SDK 的真实人声、鼓、派生伴奏读取检查通过。

微基准命令：

```powershell
cmake --build build/windows-msvc-release --target SpectrumStemBufferBenchmark --parallel 4
& build/windows-msvc-release/tests/SpectrumStemBufferBenchmark.exe
ctest --test-dir build/windows-msvc-release -R 'spectrum.stems.(buffers|resampler|demand)' --output-on-failure
```

基准源码为 `tests/stem-buffer-benchmark.cpp`；原始本机证据位于 ignored 的 `build/buffer-optimization/`，包括 before/after/comparison JSON、旧/新样本对照与 Qt 状态。没有恢复长时间 soak，也未操作可见桌面客户端。

## 后续：STFT 输入路径

同日继续检查剩余瓶颈：4 s 实曲样本中，单批处理 p50 约 25 ms，NN core 约 22.84 ms，STFT 约 1.34 ms，iSTFT 约 0.80 ms。core 占比接近九成，外围优化的总收益因此有限。

`NativeScnet` 进一步将复用频谱的逐 frame / strided-bin 复制改为每个 plane/bin row 的连续 memmove；先搬移所有可复用区间，再重新计算边界。复用范围、PCM overlap 的 memcmp 校验及浮点计算顺序保持原契约。centered STFT 的访问范围最多越界半个 FFT，且 metadata 要求 context 不小于 FFT，因此边界映射只需一次 reflect，取消每个输入 sample 的整数取模。

相同 0.975 s 图、K2、DirectML、4 次 warmup 与 12 对正式样本，复用路径 STFT p50 从 1.314 ms 降到 1.037 ms；反向先后次序复测为 1.212 → 0.948 ms，约降低 21–22%。这只证明本机该前处理路径变快。

| 轮次 | 旧版 STFT / core / 总处理 p50 | 新版 STFT / core / 总处理 p50 |
| --- | --- | --- |
| 首轮 | 1.314 / 21.472 / 23.475 ms | 1.037 / 23.729 / 25.480 ms |
| 反向复测 | 1.212 / 18.677 / 20.803 ms | 0.948 / 19.121 / 20.846 ms |

GPU core 波动覆盖了约 0.27 ms 的 CPU 收益，**没有取得稳定总处理提速或 GPU 占用下降的证据**。没有启用曾产生数值错误的 DML graph fusion，没有因该结果改变质量与批次默认值。

CPU / DirectML 的全部 K1/2/4/8 × margin0/3/7、连续 shift、断流、范围拒绝与单声部重建检查通过；0.4875 / 1.95 s 图补做 cache 与完整计算对照。48 kHz 输入五路 2 s 音频相对上一轮逐样本 maxAbs=0，连续性检查零 drop / gap，公共 SDK 按需特征与音频读取通过。证据在 `build/scnet-input-optimization/`。
