# muse

muse 面向 Windows 桌面壁纸音频可视化。仓库提供 [Qt 6.12.1 产品宿主](apps/muse/README.md)、C++17 Engine 和算法示例。产品使用 Qt Widgets / WebEngine / WebChannel，Windows 桌面挂载和媒体会话隔离为 Platform Adapter。Engine 支持 WASAPI Loopback、麦克风采集、两路混合采集，以及 Ogg Vorbis 和 Media Foundation 文件播放。壁纸使用普通 HTML、CSS 和 JS，可从 [壁纸示例](wallpapers/spectrum-bars/index.html) 直接开始。

## 工程目录

| 目录 | 内容 |
| --- | --- |
| `apps/muse/` | Windows 应用的生命周期、Hub 与 Wallpaper Host 设计 |
| `wallpapers/` | Wallpaper Package 契约和可独立分享的参考包 |
| `widgets/` | Widget Package 契约及「正在播放」悬浮挂件 |
| `.agents/skills/` | [muse-design](.agents/skills/muse-design/SKILL.md) 是设计入口，先与用户讨论并确认方案，[muse-wallpaper-loop](.agents/skills/muse-wallpaper-loop/SKILL.md) 制作生成底图和循环动景，[muse-wallpaper](.agents/skills/muse-wallpaper/SKILL.md) 制作壁纸，[muse-widget](.agents/skills/muse-widget/SKILL.md) 制作挂件 |
| `include/spectrum/` | 安装到 SDK 的公共 C++ 头文件 |
| `engine/muse/` | Muse 主库，负责采集、播放、PCM、频谱与节奏分析 |
| `engine/musestems/` | 可选的 Muse Stems 模块，负责分轨及声部分析 |
| `examples/` | Qt 算法控制台与 Wallpaper |
| `tests/` | 自动化测试、诊断程序与独立 SDK 消费样例 |
| `3rdparty/`、`cmake/`、`tools/`、`docs/` | 第三方依赖、CMake 模块、维护脚本和文档 |

自有 C++ 代码使用仓库的 `.clang-format`，采用 Qt 风格的 4 空格缩进、函数定义换行大括号、指针与引用符号靠近变量名。自有 C++ 文件采用 PascalCase，私有头文件以 `Private.h` 结尾，公共 include 继续使用 `<spectrum/...>`，SDK 继续提供 `muse::muse` 和 `muse::Stems`。

## 构建 Windows 应用

在 Visual Studio Developer PowerShell x64 中执行 `./tools/build-muse.ps1`。用 `./tools/package-muse.ps1` 生成 Windows 预览 ZIP。构建环境、使用说明和 Stems 选项见 [muse Windows 应用](apps/muse/README.md)。

## 构建 Algorithm Console

本机使用 Windows x64、MSVC 2022、Windows SDK 10.0.26100.0、CMake 4.4.2、Ninja 和源码构建的 Qt 6.13.0-alpha1（qtbase dev）。当前 Qt 至少需要 CMake 3.25。使用其他 Qt 6 时先加载对应 MSVC 开发环境并设置 QTDIR。

```powershell
. E:\Qt\qtbase-dev\enable-dev-env.ps1
cmake --preset windows-msvc-release
cmake --build --preset windows-msvc-release --parallel 8
ctest --test-dir build/windows-msvc-release --output-on-failure
& .\tools\deploy-qt.ps1
& .\build\windows-msvc-release\examples\algorithmconsole\AlgorithmConsole.exe
```

部署脚本在 `windeployqt` 后递归补齐源码 Qt 的非系统 DLL（包括 Zstandard 和 ICU），并复制 MSVC runtime；部署完成后可直接双击启动，无需开发环境的 PATH。其他构建目录可通过 `-Executable <AlgorithmConsole.exe 路径>` 指定。

默认捕获 multimedia 默认输出设备。在“输出设备”中可选择扬声器、耳机或虚拟输出；“跟随系统默认”会随默认输出变化重连。指定设备断开时保留绑定并等待恢复，不改变 Windows 的默认音频设置。

系统输出模式增加“正在播放”面板，通过 GSMTC 显示播放器上报的曲名、歌手、封面和进度，支持自动或手动选择 Media Session。歌词优先查询 QQ 音乐、网易云音乐，再由 LRCLIB 补充，逐行高亮并显示来源；缺少歌词或播放位置时降级展示。媒体信息与输出设备混音分别处理，完整说明和验证命令见[当前播放信息与歌词](docs/design/now-playing.md)。

音源切到“麦克风”可实时分析默认或指定输入设备，复用同一频谱、节奏与效果配置。SDK 使用 `Source::microphone()` 或 `Source::microphone(endpointId)`，设备列表通过 `audioInputDevices()` 获取；完整说明见[麦克风采集](docs/design/microphone-capture.md)。

