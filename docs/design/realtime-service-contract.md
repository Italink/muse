# 实时分析接口契约

日期：2026-11-12。状态：用户已确认完整契约，包括读取生命周期与配置错误反馈；已在 #9/#10 实现，使用说明见[实时核心](realtime-core.md)和[统一会话](realtime-session.md)。访谈过程见[接口访谈](realtime-service-interface.md)。

## 范围与入口

保留已确认的“变窗 · 重叠覆盖”频谱及现有独立节奏特征。本次收敛调用方式、时钟、并发读取与运行时配置，不增加新的节奏算法。

| 入口 | 职责 | 主要操作 |
| --- | --- | --- |
| `AudioAnalyzer` | 分析调用者提供的 PCM | `push()`、`reader()`、`configure()`、`configuration()`、`reset()` |
| `AudioSession` | 托管文件、系统输出设备与分析线程 | `start()`、`stop()`、`restart()`、`setPaused()`，以及相同的 reader 和配置操作 |
| `AnalysisReader` | 为一个读取线程保存结果缓存和事件游标 | `read()` |

配置、结果和事件不暴露 Qt、Windows 或内部 DSP 类型。文件与输出捕获只是音源选择，使用同一种读取方式。兼容迁移建议保留已有公共接口作为适配层，Qt 示例迁至新入口，旧调用和新调用复用同一套算法；具体迁移步骤由后续 spec 明确。

## 已确认的行为

1. reader 读取最新状态，允许跳过旧分析帧；节奏事件有界保留，各 reader 独立消费，超出范围时报告丢失。
2. 新 reader 从创建时的事件发布位置开始接收，不回放创建前的事件；仍可读取当前最新状态。
3. 参数先暂存，由库内音频分析 Tick 在安全边界统一应用，每个 Tick 最多应用一次。调用方不调用额外的 `tick()`。
4. 同一应用边界前的多次修改允许合并，反馈使用配置版本号，不为每次修改创建公开 `ConfigTicket`。
5. 多个控制线程可以提交 patch；不同字段都保留，同字段按库接收顺序以后者为准。一次 patch 的多个字段整体验证、应用。
6. 暂停时可准备配置，恢复输入后再产生新效果，不重算暂停画面。停止保留最新合法目标配置，重新启动时继续使用。
7. 切歌、重新播放或更换设备时开始新 `streamId`，音频时间和事件计数重新开始；配置及 reader 保留，并报告流切换。

对应架构决策：[ADR 0001](../adr/0001-bounded-realtime-readers.md)、[ADR 0002](../adr/0002-apply-config-at-analysis-tick.md)、[ADR 0003](../adr/0003-stream-scoped-analysis-clock.md)。

## 统一读取结果

结构表达如下；具体 C++ 类型和枚举值由后续 spec 固化。

```text
AnalysisFrame
├─ clock          { streamId, positionSamples, sampleRate, timeSeconds }
├─ config         { revision }
├─ input          { state, format, error? }
├─ playback?      { positionSeconds, durationSeconds, paused }
├─ level          { rmsDbfs }
├─ spectrum       { ready, frequenciesHz, heights }
├─ rhythm
│  ├─ energy      { bassPower, midPower, treblePower }
│  ├─ onset       { strength, count, latest? }
│  ├─ accent      { strength, count, latest? }
│  └─ beat        { state, confidence, estimate?, count, latest? }
├─ events         [ OnsetEvent | AccentEvent | BeatEvent ]
├─ streamChanged
└─ eventsDropped
```

`beat.estimate` 存在时提供 BPM 与拍内相位，缺失时通过状态区分等待输入、积累、证据不足或静音。置信度保留现有含义，不声称为经过校准的正确概率。事件带自身的音频时间与流标识，节拍报告不等同于检测到新声音。

一次读取属于同一发布截面，频谱数组的布局、数值和实际配置版本一致。统一时钟不抹去分析窗、检测延迟及事件估计时间之间的区别；需要的特征时间保留为明确的音频时间字段。

效果配置变化不重置音频流时钟、节奏历史或事件计数。频带布局等变化需要重新积累时，发布新配置下的未就绪状态，`spectrum.ready=false`，不将旧布局数组标为新配置的结果。

## 读取与生命周期

- 每个读取线程持有自己的 reader；同一 reader 的调用由调用者串行执行。
- `read()` 返回该 reader 持有的只读缓存引用，有效到该 reader 的下一次读取或销毁；后台发布不修改这份缓存。需要跨越该有效期时，由调用者复制结果。
- 读取事件的区间截止于选中的分析发布截面；再次读取同一截面时事件为空，不重复消费。新 reader 的起点以创建时的事件发布序号为准，不用带检测延迟的音频时间过滤事件。
- 切流后不把旧流事件混入新流的结果。旧流未消费事件通过流切换及丢弃信息明确呈现；实时 reader 不保证回放全部经过的音源。
- 没有新分析时继续返回最近状态，时钟不因 UI 读取而推进。输入状态可独立变化，不能伪造新的音频分析结果。
- reader 创建、销毁、结果复制及布局变化后缓存扩容属于非实时操作；稳定读取复用容量。reader 不阻止分析继续推进。
- `AudioSession` 销毁后，已有 reader 可安全读到关闭状态，且不维持采集线程运行；销毁不得与针对同一 session 对象的其他成员调用并发。

