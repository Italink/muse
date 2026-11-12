# Qt 原型的 Ogg Vorbis 文件支持

原型与实验脚本已从当前构建移除；本页相关源码和命令对应[清理前快照](https://github.com/Italink/SpectrumEngine/tree/a38de3ce71ef12f4610f02fe5b1fd16cb4b4a45e)。当前入口与迁移见[仓库清理](repository-cleanup.md)。

日期：2026-11-12。用户提供 Music 文件夹中的实际 `.ogg` 文件，本轮检查并接入内置解码；已确认的“变窗 · 重叠覆盖”分析算法及其参数保持原值。

## 支持范围与实现

提供的 6 个 `.ogg` 都是标准 Ogg Vorbis、44.1 kHz、双声道。原 Windows Media Foundation 路径打开失败，返回 `0xc00d36c4`。现按文件头 `OggS` 选择内置 Vorbis 解码，其余文件继续走原 Media Foundation 路径。

解码器采用 [nothings/stb](https://github.com/nothings/stb) 的 `stb_vorbis.c`，固定 commit `4e9b368bfc071e97206ea5c6adba68dd0cbf8897`，源码版本标记 v1.22。源码、原授权及 SHA256 记录在 [3rdparty/stb_vorbis](../../3rdparty/stb_vorbis/README.md)。解码器静态链接到 Qt 程序，不需要运行 FFmpeg 或另外安装 Windows Ogg codec。

文件通过 Windows 宽字符 API 打开，再将 `FILE*` 交给解码器，支持中文及带空格的路径。逐块解码到交错 float PCM，保留采样率和声道数，沿用现有播放器与实时分析。读取期间支持取消，保留 10 分钟时长和采样率边界；完整解码用于播放缓存，不对未来音频预计算特征。

当前启用单/双声道 Ogg Vorbis（`.ogg/.oga`）。Ogg Opus、多声道 Ogg、chained Vorbis 和旧式 floor 0 不属于此实现的支持范围。多声道 Ogg 明确报错，避免进入未通过验证的解码路径。上游声明开头的 lossless sample-truncation 不受支持，因此未承诺所有文件的起始裁剪都与其他 decoder sample-exact。

“打开音乐”筛选已加入 `.ogg/.oga`，默认打开系统 Music 文件夹。已重启 Qt 窗口并加载用户提供的第一首 Ogg，声音播放和主方案频谱均正常推进；文件按原样读取，未修改用户的音乐文件。

## 已完成的检查

- 6 首实际 Ogg 全部完成解码，与 FFmpeg 输出的采样数一致；float PCM 的 RMS 误差约为 `6.30e-8` 到 `9.16e-8`。FFmpeg 只作为测试参考，不是程序运行依赖。
- 中文、空格、括号等文件名可正常打开。
- 单声道 Vorbis 另作解码检查；多声道 Ogg 明确拒绝。
- 截断文件返回错误；取消加载及时停止；601 秒文件在分配完整 PCM 前被时长限制拒绝。
- 原 MP4 / AAC 的 Media Foundation 解码回归通过，时长仍为约 29.1178 秒。
- 同一参考素材前 1371 帧与已确认的“变窗 · 重叠覆盖”快照逐帧比较，时间及全部 64 个频带高度的最大差均为 0。
- Qt 实际以 Windows platform 启动，文件音频开启、默认第 20 行，约 125.428 秒的 Ogg 文件正常播放并产生非零频谱。

用户音乐文件、完整解码 PCM、测试生成文件及带文件名的详细结果只保存在 ignored 的 `build/research/ogg-support/`。仓库只记录格式与验证摘要。

## 构建与复查

```powershell
. E:\Qt\qtbase-dev\enable-dev-env.ps1
cmake --build --preset windows-msvc-release --target SpectrumMotionPrototype SpectrumAudioDecodeCheck SpectrumMotionCapture --parallel 8
& .\build\windows-msvc-release\demo\SpectrumMotionPrototype\SpectrumAudioDecodeCheck.exe '音乐路径.ogg'
.\demo\SpectrumMotionPrototype\run.ps1 -AudioFile '音乐路径.ogg'
```

[SpectrumAudioDecodeCheck](https://github.com/Italink/SpectrumEngine/blob/a38de3ce71ef12f4610f02fe5b1fd16cb4b4a45e/docs/research/experiments/audio-decode-check.cpp)输出采样率、声道、帧数、时长、RMS 和 peak；可额外给定 raw float 输出路径，供参考 decoder 比较，或传入 `--cancel` 检查取消。研究采集器新增 `SpectrumMotionCapture` CMake target，自动链接同一内置解码器，替代旧的手动链接命令。
