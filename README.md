# SpectrumEngine

Windows 上的 C++17 音频频谱项目，通过 WASAPI 采集音频，使用随仓库提供的 FFTW 计算频谱，并提供 ConsoleDemo 与 Qt Widgets Demo。

## 构建环境

本次验证使用 Windows x64、MSVC 2022、Windows SDK 10.0.26100.0、CMake 4.4.2、Ninja 1.13.2，以及源码构建的 Qt 6.13.0-alpha1（qtbase dev）。使用该 Qt 版本时，CMake 至少需要 3.25。

本机 Qt 安装目录为 `E:\Qt\qtbase-dev\install`。在仓库根目录执行：

```powershell
. E:\Qt\qtbase-dev\enable-dev-env.ps1
cmake --preset windows-msvc-release
cmake --build --preset windows-msvc-release --parallel 16
```

使用其他 Qt 安装时，先打开 MSVC x64 Developer PowerShell，将 Qt 的 `bin` 与 Ninja 加入 PATH，并将 `QTDIR` 设置为 Qt 安装目录。中文 MSVC 环境应使用 UTF-8 控制台编码，确保 Ninja 正确读取头文件依赖。

[CMakePresets.json](CMakePresets.json) 通过 `QTDIR` 查找 Qt，并设置 `CMAKE_POLICY_VERSION_MINIMUM=3.5`，使旧版 FFTW 的 CMake 配置能在 CMake 4 上执行。配置时可能出现旧 policy 的 deprecation 提示。

## 构建产物

| 路径 | 产物 |
| --- | --- |
| `build/windows-msvc-release/SpectrumEngine.lib` | 引擎 static library |
| `build/windows-msvc-release/3rdParty/fftw3/fftw3.lib` | FFTW static library |
| `build/windows-msvc-release/Demo/ConsoleDemo/ConsoleDemo.exe` | ConsoleDemo |
| `build/windows-msvc-release/Demo/QtDemo/QtDemo.exe` | QtDemo |

QtDemo 的运行依赖可通过以下命令部署到可执行文件所在目录；本次构建已完成部署：

```powershell
windeployqt --release --no-translations .\build\windows-msvc-release\Demo\QtDemo\QtDemo.exe
```

## 运行

```powershell
& .\build\windows-msvc-release\Demo\QtDemo\QtDemo.exe
```

Demo 使用枚举到的第一个音频输出设备进行 loopback 采集。运行时需要可用的 Windows 音频输出设备，播放音频后可查看频谱。

本次验证覆盖配置、编译、链接、preset 重复构建与 Qt 运行依赖部署；尚未验证实际音频采集和界面交互。本次构建日志保存在 `build/windows-msvc-release/logs/`。

## 频谱运动对比原型

[SpectrumMotionPrototype](Demo/SpectrumMotionPrototype/README.md) 提供两轮各七行的实时同源对比：默认“宽峰谱形”比较幅度标度、邻频平均、保峰包络与峰谷整形；“时间与联动”保留首轮回落/反弹实验。支持音乐文件、系统声音、诊断信号、片段重播、冻结观察及调参。在仓库根目录执行：

```powershell
.\Demo\SpectrumMotionPrototype\run.ps1
```

原型以修正频谱为共同基础，第二轮参照用户指定的 AE 左上成簇宽峰画面。可运行性、音频链路及若干标度/峰宽数值检查已完成，真实多风格音乐的视觉优胜方案仍待试用。
