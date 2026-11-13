# 媒体会话独立于音频流

状态：accepted，已在 QtDemo 实现。日期：2026-11-13。

对应 spec：[GitHub Issue #11](https://github.com/Italink/SpectrumEngine/issues/11)。

QtDemo 的曲目信息、专辑封面和逐行同步歌词属于所选 Media Session；频谱仍属于输出设备混音对应的 Audio Stream。两者分别标识和计时：歌词使用 Media Playback Position，外部播放器切歌、暂停、seek 或歌词查询完成均不单独触发分析输入重启，也不据此更换 `streamId`。媒体信息读取与歌词查询在音频分析路径之外完成。

相对于以外部曲目变化划分分析流，这一边界保留了输出设备混音的连续性；多个播放器、通知声和游戏声音可能共享同一输入，无法由单个 Media Session 定义其完整内容。它同时避免将播放器状态和网络请求引入实时分析的生命周期。

本决策澄清 [ADR 0003](0003-stream-scoped-analysis-clock.md) 中“切歌”的适用范围：引擎自身输入内容切换、重播或实际输入不连续仍按原有规则划分 Audio Stream；连续采集系统输出时，仅外部媒体元数据发生变化不等于分析输入已经切换。
