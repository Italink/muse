# 实时分析核心接口

日期：2026-11-12。对应 [#9](https://github.com/Italink/SpectrumEngine/issues/9)，来源为 [spec #8](https://github.com/Italink/SpectrumEngine/issues/8)。核心已实现并完成[双轴审查](realtime-core-review.md)与验证；托管音源与 Qt 迁移属于 [#10](https://github.com/Italink/SpectrumEngine/issues/10)。

## 使用方式

```cpp
#include <Spectrum/Realtime.h>

spectrum::AudioAnalyzer analyzer(spectrum::AudioFormat{48000, 2});
auto visual = analyzer.reader();
auto logic = analyzer.reader();

analyzer.push(interleavedPcm, frameCount);
const auto& frame = visual.read();
if (frame.spectrum.ready) {
    drawSpectrum(frame.spectrum.frequenciesHz, frame.spectrum.heights);
}

spectrum::ConfigPatch patch;
patch.spectrum.gainDb = 6;
patch.spectrum.peakWidth = 2;
const auto submitted = analyzer.configure(patch);
if (!submitted) {
    showError(submitted.error().message);
}
```

PCM 格式与旧入口相同：interleaved float，`frameCount` 为包含所有声道的音频帧数；格式支持 8000–192000 Hz、1–8 声道。NaN/Inf 当作零，越界样本裁剪至 [-1, 1]。输入格式不合法或非零帧数配空指针时抛出 `std::invalid_argument`。

## 时间与结果

每完成 256 samples 发布一个分析截面。初始 2048 samples 内频谱未就绪，节奏状态为等待输入；频率中心已可查询。`clock.positionSamples` 对应完成的 hop，`timeSeconds` 由样本位置和采样率得到，不随读取推进。小于一个 hop 的追加输入等到 hop 完成后才发布新结果。

`reset()` 是需要串行执行的非实时生命周期操作，清空当前流的分析历史、产生新 `streamId` 并发布零位置的未就绪状态；保留当前效果、目标配置与既有 reader。初始化和 reset 可分配资源，不能作为硬实时回调操作。

频谱采用已确认的变窗方案，`heights` 范围 [0, 1]，`frequenciesHz` 为实际中心频率。频带布局重建期间 `ready=false`，时钟及独立节奏继续推进。默认输出已与旧入口及保留的频谱 oracle 对照。

`level.rmsDbfs` 与 `rhythm.energy` 来自原始 FFT 功率，分频边界为 250 Hz、2000 Hz，不经过显示增益、峰宽或幅度曲线。电平有独立 `ready` 标记；节奏另保留 `featureTime`，用于区分窗中心时间与当前发布位置。

`rhythm.beat.estimate` 仅在现有跟踪器提供有效结果时存在，包含 BPM 和 phase。状态区分等待输入、积累、有效跟踪、证据不足与静音；状态用于呈现现有检测结果，未改变算法门限。置信度不表示经过校准的正确概率。

## 线程与事件

`push()` 和 `reset()` 由一个指定分析线程串行执行。`configure()`、`configuration()`、`reader()` 可以由控制线程调用。每个读取线程持有独立 reader，同一个 reader 串行使用；创建、销毁、移动与复制结果属于非实时操作。析构不得与针对同一 analyzer 对象的成员调用并发。

`read()` 返回 reader 自有缓存的 const 引用，有效到该 reader 下次读取、移动或销毁。需要更长生命周期时复制。后台不修改这份缓存；analyzer 关闭后 reader 仍安全，并返回 `InputState::Closed` 和最后可用数据。读取 moved-from reader 抛出 `std::logic_error`。

最多 16 个用户 reader，同时保留最近 256 条节奏事件；超出注册预算抛出 `std::length_error`，释放后可复用。库内状态查询不占用户预算。

事件由检测发生处逐次记录，类型为 `OnsetEvent`、`AccentEvent`、`BeatEvent`。事件时间属于音频流，音头/重音记录经窗中心和峰值确认延迟补偿的位置；节拍使用跟踪器的预测拍点，`predicted=true`。报告顺序与估计音频时间是不同概念。

新 reader 从创建时的事件发布水位开始；同一帧重复读取不重复消费。`eventsDropped` 是本次读取相对于该 reader 上次水位的未消费事件丢弃数。切流不混入旧流事件，未消费旧事件也纳入丢失核算，并提供 `streamChanged`。不同 reader 的计数相互独立。

## 运行时配置

`ConfigPatch::spectrum` 覆盖现有十个效果字段，未赋值字段保持最新目标值。每次提交整体验证，不同线程修改不同字段都保留，同字段按接受顺序以后者为准。成功返回 `ConfigRevision`，失败返回包含 `ErrorCode` 与 message 的错误；失败不改变合法目标。

目标接受、准备完成、实际应用分开反馈：`configuration()` 提供 target、targetRevision、preparedRevision、state、error 与可选 applied。applied 包含实际版本、首次应用的流/样本位置及完整效果配置。默认版本 0 合法，是否已有实际应用由 optional 表达。

状态查询包含最新目标与最近一次完整发布的应用记录，两个读取时刻可以略有先后，分析线程在查询期间继续推进；分析帧自身的时钟、布局与 `config.revision` 始终属于同一截面。

配置先在准备线程构建。分析线程只在新 hop 的起点拿取一个完整准备结果；没有输入时不会应用或伪造新分析帧。已应用版本可能跳过中间目标，不能根据版本超过某次提交推断该中间目标曾独立呈现。

新布局交接保留独立节奏输入，mapping 参数交接保留频谱历史。交接后的旧资源由准备线程回收或复用，关闭和 reset 使用非实时生命周期路径。可复用的布局对象保留 FFT plan，参数重复修改无需反复创建相同 plan。没有变化的正常提交返回已有版本；准备失败后可用相同 patch 提交重试，获得新版本。

## 验证与性能

Native/AVX2 六项、scalar 六项 CTest 通过，覆盖既有频谱 oracle、节奏回归、旧会话及新增统一接口。新增行为包括不规则 PCM 分块、事件完整性/溢出、16 reader 预算/复用、并发读取及多控制线程、布局 warmup、reset、关闭后 reader 存活。

独立分配检查验证稳态 push/read 与八次布局/参数切换中，分析线程的 C++ new/delete 均为 0；通过宿主 allocator 故障注入，验证准备失败的版本/原因、原配置保留及相同 patch 重试。此检查不覆盖第三方直接 malloc。

AddressSanitizer 的两项新接口检查通过。ASan 构建需保留标准 `/EHsc`，并关闭 IPO；C++ 参数使用 `/DWIN32 /D_WINDOWS /GR /EHsc /fsanitize=address /Zi`，避免覆盖异常展开配置。本机未运行 ThreadSanitizer。

独立安装 consumer 仅使用 `find_package` 与 target 链接即可构建运行；C++17 使用要求由导出 target 自动传递。

下面为同一台 Ryzen 9 9950X、Windows x64、MSVC Release 对 30 秒 48 kHz stereo PCM 的实际 DSP 测量，记录于 [JSON](realtime-core-performance.json)。测量时本任务没有并行构建；最大值仍受普通 Windows 调度影响，不作为硬实时保证。

| 场景 | 总处理时间 | push P50 / P99 / P99.9 | 最大观测 push |
| --- | --- | --- | --- |
| 旧同步入口 | 0.323486 s | 54.0 / 156.6 / 217.8 μs | 265.2 μs |
| 统一入口，常驻监控 reader | 0.329454 s | 54.9 / 158.9 / 220.6 μs | 239.8 μs |
| 额外 4 reader、双控制线程、热配置 | 0.484946 s | 91.6 / 236.9 / 322.5 μs | 789.6 μs |

默认稳态最终频谱最大差为 0；该次总耗时增幅约 1.8%。热配置段完成 48 个目标提交、27 次实际应用和约 1535 万次额外 reader 查询，包含频带数变化，不能把该段与固定布局的差值全部视为同步开销。总处理时间包含监控读取和计时开销，push 分位数只测处理调用。

```powershell
. E:/Qt/qtbase-dev/enable-dev-env.ps1
cmake --preset windows-msvc-release -DSPECTRUM_BUILD_DEMOS=OFF
cmake --build --preset windows-msvc-release --parallel 8
ctest --test-dir build/windows-msvc-release --output-on-failure
cmake --build --preset windows-msvc-release --target SpectrumRealtimeCheck
& ./build/windows-msvc-release/Tests/SpectrumRealtimeCheck.exe
```
