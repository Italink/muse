# 当前播放信息与多来源逐行歌词

算法控制台 在系统输出模式显示“正在播放”面板，读取 GSMTC 提供的曲名、歌手、专辑、封面和播放位置。可以跟随系统当前媒体会话或手动固定播放器；系统未给出当前会话时，优先选择正在播放的 QQ 音乐或网易云音乐，再回退到其他可用会话。切换到文件、麦克风或停止模式会隐藏面板并取消歌词请求。

频谱继续分析所选输出设备的混音。媒体会话的切歌、暂停、seek 和歌词查询不重启音频分析，歌词按独立的 Media Playback Position 定位，见 [ADR 0004](../adr/0004-media-session-independent-of-audio-stream.md)。

## 歌词来源与匹配

QQ 音乐会话优先查询 QQ 音乐，其余会话优先查询网易云音乐，随后尝试另一个国内来源，最后使用 LRCLIB。界面显示实际返回歌词的来源。有可用同步歌词时显示当前行与前后行；只有普通歌词或缺少可用播放位置时静态展示。某个来源失败或没有匹配结果会继续查询其他来源。

QQ 的组合关键词搜索返回业务错误或无匹配候选时，会额外进行一次只按曲名搜索；两种查询的候选都必须通过相同的歌手、版本与时长校验。

| 来源 | 查询流程 |
| --- | --- |
| 网易云音乐 | `/api/search/get/web` 搜索曲目，按 ID 调用 `/api/song/lyric` 获取 LRC。 |
| QQ 音乐 | `music.search.SearchCgiService.DoSearchForQQMusicMobile` 搜索曲目，按 songmid 调用 `fcg_query_lyric_new.fcg` 获取 LRC，兼容 Base64 与 HTML entities。 |
| LRCLIB | `/api/get` 按曲目信息匹配；未命中时用 `/api/search` 去掉专辑过滤后筛选候选。 |

候选曲目须符合标准化后的曲名和歌手；曲名中的伴奏、Live、Remix 等版本文字保留，不能将不同版本当作同一首歌。双方都提供时长时，差值超过 4 秒的候选会被拒绝，专辑名和更接近的时长用于排序，最多尝试三个候选。多歌手匹配允许次序不同。这里接受保守的缺失结果，避免错误版本的时间轴造成歌词错位。

请求使用 Qt Network 异步执行，单次请求最多 5 秒，完整查询最多 15 秒；切歌时取消旧任务，通过请求代次阻止迟到结果覆盖新曲目。按 origin 控制请求间隔和 Retry-After 冷却，来源长时间限流时先尝试其他来源。进程内最多缓存 64 首曲目的结果，关闭程序后不保留歌词；“重试歌词”会绕过结果缓存。

实现使用各平台当前可匿名访问的接口，不读取播放器账号或 Cookie，也不依赖额外代理服务。QQ 和网易接口不是承诺稳定性的公开开发者 API，平台调整时可能需要更新 adapter；不可用时仍保留其他来源和明确的错误状态。[QQ adapter 请求结构参考](https://github.com/WXRIW/Lyricify-Lyrics-Helper/blob/master/Lyricify.Lyrics.Helper/Providers/Web/QQMusic/Api.cs)、[LRCLIB 官方 API](https://lrclib.net/docs.txt)

## 代码与线程

- `examples/algorithmconsole/nowplaying/MediaSessionSource.*`：独立 MTA 工作线程读取 GSMTC，订阅属性变化并定期校正；封面读取与元数据调用可以取消。
- `MediaModel.*`：独立的媒体时间锚点、暂停与恢复、seek、LRC 解析和行定位。
- `LyricsProviders.*`：来源响应解析、候选筛选与歌词解码。
- `LyricsClient.*`：异步查询、来源回退、限流、超时和缓存。
- `NowPlayingPanel.*`：Qt 展示，100 ms 刷新；muse 正式库不新增 Qt Network 或歌词依赖。

部署时需要 Qt6Network 和 TLS backend；`tools/deploy-qt.ps1` 通过 windeployqt 收集它们，本机部署包含 Windows Schannel backend。

## 验证

2026-11-13，MSVC Release 编译通过，10 项 CTest 通过。歌词测试使用本地 HTTP fixture 验证中文请求、QQ Base64 解码、歌手/版本/时长筛选、来源失败回退、LRCLIB 搜索回退、跨曲目限流冷却、缓存以及迟到响应取消；普通 CTest 不访问真实歌词服务。

此前使用 QQ 音乐 22.52 的实际 GSMTC 会话验证了曲名、专辑封面和播放位置。中文曲目《凉夜如水》／一只白羊（211.344 秒）在 LRCLIB 无匹配；本次通过编译后的 LyricsClient 分别查询两个国内来源，网易云返回 40 个逐行时间标记，QQ 返回 42 个。该结果验证歌词来源，不代表已安装并验证网易云桌面客户端的 GSMTC 字段。

诊断程序是显式构建的手动验证入口，输出 metadata、来源、时间标记数量和错误，不输出完整歌词：

```powershell
cmake --build build/windows-msvc-now-playing --target SpectrumNowPlayingCheck
& .\build\windows-msvc-now-playing\bin\SpectrumNowPlayingCheck.exe --player QQMusic.exe --lyrics --seconds 15
& .\build\windows-msvc-now-playing\bin\SpectrumNowPlayingCheck.exe --title '凉夜如水' --artist '一只白羊' --album '凉夜如水' --duration 211.344 --lyrics --lyrics-source netease --seconds 20
& .\build\windows-msvc-now-playing\bin\SpectrumNowPlayingCheck.exe --title '凉夜如水' --artist '一只白羊' --album '凉夜如水' --duration 211.344 --lyrics --lyrics-source qq --seconds 20
```

本次为了保留运行中的旧程序，独立构建目录将可执行文件输出到 `build/windows-msvc-now-playing/bin/`；默认 preset 的布局仍按 README。两个实际来源可能因网络、曲库覆盖、曲目版本或平台接口变化而缺失结果。
