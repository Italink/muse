# 统一音频会话与 Qt/SDK 交付

日期：2026-11-12。对应 [#10](https://github.com/Italink/muse/issues/10)，基于已完成的[实时核心](realtime-core.md)和 [spec #8](https://github.com/Italink/muse/issues/8)。

## 调用方式

```cpp
#include <spectrum/Session.h>

spectrum::AudioSession session;
auto visual = session.reader();
auto logic = session.reader();

const auto started = session.start(spectrum::Source::systemOutput());
if (!started) {
    showError(started.error().message);
}

const auto& frame = visual.read();
if (frame.input.error) {
    showError(frame.input.error->message);
}
if (frame.spectrum.ready) {
    drawSpectrum(frame.spectrum.frequenciesHz, frame.spectrum.heights);
}
for (const auto& event : logic.read().events) {
    handleRhythmEvent(event);
}

spectrum::ConfigPatch patch;
patch.spectrum.peakWidth = 2;
const auto revision = session.configure(patch);
```

音源工厂包括 `Source::systemOutput()`、`Source::output(endpointId)`、`Source::microphone(endpointId = {})`、`Source::mixed(outputEndpointId = {}, inputEndpointId = {})` 和 `Source::file(path, options)`。麦克风及输入设备枚举见[麦克风采集](microphone-capture.md)。文件路径和 endpoint ID 使用 `std::wstring`，结果名称使用 UTF-8。`input.deviceId` 用于单设备采集，`input.outputDeviceId` 和 `input.inputDeviceId` 提供各方向的 endpoint ID。未知格式通过 `input.formatReady=false` 表达，此时格式为 `{0, 0}`。有效格式、输入状态与分析就绪分别判断。

```cpp
spectrum::PlaybackOptions options;
options.begin = 10;
options.end = 30;
options.audible = false;
options.loop = true;
const auto started = session.start(spectrum::Source::file(L"C:/Music/song.ogg", options));
```

Ogg Vorbis 单/双声道使用内置 decoder；WAV、MP3 等由 Windows Media Foundation 支持范围决定。仍保留十分钟文件上限。片段位置是文件绝对时间，`clock` 则从本次连续音频流的零样本开始，两者不可互换。`playback` 仅存在于文件输入，包含位置、总时长、暂停和结束状态。

### 混合采集

`Source::mixed()` 同时读取默认输出的 WASAPI Loopback 和默认输入。两个 endpoint 可以分别绑定，空 ID 继续跟随对应方向的 Windows multimedia 默认设备。`frame.input.kind` 为 `InputKind::Mixed`，两台设备分别通过 `outputDeviceId` 和 `inputDeviceId` 查询。`SourceConfig` 也支持 `AudioSource::Mixed`。

Engine 使用 WASAPI 的 QPC 时间戳把两路 PCM 对齐到同一时间线，将样本转换成 stereo PCM 并重采样到两台设备中较高的采样率。两路各以 50% 增益叠加。缺少 packet 的区间按静音混合，因此输出暂时无声时输入仍能驱动分析。`AnalysisReader` 与 `PcmReader` 都使用同一条混合 Audio Stream。任一设备更换或断开后，两个 endpoint 重新打开，成功后以新的 `streamId` 继续分析。混合时间线因积压跳过旧样本时也会建立新流。

## 错误与生命周期

`start()` 成功表示请求已接受。空文件名、非法片段等请求错误通过返回值同步反馈，保留已有音源；不存在的文件、设备不可用和解码失败通过 `frame.input.error` 异步反馈。指定设备失效后持续重试原 endpoint；默认捕获跟随 multimedia 默认输出，不修改 Windows 默认设备。

源请求在控制锁下串行接受，尚未完成的旧请求可被后续请求取消；不保证每个中间请求都产生分析帧。解码与输入处理检查 generation，旧结果保留原流身份，不标记为新请求的结果。`stop()` 等待 worker 确认停止或后续已接受请求，不停止其他调用线程随后发起的新请求。析构前须结束针对同一 session 对象的其他成员调用。

切歌、循环、重播、设备重连和单设备采集的 WASAPI discontinuity 都形成新 `streamId`。既有 reader、最新合法效果目标和全局配置版本保留；每流样本位置和节奏历史重新开始，未消费的旧事件通过 `eventsDropped` 反馈。session 析构 join worker 后关闭发布器；存活 reader 可读到 `Closed`，不会维持采集线程运行。

暂停不推进样本、播放位置或分析帧。暂停期间可以准备配置，恢复后的库内 Analysis Tick 才应用。停止保留最新合法目标，下一音源使用它。`configuration()` 反馈目标、准备和实际应用版本；无输入时不会因查询产生分析结果。完整线程、reader 缓存和事件历史契约见[实时核心](realtime-core.md)。

## 发布与性能

文件和捕获 worker 驱动同一个 `AudioAnalyzer`；旧 `setSource()`、`setAnalysisConfig()` 与 `snapshot()` 是兼容适配，不额外计算 DSP。会话稳定持有一个 FrameExchange，因此 reader 跨音源使用。旧 snapshot 使用独立的兼容 reader 和 getter 锁，producer 不取得该锁。

控制线程合并完整目标并交给准备线程；初始化期间接受的目标在 core attach 时补发。稳定 feed 不取得会话控制锁。文件时钟以播放器位置或无声 wall clock 推进，短间隔 pacing 不持有共享控制锁。

实时帧只携带输入状态标量和 metadata index。输入名称、endpoint 和错误描述保存在固定数量的 descriptor slots 中，生命周期与帧池 cell 引用关联。唯一 publisher 维护 metadata 引用；reader 持有 cell 期间 descriptor 不会被回收。覆盖 cell 只调整计数，不释放字符串；源状态变化时才在 worker 的非实时路径回收无引用 descriptor。reader 自行复制字符串到其缓存。此设计避免换源后在下一个音频 Tick 覆盖旧名称时释放堆内存。

实际 DSP 的分配及尾部耗时沿用[核心测量](realtime-core-performance.json)，交付复测见 `realtime-session-performance.json`。这些是 Windows 普通线程的观测结果，不保证硬实时期限；硬实时回调仍应只写入预分配 PCM queue。

## Qt

QtDemo 使用 `session.reader()`、`start()` 和字段 patch。即时增益与电平适应只提交各自字段，保留已接受但尚未应用的效果目标，不提交面板中的未确认草稿。效果按钮一次提交完整面板参数。

界面显示准备、等待输入、已应用、频谱重新积累及准备失败；节拍显示等待、积累、跟踪、证据不足或静音。窗口保持 1200×1040，谱区最小高度 360。截图 JSON 保留旧测试字段，另提供 streamId、目标/实际/帧配置版本与配置状态。

## SDK 与验证

安装只导出公共头文件，内部 `detail/` 不进入 SDK。C++17 和静态链接依赖由导出 target 传递；独立 consumer 不设置全局 C++ 标准，也不引用源码树 include 路径。

```powershell
cmake --install build/windows-msvc-release --prefix build/sdk-realtime-session
cmake -S tests/sdk-consumer -B build/sdk-session-consumer -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$PWD/build/sdk-realtime-session"
cmake --build build/sdk-session-consumer
& ./build/sdk-session-consumer/SpectrumSdkConsumer.exe ./tests/fixtures/tone.ogg
```

可选真实设备检查会播放仓库内短音频 fixture，同时验证默认输出、指定 endpoint 和热配置：

```powershell
& ./build/sdk-session-consumer/SpectrumSdkConsumer.exe --capture ./tests/fixtures/tone.ogg
```

普通 CTest 不使用真实设备：覆盖 Ogg、Unicode WAV、异步错误、元数据回收、暂停准备/恢复、循环/重播、关闭后读取、不同速度线程独立消费事件，以及 Qt 效果状态和节奏独立性。Native/AVX2、scalar 和 ASan 的结果及部署记录见交付验证段。

MSVC 中文输出下，CMake 对 `/showIncludes` 的自动前缀检测可能转码，导致 Ninja 丢失头文件依赖。本项目通过保留原始 bytes 的独立 probe 校正前缀；已用 Ninja deps 及头文件变更后的 rebuild 检查验证。

## 交付验证

- Native/AVX2：9/9 CTest 通过，包含 Qt 效果和启动；scalar：7/7；ASan：7/7。scalar/ASan 在校正头文件依赖后 clean/rebuild，ASan 保留 `/EHsc` 且关闭 IPO。本机未运行 ThreadSanitizer。
- 统一会话验证 Unicode 路径、48 次不同文件错误与慢 reader metadata 保留/回收、独立线程事件序列、暂停热配置、停止后目标保留和循环/重播。
- 独立安装 consumer 验证 PCM、Ogg、新旧 analyzer 和 session 接口；只链接导出 target，自动继承 C++17 与依赖。
- 真实 WASAPI 验证默认和指定 endpoint，48 kHz stereo，仓库 fixture 经输出设备捕获的 RMS 为 -25.94 dBFS；捕获中成功应用版本 1、96 柱，并验证切流后配置保留和时钟推进。没有修改默认设备。
- Qt 截图核对 1200×1040 界面、360 px 谱区、96 柱与已应用状态；截图及原始日志位于 ignored `build/workflow/realtime/`，不包含用户音乐。
- 部署 ZIP 解压后核对 manifest 中全部文件的 SHA256；在 PATH 仅保留包内 bin 和 Windows 系统目录时，Qt 插件加载、Ogg 分析和截图通过。包内示例直接通过包内 SDK 的 `find_package` 构建运行，不依赖开发树。
- [双轴审查](realtime-session-review.md)：Standards 0 项；Spec 发现 1 项恢复播放标记的瞬态不一致，已用首次 feed 前更新状态修复。快速 reader 连续观察 16 次暂停/恢复，修前失败、修后通过，独立复核无未解决确认缺陷。

本轮同机复测 30 秒 48 kHz stereo，默认频谱最大差为 0：

| 场景 | 总时间 | push P50 / P99 / P99.9 | 最大观测 push |
| --- | --- | --- | --- |
| 旧入口 | 0.326024 s | 54.2 / 157.4 / 227.7 μs | 273.8 μs |
| 统一稳态 | 0.332644 s | 54.9 / 160.4 / 235.2 μs | 431.8 μs |
| 额外 4 reader、双控制线程、热配置 | 0.476080 s | 90.5 / 216.1 / 287.4 μs | 439.3 μs |

热配置段完成 48 次接受、25 次实际应用，版本最终为 48，额外 reader 约读取 1545 万次；允许合并中间目标。C++ 分配检查继续通过，稳态与配置激活的分析线程 new/delete 为 0，不涵盖第三方直接 malloc。复测时没有并行构建。