音源切到“混合采集（输出 + 输入）”后，可分别选择输出和输入设备。两路 PCM 对齐后进入同一套频谱和节奏分析。SDK 使用 `Source::mixed(outputEndpointId, inputEndpointId)`，省略任一 ID 时跟随对应方向的 Windows 默认设备。详见[统一音频会话](docs/design/realtime-session.md#混合采集)。

Qt 的“实时四轨分离”页使用进程内 C++ / ONNX Runtime / DirectML，无 Python 分析服务。性能选择统一为低延迟 / 平衡 / 质量，对应约 0.5 / 1 / 2 s 历史；默认平衡，由 SDK 同时配置处理周期和队列上限。旧模型质量与资源挡位入口已移除，仍支持按需四轨频谱、节奏和对齐录音。详见[分轨部署](examples/algorithmconsole/stems/README.md)与[三个性能挡位](docs/design/stem-performance-presets.md)。

效果面板默认256柱，可调柱数（16–2048，支持任意整数）、频段、峰宽、幅度曲线、谷底阈值、原生谱体比例和变窗响应，支持一键恢复确认默认值。修改参数自动响应，同一次界面刷新中的修改合并提交，由库内 Analysis Tick 统一应用。调参保留音乐播放位置；改变布局或观察窗重新积累频谱，独立节奏继续跟踪。面板显示准备、等待输入及实际应用状态；暂停时可修改目标，恢复输入后生效。

“打开音乐”默认进入系统 Music 文件夹。Ogg Vorbis（`.ogg/.oga`，单/双声道）无需额外 codec；其他文件格式由系统 Media Foundation 决定。文件上限十分钟，支持暂停、片段、循环和无声预览。完整解码只用于播放缓存，频谱随播放位置实时分析。

```powershell
& .\build\windows-msvc-release\examples\algorithmconsole\AlgorithmConsole.exe --file 'C:\Music\music.ogg'
& .\build\windows-msvc-release\examples\algorithmconsole\AlgorithmConsole.exe --output-device '{0.0.0.00000000}.{endpoint-guid}'
& .\build\windows-msvc-release\examples\algorithmconsole\AlgorithmConsole.exe --microphone
& .\build\windows-msvc-release\examples\algorithmconsole\AlgorithmConsole.exe --input-device '{0.0.1.00000000}.{endpoint-guid}'
& .\build\windows-msvc-release\examples\algorithmconsole\AlgorithmConsole.exe --mixed
```

## 公共 C++ 接口

可选分轨入口 [Stems.h](include/spectrum/Stems.h) 提供 `StemAnalyzer`，按“声部＋Feature”订阅，音频另用 `audioReader()` 读取。Qt 已使用该接口，并提供声部与特征筛选；多 reader 共享按需计算。仅构建原生 module 不需要 Qt，链接 `muse::Stems`；完整语义与安装用法见 [StemAnalyzer 接口](docs/design/stems-api.md)。

性能配置使用 `StemPerformance::LowLatency / Balanced / Quality`，包内对应 `Start-LowLatency.cmd / Start-Balanced.cmd / Start-Quality.cmd`。慢 mask 路线仅保留[历史实验记录](docs/design/fast-stem-visualization.md)，不再作为公开配置。


正式入口位于 [Realtime.h](include/spectrum/Realtime.h) 和 [Session.h](include/spectrum/Session.h)，不依赖 Qt 或 Windows 头文件。PCM 分析、每线程独立 reader、节奏事件和热配置见[实时核心](docs/design/realtime-core.md)，托管音源、错误与迁移约定见[统一会话](docs/design/realtime-session.md)。

```cpp
#include <spectrum/Realtime.h>

spectrum::AudioAnalyzer analyzer({48000, 2});
auto reader = analyzer.reader();
analyzer.push(interleavedFloatPcm, frameCount);
const auto& frame = reader.read();
```

分析器输入为 interleaved float PCM；`push/reset` 由一个指定线程串行使用，每个读取线程持有自己的 reader。返回引用有效到该 reader 下一次读取、移动或销毁；后台不会修改其缓存。最多 16 个用户 reader，独立消费最近 256 条节奏事件并报告丢失。默认输出 256 个 log bands，40–12000 Hz，hop 为 256 samples。输出柱高位于 [0, 1]，低采样率下实际频带受 Nyquist 限制。多声道分别分析后平均功率，反相立体声不会在分析前抵消。

`frame.rhythm` 提供原始低/中/高频能量、音头/重音状态、节拍状态与可选 BPM/相位估计，`frame.events` 提供本次读取期间的类型化事件。节奏使用显示处理前的 FFT power，显示调参和布局重建不会重置已跟踪节奏。Qt 已提供节奏面板；积累数秒且证据足够后才显示 BPM。算法来源与局限见 [RhythmFrame 说明](docs/design/rhythm-frame.md)。

```cpp
#include <spectrum/Session.h>

spectrum::AudioSession session;
auto reader = session.reader();
const auto started = session.start(spectrum::Source::systemOutput());
if (!started) { showError(started.error().message); }

spectrum::ConfigPatch patch;
patch.spectrum.peakWidth = 2;
const auto accepted = session.configure(patch);

const auto& state = reader.read();
session.stop();
```

会话构造后停止，启动音源后自行驱动分析。控制命令可跨线程调用，每个读取线程使用独立 reader；销毁前需结束其他成员调用。stop 同步等待旧任务释放，可重复调用并再次启动。暂停期间可准备参数，恢复后在库内 Tick 应用；停止保留目标。循环、重播和换源产生新 streamId，reader 与配置保留。设备运行错误进入 `input.error` 并自动重试，文件错误等待新的请求。`SpectrumAnalyzer`、`SourceConfig` 和会话 `snapshot()` 适配入口继续可用。

仅构建库不需要 Qt：

```powershell
cmake -S . -B build/core -G Ninja -DCMAKE_BUILD_TYPE=Release -DSPECTRUM_BUILD_DEMOS=OFF -DBUILD_TESTING=OFF
cmake --build build/core --parallel 8
cmake --install build/core --prefix build/sdk
```

安装后使用 `find_package(muse CONFIG REQUIRED)`，链接 `muse::muse`，并将安装目录加入 `CMAKE_PREFIX_PATH`。静态依赖由 target 传递。公共头路径统一为小写目录，例如 `<spectrum/Session.h>`；旧全局 SpectrumEngine/SpectrumProvider、ConsoleDemo 和研究原型已移除，迁移与清理范围见[仓库清理](docs/design/repository-cleanup.md)。

## 验证与打包

普通 CTest 不依赖真实设备或用户音乐，包含确认输出逐帧对照、分块一致性、反相声道、静音收敛、reset、输入校验，以及文件/会话生命周期和 Qt 启动检查。

Release 默认启用运行时 CPU 检测的四频带 AVX2 和可用时的 IPO/LTCG，不支持 AVX2 时自动回退。统一入口处理 30 秒 48 kHz stereo 的交付复测为 0.333 秒；额外 4 reader、双控制线程和热配置为 0.476 秒。稳态及配置应用的分析线程 C++ new/delete 检查为 0。读取复用 reader 缓存；创建 reader 和布局准备属于非实时操作。实际尾部耗时与测量边界见[统一会话交付记录](docs/design/realtime-session.md)，此前 DSP 优化见[性能记录](docs/design/engine-performance.md)。

```powershell
cmake --build --preset windows-msvc-release --target museCheck
& .\build\windows-msvc-release\tests\museCheck.exe --benchmark
& .\build\windows-msvc-release\tests\museCheck.exe --hardware 300
.\tools\package.ps1 -QtSource E:\Qt\qtbase-dev\src
```

打包脚本完成构建、测试、安装、Qt 插件与运行库部署，并收集依赖授权和对应项目源码。产物位于 `build/dist/`，解压后运行 `bin/AlgorithmConsole.exe`；manifest 记录源版本和文件 SHA256。用户音乐与 ignored 研究缓存不进入包。测试结果与限制见[交付验证](docs/design/production-engine-validation.md)，第三方来源见[授权记录](docs/THIRD_PARTY_NOTICES.md)。

## 研究记录

[Wallpaper 声部可视化](examples/wallpaper/README.md)使用 C++ 系统输出与 StemAnalyzer：Drums / Bass / Other 分别驱动背景电弧，Vocals 驱动底部频谱；支持当前曲目、专辑封面和同步歌词。运行 `./examples/wallpaper/build-native.ps1` 和 `node examples/wallpaper/server.mjs` 后打开 <http://127.0.0.1:8765/wallpaper/>。

历史原型保留在[清理前 commit](https://github.com/Italink/muse/tree/a38de3ce71ef12f4610f02fe5b1fd16cb4b4a45e/Demo/SpectrumMotionPrototype)。[第七轮记录](docs/design/spectrum-rhythm-iteration7.md)解释确认算法，[来源核查](docs/research/foo-strategy-provenance.md)记录 TF3RDL → foo_vis → 本项目的借鉴关系。清理前原型的 338 帧独立输出已固化为 [oracle](tests/fixtures/README.md)，正式库逐帧对照该 fixture。