这些规则已随完整契约确认，并由公共接口与生命周期检查覆盖。

## 配置与错误

`configure(patch)` 返回成功时提供单调递增的配置版本，表示目标已接受；格式校验或目标配置整体验证失败时，返回错误，不改变合法目标。合并基于库内最新目标，调用方不需要先读全量配置再写回。

`configuration()` 查询最新目标配置、目标版本、准备状态，以及实际应用的版本和音频位置；异步准备失败带对应版本和原因。实际应用位置包含 `streamId`，避免新音源误用上一音源的位置。初次尚未应用时明确表示缺失，不要求调用方猜测特殊数值。

有效分析帧的 `config.revision` 只表示该帧实际采用的配置。已应用版本大于某次提交的版本，不证明该次中间配置曾单独呈现；它可能已被后续修改合并。版本号跨音源切换及停止保持单调。

需要分配或构建布局时，在非实时线程准备；分析线程继续使用原配置，直到完整的新配置准备就绪，再在 Tick 边界切换一次。准备或资源申请失败时保留实际配置并报告错误；旧资源在非实时路径释放。

提交和查询可以在控制线程同步校验、分配或短暂竞争控制锁，不能因此让分析线程等待控制线程。`configure()` 不作为硬实时音频回调的操作。

无输入或暂停期间准备完成，不等于已经产生新配置的分析帧。停止不撤销目标；新音源启动时使用最新合法目标，第一次实际分析后报告该流的应用位置。

## 调用示例

以下为已实现 interface 的调用示意。`Result<T>` 表示成功值或错误；示例中的绘图、错误显示与事件处理函数由调用方提供。可直接构建的完整 consumer 位于 `tests/sdk-consumer`，也随 SDK 安装。

创建会话，并为不同读取线程各创建一个 reader：

```cpp
spectrum::AudioSession session;
auto visualReader = session.reader();
auto logicReader = session.reader();

const auto started = session.start(spectrum::Source::systemOutput());
if (!started) {
    showError(started.error());
    return;
}
```

控制线程提交参数，库内 Tick 应用；多次提交不要求调用方显式刷新：

```cpp
spectrum::ConfigPatch patch;
patch.spectrum.gainDb = 6.0;
patch.spectrum.peakWidth = 2.0;

const auto submitted = session.configure(patch);
if (!submitted) {
    showError(submitted.error());
    return;
}

const auto requestedRevision = submitted.value();
```

渲染线程读取自己的缓存：

```cpp
const auto& frame = visualReader.read();
if (frame.spectrum.ready) {
    drawSpectrum(frame.spectrum.frequenciesHz, frame.spectrum.heights);
}
showBeat(frame.rhythm.beat);
```

业务线程独立消费事件，不影响渲染线程的游标：

```cpp
const auto& frame = logicReader.read();
if (frame.streamChanged) {
    resetVisualTriggers();
}
if (frame.eventsDropped != 0) {
    reportDroppedEvents(frame.eventsDropped);
}
for (const auto& event : frame.events) {
    handleRhythmEvent(event);
}
```

切换到已有支持范围内的 Ogg 文件时，保留上述 reader 和效果参数：

```cpp
const auto started = session.start(
    spectrum::Source::file(L"C:/Music/song.ogg"));
```

自有 PCM 使用同一配置和读取 interface，`push()` 由指定分析线程串行调用：

```cpp
spectrum::AudioAnalyzer analyzer(spectrum::AudioFormat{48000, 2});
auto reader = analyzer.reader();
analyzer.push(interleavedPcm, frameCount);
const auto& frame = reader.read();
```

`AudioAnalyzer` 为同步处理入口，分析周期由 `push()` 内部随样本推进；托管音源使用 `AudioSession` 自动驱动。硬实时音频回调应仅向预分配 PCM 队列写入，由分析线程调用 `push()`。

## 进入原型与 spec 的条件

用户已回复“确认”。最小并发原型已验证安全发布、慢读者、热配置及资源回收，并固化为 spec 和 GitHub Issues #8–#10，现已实现。以下保留原型验收条件，技术验证记录见[原型结果](realtime-service-prototype-results.md)。技术验证若需要改变已确认的使用契约，先明确记录差异，不将改变藏进实现。

原型必须覆盖以下行为：

- 多个不同速度的 reader、事件缓存溢出、reader 创建与销毁，分析线程均持续推进；session 销毁后，存活 reader 的读取仍安全。
- 配置修改发生在 Tick 前后、同一 Tick 的多字段修改、多控制线程冲突，以及新配置准备期间继续输出。
- 暂停、停止再启动、切歌和设备变化时，流时钟、配置版本与事件边界均正确。
- 无并发修改中的 vector 被无保护读取，无不安全双缓冲覆盖，也不以重试次数无上限的 seqlock 宣称实时保证。
- 稳态分配与控制切换的分配分别测量；记录分析耗时尾部及压力下的退化行为。具体容量、最大读者数或资源耗尽策略由原型明确，不能只给平均耗时。
- 已确认频谱输出和独立节奏输出完成回归；效果参数不改变节奏检测输入。
