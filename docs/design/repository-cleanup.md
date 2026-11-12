# 仓库清理与小写目录迁移

日期：2026-11-13。按用户要求删除废弃代码、清理未使用的第三方部分，并将受版本控制的文件夹统一为小写。用户确认保留仍在使用的依赖。本轮基于已交付的 `a38de3c`，不修改另一个工作区中尚未提交的 WebBenchmark 等改动。

## 保留与删除

| 范围 | 处理及依据 |
| --- | --- |
| 正式库 `src/spectrum/` | 保留 Analysis、Realtime、Rhythm、Session、内部实现及既有 DSP；文件路径同步，算法不变 |
| 旧全局引擎 | 删除根层 12 个 AudioCapture、SpectrumEngine、SpectrumAnalyser、SpectrumProvider、RhythmProvider、Utils 文件；Qt 与统一会话已使用正式库，旧 ConsoleDemo 是唯一运行消费者 |
| 旧 ConsoleDemo | 删除；默认只构建当前 QtDemo |
| 研究原型 | 删除重复的窗口、音源处理与 22 候选分析器；其独立 oracle 先固化再移除，源码保留在历史 commit |
| 研究执行脚本 | 删除仅服务于退休原型/页面的 15 个 C++、Python、CJS 文件；保留研究文档、图表和原始结果 JSON，源码链接指向历史 commit |
| FFTW | 原 3,500 文件中删除 2,990 个未参与当前 profile 的文件，减少 11,329,562 bytes；保留所用数值实现、feature probes、构建/package 模板和授权，新增 vendor 说明 |
| stb_vorbis | 正式 Ogg 解码仍使用，保留源码、固定版本信息和授权 |
| Zstandard | 保留 Qt runtime 所需的两份来源/授权文件；仓库中没有待删除的 zstd DLL 或数值实现 |

FFTW 固定为当前实际使用的 double、单线程 scalar 静态 profile；删除上游 generator、Autotools、MPI/threads、未使用的 SIMD codelets、benchmark 与文档，不再暴露已删除模块的构建选项。SpectrumEngine 的运行时 AVX2 音调核独立保留。完整原树位于 [a38de3c](https://github.com/Italink/SpectrumEngine/tree/a38de3ce71ef12f4610f02fe5b1fd16cb4b4a45e/3rdparty/fftw3)，具体说明见 [vendor README](../../3rdparty/fftw3/README.md)。

## 目录与使用方式

| 原目录 | 当前目录 |
| --- | --- |
| `Src/Spectrum` | `src/spectrum` |
| `Demo/QtDemo` | `demo/qtdemo` |
| `Tests` | `tests` |
| `3rdParty` 引用 | `3rdparty` |
| SDK `lib/cmake/SpectrumEngine` | `lib/cmake/spectrumengine` |
| SDK `share/doc/SpectrumEngine` | `share/doc/spectrumengine` |
| SDK `share/licenses/SpectrumEngine` | `share/licenses/spectrumengine` |

Windows 的大小写改名经由临时目录两步完成，Git 能记录改名。源码、CMake、安装、打包、测试与当前文档均同步引用；历史 URL 保持对应 commit 的原始路径。CMake target、C++ 类型与文件名不因文件夹整理而改名。

公共 include 改用小写目录：

```cpp
#include <spectrum/Realtime.h>
#include <spectrum/Session.h>

spectrum::AudioSession session;
auto reader = session.reader();
const auto started = session.start(spectrum::Source::microphone());
```

`find_package(SpectrumEngine CONFIG REQUIRED)` 与 `SpectrumEngine::SpectrumEngine` target 保留。旧的全局 `SpectrumEngine.h` / provider 不再安装；`spectrum::SpectrumAnalyzer`、`SourceConfig` 与会话 snapshot 仍被当前库和兼容检查使用，继续保留。迁移 include 与删除旧全局入口是本次清理的使用变化。

```powershell
. E:/Qt/qtbase-dev/enable-dev-env.ps1
cmake --preset windows-msvc-release
cmake --build --preset windows-msvc-release --parallel 8
ctest --test-dir build/windows-msvc-release --output-on-failure
& ./build/windows-msvc-release/demo/qtdemo/QtDemo.exe --microphone
```

所有仓库文件夹均使用小写。ignored 构建缓存和历史运行包是生成物，可使用全新 build 目录构建；不将其内容作为仓库命名规则检查对象。FFTW 最低 CMake 已提升到 3.16，原 `CMAKE_POLICY_VERSION_MINIMUM=3.5` 兼容开关从 preset 移除。

## Oracle 与验证

在删除前编译旧 MotionAnalyser，以其确认的第 20 号分支生成 338 帧 44.1 kHz stereo 输出，保存为 [confirmed-spectrum.csv](../../tests/fixtures/confirmed-spectrum.csv)。测试重放相同合成 PCM，逐帧检查时钟、RMS、输入电平适应与全部 64 柱，容差仍为 `1e-12`。fixture 不是被测正式分析器自己生成的结果；来源、SHA256 与 warmup 见 [fixture 说明](../../tests/fixtures/README.md)。

使用全新的 `build/cleanup-native`、`build/cleanup-scalar`、`build/cleanup-asan` 构建，避免旧路径对应对象掩盖缺失依赖。Native/AVX2 9/9、scalar 7/7、ASan 7/7 全部通过，固定 oracle 在三种构建中通过；FFTW 清理前后生成的配置宏一致。独立安装 consumer 通过 PCM、Ogg、新旧 namespace 内入口和实际麦克风检查，48 kHz stereo、96 柱热配置及切流保持正常。

解压运行包的 103 个 manifest 文件 SHA256 全部一致，包内目录均为小写。只保留包内 bin 和 Windows 系统目录的 PATH 时，包内 SDK 独立构建、PCM/Ogg、Qt 文件截图及默认/指定麦克风检查通过。SDK 不含退休的全局头文件。

## Standards

独立 review agent 核对 `a38de3c...471e0da`，未发现代码规范问题或需要报告的 smell。18 个正式 runtime 文件与基线 blob 完全一致，保留的 FFTW `.c/.h` 内容未变化，受控目录全部小写；中文编码、include 和当前构建路径检查通过。

初审发现 fixture 的公布 SHA256 对应 CRLF 工作文件，而 Git blob 使用 LF；已在 `adacb8e` 增加 `.gitattributes` 固定 CSV 为 LF，并在 README 分别记录规范化与原始生成 hash。增量复核确认工作文件与 Git blob 一致，0 项未解决问题。

## Spec

另一独立 review agent 确认清理范围符合用户“仅清理未使用部分”的选择，活跃依赖和正式算法保留，oracle 独立性、目录迁移、安装及 consumer 同步。初审同样指出 hash 的文档问题，修复后复核确认解决；没有发现功能缺陷或明显 scope creep。

Standards：1 项文档问题已修复、0 项未解决；Spec：1 项文档问题已修复、0 项未解决确认缺陷。
