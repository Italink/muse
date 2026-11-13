# 正式引擎性能优化

日期：2026-11-12。范围为正式 `SpectrumAnalyzer`、`AudioSession` 与 QtDemo；默认效果继续使用已确认的“变窗 · 重叠覆盖”。

## 实现与取舍

| 层面 | 已实现的优化 | 约束与取舍 |
| --- | --- | --- |
| 执行路径 | 热路径回调使用 template，移除逐块 `std::function` 类型擦除；mono/stereo 使用固定声道展开 | 不增加工作线程，不改变 PCM 顺序或取消检查粒度 |
| SIMD | AVX2 同时计算四个独立频带的 double Goertzel recurrence，分别累计各声道功率 | 每条 lane 保留原计算顺序；最后不足四带时只写有效结果 |
| CPU 兼容 | 构造时检查 CPUID、OSXSAVE 与 XCR0；不满足时使用 scalar | `/arch:AVX2` 只作用于独立 object target，该 target 禁用 IPO，兼容路径保持独立 |
| 历史访问 | 镜像 ring buffer 提供连续观察窗，内循环不再逐样本取模 | 每声道历史由 32 KiB 增至 64 KiB，用有界内存换取连续读取 |
| 系数与缓存 | 相同长度的 Hann window 共享；SIMD 窗系数按四带交错并以 32 bytes 对齐；仅遍历非零频率邻域 | 不同长度的 SIMD 窗在前部补零，保持因果窗对齐；补零会有少量额外运算和存储 |
| 内存复用 | `push()` 使用既有缓冲；增加 `snapshot(destination)`；会话和 Qt 复用快照向量；WASAPI 按设备 buffer 预分配 | 构造、reset、效果布局调整及首次快照允许分配；原有按值返回接口继续可用 |
| 捕获转换 | packed float32 packet 使用 `memcpy`，静音使用批量填零，其余 PCM 格式保留转换路径 | NaN/Inf 与越界值仍统一由分析器清理，packet 在释放前复制 |
| 静音 | 完整历史精确为零时跳过 FFT/Goertzel，仍推进时钟和基础谱体回落 | 不按响度阈值跳过微弱音乐；历史中仍有非零样本时继续完整分析 |
| 绘制 | 谱高与频率未变化时不重绘频谱区域 | 音频处理和会话状态继续推进 |
| 编译链接 | Release 启用 intrinsics、代码/常量分节与合并、无引用代码裁剪，以及编译器支持时的 IPO/LTCG | 保留 `/fp:precise` 和 double，不启用 fast-math，不全局要求 AVX2 |

上述缓存布局旨在减少冗余存储和不连续访问；本轮未使用硬件 cache-miss counters，不将分析耗时下降全部归因于 cache 命中率。

## 同机测量

环境：Windows x64、AMD Ryzen 9 9950X、MSVC 19.44、Ninja、Release。输入为 30 秒确定性 stereo PCM；生成输入、构造分析器和 oracle 不计入计时。每 256 samples 提交一次，hop P95 包含 `push()` 开销。RTF 为分析耗时 / 音频时长，越低越快。

| 输入 | 本轮最初耗时 | 最终 AVX2 耗时 | 耗时降低 | 最终 hop P95 | RTF |
| --- | --- | --- | --- | --- | --- |
| 44100 Hz stereo | 1.4303 s | 0.2486 s | 82.6% | 0.0491 ms | 0.00829 |
| 48000 Hz stereo | 1.6250 s | 0.2783 s | 82.9% | 0.0501 ms | 0.00928 |

关闭 SIMD 的兼容构建同样通过检查；对应 30 秒分析耗时约 0.7553 / 0.8567 秒，比本轮最初降低约 47%。最终精确静音输入耗时约 0.0060 / 0.0066 秒。基准为分析计算成本，不包含声卡缓冲、文件解码或 Qt 绘制，也不是其他 CPU、声道数或极端效果参数的实时保证。

默认 stereo 的 AVX2 收益来自对多个独立频带的并行计算，不通过减少频带、缩短历史、降低刷新率或删除确认算法获得。

## 正确性与内存验证

