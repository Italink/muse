# Qt 实时捕获输出设备

原型与实验脚本已从当前构建移除；本页相关源码和命令对应[清理前快照](https://github.com/Italink/SpectrumEngine/tree/a38de3ce71ef12f4610f02fe5b1fd16cb4b4a45e)。当前入口与迁移见[仓库清理](repository-cleanup.md)。

日期：2026-11-12。为现有系统声音路径补充输出设备选择与重连，分析算法及参数保持已确认的“变窗 · 重叠覆盖”。

## 使用方式

音源选择“实时捕获 · 输出设备”，在“捕获设备”中选择扬声器、耳机、显示器音频或虚拟输出，然后在该设备上播放音乐。采集通过 WASAPI Loopback 读取输出混音，不重新播放捕获到的声音。

- “跟随系统默认”使用 Windows multimedia 默认输出，默认设备切换后自动重连。
- 选择具体设备时按 endpoint ID 绑定，不改变 Windows 默认输出。设备断开后保留选择，等待原设备恢复；不会静默切换到其他设备。
- 列表仅包含 active render endpoints，每 2 秒刷新一次，也可点击“刷新设备”。设备菜单打开时暂缓自动刷新。
- 捕获目标每 500 ms 检查一次，采集异常后间隔 500 ms 重试。重新连接后按设备 mix format 的采样率重建分析器。
- 无声音时显示所选设备名称及等待提示；文件和合成音源模式下禁用捕获设备控件。

默认启动即实时捕获。也可指定设备 ID：

```powershell
.\demo\SpectrumMotionPrototype\run.ps1 -OutputDeviceId '{0.0.0.00000000}.{endpoint-guid}'
```

## 验证

```powershell
. E:\Qt\qtbase-dev\enable-dev-env.ps1
cmake --build --preset windows-msvc-release --target SpectrumMotionPrototype SpectrumLoopbackCheck --parallel 8
& .\build\windows-msvc-release\demo\SpectrumMotionPrototype\SpectrumLoopbackCheck.exe --list
& .\build\windows-msvc-release\demo\SpectrumMotionPrototype\SpectrumLoopbackCheck.exe '音乐路径.ogg'
```

[硬件检查器](https://github.com/Italink/SpectrumEngine/blob/a38de3ce71ef12f4610f02fe5b1fd16cb4b4a45e/docs/research/experiments/loopback-device-check.cpp)使用实际 AudioSession、设备枚举和 WASAPI，检查无效 ID 报错、切回默认设备后恢复、音频分析推进和逐个显式选择设备。传入音乐时额外短暂播放该文件，确认默认设备采集得到非零频谱；不改变系统默认设备。

本机 6 个 active 输出均成功建立采集；其中 5 个为 48 kHz，虚拟输出为 44.1 kHz。默认设备捕获用户提供的 Ogg 时，第 20 行最大柱高约 0.935，输入峰值 RMS 约 -7.52 dBFS。断开真实硬件及更改 Windows 默认输出的自动恢复仍需对应环境下验证；本轮没有切换用户的系统默认设备。

Qt 指定设备和 Ogg 文件无声预览均通过实际窗口快照检查；同一参考素材前 1371 帧的时间及全部 64 个主方案频带高度与已确认快照最大差均为 0。

详细状态、截图和带设备名称的本机结果保存在 ignored 的 `build/prototype-checks/output-devices/`。
