# 麦克风采集

日期：2026-11-13。在已交付的统一实时 interface 上增加麦克风输入。支持默认输入、指定输入设备、Qt 选择和自动重连；频谱、节奏、reader 与热配置继续使用原有实现。

## 使用方式

```cpp
#include <spectrum/Session.h>

spectrum::AudioSession session;
auto reader = session.reader();
const auto started = session.start(spectrum::Source::microphone());
if (!started) {
    showError(started.error().message);
}

const auto& frame = reader.read();
if (frame.input.error) {
    showError(frame.input.error->message);
}
if (frame.spectrum.ready) {
    drawSpectrum(frame.spectrum.frequenciesHz, frame.spectrum.heights);
}
```

`Source::microphone()` 跟随 Windows multimedia 默认输入设备，`Source::microphone(endpointId)` 绑定指定输入。`audioInputDevices()` 返回 active 输入设备的 ID、UTF-8 名称和默认标记；除物理麦克风外，也可列出系统提供的 line-in 或虚拟输入。

`frame.input.kind` 为 `InputKind::Microphone`，`frame.input.deviceId` 表示实际或请求的 endpoint。`deviceId` 是所有采集音源的统一标识，原有 `outputDeviceId` 继续为系统输出提供兼容字段，麦克风时为空。文件输入的设备 ID 为空，`playback` 仅用于文件。

旧 `SourceConfig` 增加 `AudioSource::Microphone` 与 `inputDeviceId`；旧 `SessionSnapshot` 通过相同字段提供麦克风来源和设备。既有枚举值保留原数值。

## 行为

- 共享 WASAPI DeviceCapture：系统输出使用 `eRender + LOOPBACK`，麦克风使用 `eCapture`。两者共用 packet 解码、样本格式处理、取消和设备重连循环，进入同一个 AudioAnalyzer。
- 显式验证 endpoint 方向，输入设备不能误用于输出捕获，输出设备也不能误用于麦克风。不存在的 ID、访问被拒绝等运行错误通过 `input.error` 异步反馈，请求接受与实际运行分开。
- 默认设备变化后跟随新的默认输入；指定设备断开时保留绑定并等待恢复。检测与重试间隔沿用现有 500 ms 行为。不会修改 Windows 默认设备、音量或静音设置。
- 麦克风使用实际 capture packets 推进时钟；`SILENT` packets 按零样本处理。系统输出无播放 packet 时沿用现有补静音时钟，麦克风不使用该补偿。
- 切换音源、重连或 WASAPI discontinuity 开始新 streamId，原有 reader 与效果目标保留。频谱、原始分频能量、音头、重音与节拍读取方式相同。
- 麦克风持续采集直到停止或切换音源，Qt 的文件播放控制禁用；效果参数仍通过库内 Tick 统一应用。采集用于实时分析，不保存音频文件，也不向输出设备回放输入声音。
- 实时帧继续只存储状态标量和 metadata index；统一设备 ID 使用现有 descriptor slots 保存，稳定分析不增加控制锁或字符串释放。

## Qt 与命令行

音源菜单选择“麦克风”，下方可选“跟随系统默认输入”或指定设备。输入与输出分别保存所选 endpoint，自动刷新保留暂时不可用的选择。界面显示输入设备、电平、频谱、节奏和效果应用状态，保持原窗口与谱区高度。

```powershell
& ./build/windows-msvc-release/examples/algorithmconsole/AlgorithmConsole.exe --microphone
& ./build/windows-msvc-release/examples/algorithmconsole/AlgorithmConsole.exe --input-device '{0.0.1.00000000}.{endpoint-guid}'
```

如果 Windows 拒绝访问，需要在系统“隐私和安全性 → 麦克风”设置中允许桌面应用访问。硬件静音时仍可能正常收到静音 packets，电平显示 -120 dBFS、节拍显示静音；这与设备初始化失败不同。

## 验证

普通 CTest 不启动真实麦克风，新增检查覆盖无效输入 endpoint 的异步错误、来源及设备标识、旧快照兼容、切回文件后的错误/设备清理，以及 Qt 麦克风菜单和设备选择。既有频谱、节奏、热配置与多线程 reader 检查继续使用原 fixture。

独立 SDK consumer 增加可选真实设备验证：

```powershell
cmake --install build/windows-msvc-release --prefix build/sdk-microphone
cmake -S tests/sdk-consumer -B build/sdk-microphone-consumer -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$PWD/build/sdk-microphone"
cmake --build build/sdk-microphone-consumer
& ./build/sdk-microphone-consumer/SpectrumSdkConsumer.exe --microphone
```

该检查覆盖输入枚举、默认与指定麦克风、真实采样时钟、96 柱热配置、旧快照、停止、错误方向拒绝及恢复。普通文件 consumer 与 `--capture` 输出设备检查仍保留。

本机真实验证枚举到 5 个输入设备，默认及指定 endpoint 均成功采集 48 kHz stereo，配置版本 1、96 柱生效，样本时钟持续推进。验证时默认麦克风的 packets 为静音，RMS 为 -120 dBFS；没有把静音采样声称为有声响应验证。原始日志位于 ignored `build/workflow/microphone/`。

Native/AVX2 9/9、scalar 7/7、ASan 7/7 全部通过，包含原有频谱 oracle、节奏和分配检查。独立安装 SDK consumer 通过默认/指定麦克风、方向错误和恢复验证；现有系统输出的真实 loopback 回归也通过。Qt 截图核对了麦克风设备选择、静音状态、48 kHz 格式和原有谱区高度。

运行包解压后，manifest 中 108 个文件的 SHA256 全部一致；PATH 仅含包内 bin 与 Windows 系统目录时，包内 SDK 独立构建、默认/指定麦克风、热配置和 Qt 麦克风截图均通过。验证使用的采集仅保留格式、电平和时钟等结果，没有保存音频。

## Standards

独立 review agent 核对 `2b01419...deeab45`，0 项确认违规、0 项需报告的 smell。共享 DeviceCapture 的方向、枚举与重连集中复用；统一设备 ID 仍受现有 metadata 所有权协议保护。新增枚举和兼容字段追加，旧数值保留；Qt 分别保存输入与输出选择。

## Spec

另一独立 review agent 核对相同范围，0 项确认缺陷，无明显 scope creep。默认/指定输入、方向校验、切流配置保留、旧入口、Qt reader/Tick 配置均符合本次需求，确认的 DSP 与节奏算法未变化。静音实机验证的限制已单独记录。

Standards：0 项问题；Spec：0 项未解决确认缺陷。