- 原型 oracle 的 345 个 hop：逐频带最大差不超过 `1e-12`，本机观察为 0。
- 完整参考音频的 5009 帧、64 个频带：AVX2、scalar 与已确认基线的 CSV 完全一致。CSV 保留 9 位有效数字；这是导出精度下的比较。
- 任意 PCM 分块、反相 stereo、1–8 声道功率聚合、17 带尾批、静音收敛及参数更新通过测试。
- 分配计数覆盖 1/2/8 声道 × 17/64/160 频带：构造与预分配快照后，连续活跃输入、静音输入和 `snapshot(destination)` 的 C++ `new/new[]` 调用均为 0。该检查不拦截第三方库的 `malloc`，不将配置重建、设备重连或文件解码纳入零分配承诺。
- AVX2 构建 5 项 CTest、scalar 构建 3 项 CTest 通过；包括会话生命周期、真实 Qt 效果参数应用、默认恢复和启动退出。

本轮前期的 300 秒捕获检查未观察到持续内存增长；最终捕获缓冲路径调整后再次检查全部 6 个输出设备、默认设备、错误恢复、时钟及负载下停止。有声检查捕获最大柱高约 0.613，最长窗压力配置下停止约 7.27 ms；静音时约 1.13 ms。更完整的硬件结果见[交付验证](production-engine-validation.md)。

## 2048 柱与自动调参补充（2026-11-13）

柱数范围扩至 16–2048，支持任意整数。分析 scratch 按当前柱数预分配，reader 按统一上限预留；配置准备在后台完成，音频线程切换时不分配或释放 C++ heap。空间权重仅遍历有效邻域，避免按柱数平方扫描。Qt 所有效果参数修改后自动提交，同一次界面刷新的修改合并，在库内 Analysis Tick 应用；暂停时保留最新目标，恢复输入后生效。

AVX2 在 mono/stereo 下交错执行两组独立 Goertzel batch，保持每个频带内部的运算顺序。原始 64 柱 oracle 通过；2047/2048 柱覆盖不完整 SIMD batch、多声道功率一致性、多 reader 布局切换及零 C++ heap 分配检查。

同机 Release / AVX2、默认效果参数、2048 柱、30 秒确定性 stereo PCM：

| 输入 | 优化前分析耗时 | 优化后分析耗时 | 优化后 hop P95 | RTF |
| --- | --- | --- | --- | --- |
| 44100 Hz stereo | 24.109 s | 14.183 s | 2.922 ms | 0.473 |
| 48000 Hz stereo | 26.235 s | 15.772 s | 2.981 ms | 0.526 |

该测量不含设备缓冲、绘制、文件解码或配置准备；2048 柱的构造约 94–98 ms，分析器 private memory 增量约 90–91 MiB，不包含会话配置缓存和 reader。较低柱数仍显著更省资源，默认继续为 64 柱。原始日志位于 ignored 的 `build/workflow/large-bands-verify/benchmark-2048*.jsonl`。

## 复测

在 MSVC 开发环境中执行：

```powershell
cmake --preset windows-msvc-release
cmake --build --preset windows-msvc-release --parallel 8
ctest --test-dir build/windows-msvc-release --output-on-failure
cmake --build --preset windows-msvc-release --target SpectrumEngineCheck
& ./build/windows-msvc-release/tests/SpectrumEngineCheck.exe --benchmark
& ./build/windows-msvc-release/tests/SpectrumEngineCheck.exe --benchmark 2048
& ./build/windows-msvc-release/tests/SpectrumEngineCheck.exe --benchmark-silence
```

兼容路径可用独立构建复测，不依赖 Qt：

```powershell
cmake -S . -B build/scalar-optimized -G Ninja -DCMAKE_BUILD_TYPE=Release -DSPECTRUM_BUILD_DEMOS=OFF -DSPECTRUM_ENABLE_SIMD=OFF '-DCMAKE_POLICY_VERSION_MINIMUM=3.5'
cmake --build build/scalar-optimized --parallel 8
ctest --test-dir build/scalar-optimized --output-on-failure
```

`SPECTRUM_ENABLE_SIMD` 和 `SPECTRUM_ENABLE_IPO` 仅用于构建验证与工具链兼容，不进入效果面板。实际效果参数继续见[公共接口说明](production-engine.md)。原始测量日志位于 ignored 的 `build/workflow/production-engine/benchmark-*.jsonl`。
