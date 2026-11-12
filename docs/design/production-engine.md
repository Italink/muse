# 确认方案的正式引擎接入

日期：2026-11-12。规格为 [GitHub #1](https://github.com/Italink/SpectrumEngine/issues/1)，依赖顺序为 [#2](https://github.com/Italink/SpectrumEngine/issues/2) → [#3](https://github.com/Italink/SpectrumEngine/issues/3) → [#4](https://github.com/Italink/SpectrumEngine/issues/4)。实验原型继续作为确认效果的一手参照。

## 公共接口

正式入口为 [Analysis.h](../../Src/Spectrum/Analysis.h) 与 [Session.h](../../Src/Spectrum/Session.h)，位于 `spectrum` namespace。公共头文件不引入 Qt 或 Windows 类型。旧的全局 `SpectrumEngine`、`SpectrumProvider` 等接口保留编译兼容；正式 Qt 示例使用新接口。

```cpp
#include <Spectrum/Analysis.h>

spectrum::SpectrumAnalyzer analyzer(48000, 2);
analyzer.push(interleavedFloatPcm, frameCount);
auto frame = analyzer.snapshot();
```

`frameCount` 为音频帧数，每帧含构造时指定的全部声道。PCM 为 interleaved float，NaN/Inf 当作 0，超范围样本裁剪至 [-1, 1]。采样率支持 8000–192000 Hz，声道数为 1–8。分析器调用由调用者串行进行；`reset()` 清除历史并保留格式与配置。更换格式或配置时构造新实例。

默认 64 个 log bands、40–12000 Hz、256-sample hop，基础 FFT 固定为 2048 点。频带数支持 16–160，最低频率至少 1 Hz，最大请求上限 96000 Hz；实际布局按 Nyquist 与既有低频规则裁剪。显示增益范围 ±24 dB。格式和配置不合法时同步抛出 `std::invalid_argument`。

输出 `heights` 位于 [0, 1]，`frequencies` 为实际中心 Hz；时间及 `samples` 属于最近完成的分析 hop，首个结果在累计 2048 samples 后出现。`shortestWindowMs/longestWindowMs` 是分析窗跨度，不代表系统端到端延迟。

主方案只计算确认输出及必要依赖：因果变窗 Goertzel、两 hop 覆盖、声道功率平均、RMS 音调标定、频率方向保峰包络和 15% 基础谱体。参数保持确认值。未把其他实验候选搬入运行路径。

## 音频会话

```cpp
#include <Spectrum/Session.h>

spectrum::AudioSession session;
spectrum::SourceConfig source;
source.source = spectrum::AudioSource::Output;
session.setSource(source);
auto state = session.snapshot();
session.stop();
```

会话构造后处于 `Stopped`。空输出 ID 跟随 Windows multimedia 默认设备；显式 ID 只绑定该 endpoint。输出捕获不回放自身；异常后每 500 ms 重试，设备目标每 500 ms 检查，指定设备断开后等待原设备恢复。

文件源使用宽字符路径。单/双声道 Ogg Vorbis 内置解码；其他格式依赖系统 Media Foundation codec，最多分析八声道，试听只播放前两个声道。Opus、多声道或 chained Vorbis、旧 floor 0、加密音乐不在支持范围。文件上限十分钟，解码缓存只供播放，特征随播放位置推进。`begin/end` 以秒计，end=0 表示末尾；有效片段需长于基础分析窗和 0.1 秒。

`setSource()`、`setAnalysisConfig()`、`setPaused()`、`restart()`、`stop()` 与 `snapshot()` 可从不同线程调用，会话内通过工作线程执行 I/O 与分析。调用者须保证销毁不与其他调用并发。配置改变会取消旧任务、重置分析并从片段起点重播。`stop()` 等待先前任务释放后返回，可重复调用且会话可复用。取消在数据块之间生效，不能抢占正在执行的 Windows I/O 调用。多个线程同时发命令时，后提交的命令可以覆盖前命令；不得把并发 start 与 stop 理解为永久停止保证。

无效请求参数同步抛出异常；解码、播放与设备运行错误进入快照 `error`。文件错误等待新请求，设备错误自动重试。暂停仅作用于文件，实时捕获持续推进。播放器按声卡报告的位置分析，静音文件预览按单调时钟推进。换设备或发生数据不连续时重建分析历史。

## 验证与构建

普通 CTest 使用固定合成输入和仓库自带 Vorbis fixture，不需要真实设备或用户音乐。逐帧 oracle 是保留的原型确认行，检测效果提取是否发生变化。另验证任意 PCM 分块、反相立体声、重置、静音收敛、参数校验，以及公开会话的暂停、片段、循环、错误和取消。

```powershell
. E:\Qt\qtbase-dev\enable-dev-env.ps1
cmake --preset windows-msvc-release
cmake --build --preset windows-msvc-release --parallel 8
ctest --test-dir build/windows-msvc-release --output-on-failure
cmake --build --preset windows-msvc-release --target SpectrumEngineCheck
& .\build\windows-msvc-release\Tests\SpectrumEngineCheck.exe --benchmark
& .\build\windows-msvc-release\Tests\SpectrumEngineCheck.exe --hardware 300
```

只构建库时，配置 `-DSPECTRUM_BUILD_DEMOS=OFF -DBUILD_TESTING=OFF`，不需要 Qt。安装后可通过 `find_package(SpectrumEngine CONFIG REQUIRED)` 和 `SpectrumEngine::SpectrumEngine` 链接；静态依赖由 CMake target 传递。

打包入口为 [package.ps1](../../tools/package.ps1)：在 MSVC/Qt 环境中运行，默认完成构建、CTest、安装、Qt 插件与 CRT 部署、授权及对应项目源码收集，输出目录和 ZIP。`-QtSource` 可指定对应 Qt 源码树。`-SkipBuild` 仅供同一已验证构建的重新打包。发布包的 `bin/QtDemo.exe` 可直接运行。

真实拔插及 Windows 默认输出设置变更没有在无人值守阶段操作；本机验证设备枚举、显式选择、默认解析、错误恢复、负载下取消和持续采集。端到端音画延迟还取决于播放/设备缓冲与绘制，未用窗跨度代替测量结果。
