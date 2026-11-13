# 当前播放歌曲、歌词与专辑封面：开源方案调研

核查日期：2026-11-13。以 Windows 和本仓库的 C++ 使用场景为主，依据官方文档、项目 README 与公开源码核验。本次未在各播放器上做兼容性实测。

## 结论

如果记忆来自桌面歌词、桌面美化组件，最值得核对的名字是 **Rainmeter 的 NowPlaying** 和 **WebNowPlaying / WebNowPlaying-Redux**。前者官方文档确实同时列出 `Title`、`Cover`、`Lyrics`；后者提供读取、控制浏览器及受支持桌面播放器的框架，并有可供 C/C++ 调用的独立 C library。这里只是在匹配用户的描述，不能确定用户记忆中的具体项目。[NowPlaying 文档](https://docs.rainmeter.net/manual/measures/nowplaying/)、[WebNowPlaying 介绍](https://wnp.keifufu.dev/what-is-webnowplaying)、[WebNowPlaying-Library](https://github.com/keifufu/WebNowPlaying-Library)

对于 Windows 原生实现，核心 API 名称是 **GSMTC（Global System Media Transport Controls）**。它能读取接入 SMTC 的播放器所发布的曲目信息和缩略图，但其标准 media properties 没有歌词字段。歌词应另外匹配，例如通过 LRCLIB 获取；不能将“读取当前播放元数据”理解为“任意播放器都能直接读取歌词”。[Microsoft session manager](https://learn.microsoft.com/en-us/uwp/api/windows.media.control.globalsystemmediatransportcontrolssessionmanager?view=winrt-26100)、[Microsoft media properties](https://learn.microsoft.com/en-us/uwp/api/windows.media.control.globalsystemmediatransportcontrolssessionmediaproperties?view=winrt-26100)、[LRCLIB API](https://lrclib.net/docs.txt)

## 候选对照

| 方案 | 形态与 license | 曲名、歌手、专辑封面 | 歌词能力与适用范围 |
| --- | --- | --- | --- |
| [Rainmeter NowPlaying](https://docs.rainmeter.net/manual/measures/nowplaying/) | Rainmeter 内置 measure，历史上称 plugin；Rainmeter 为 GPL v2。[源码仓库](https://github.com/rainmeter/rainmeter) | 文档提供 `Title`、`Artist`、`Album`、`Cover`，依赖受支持的播放器接口。 | 有 `Lyrics` 类型，但实际去 Letras 搜索，并非读取播放器现有歌词；适合 Rainmeter skins。 |
| [WebNowPlaying-Library](https://github.com/keifufu/WebNowPlaying-Library) | C library，MIT；可编写自己的 adapter。 | `wnp_player_t` 包含 `title`、`artist`、`album`、`cover`、`position`、`duration`。[公开 header](https://github.com/keifufu/WebNowPlaying-Library/blob/main/include/wnp.h) | 所核验 header 无 lyrics 字段，需单独接歌词来源；适合 C/C++ 及 Rainmeter、OBS 等集成。 |
| [WindowsMediaController](https://github.com/DubyaDude/WindowsMediaController) | C#/.NET wrapper，MIT；NuGet 名为 `Dubya.WindowsMediaController`。 | README 明确提供曲名、作者、thumbnail，并封装 session、播放状态和 timeline 变化事件。 | 沿用 GSMTC media properties，无统一歌词读取能力；适合 .NET 项目。 |
| [GSMTC + C++/WinRT](https://learn.microsoft.com/en-us/uwp/api/windows.media.control.globalsystemmediatransportcontrolssessionmanager?view=winrt-26100) | Windows 系统 API；[C++/WinRT](https://github.com/microsoft/cppwinrt) 为 Microsoft 的 MIT 开源语言投影。 | `TryGetMediaPropertiesAsync()` 获取 `Title`、`Artist`、`AlbumTitle`、`Thumbnail`；还可读取播放状态和 timeline。 | 歌词另接 LRCLIB、播放器专有接口或本地文件。适合本仓库原生 Windows C++ 路径。[Microsoft C++ 示例](https://devblogs.microsoft.com/oldnewthing/20231108-00/?p=108980) |

### NowPlaying 与 WebNowPlaying 的区别

NowPlaying 当前是 Rainmeter 内置 measure，旧 skin 中的 `Plugin=NowPlaying` 写法仍然兼容。其 `Lyrics` 通过 MP3 的 Artist 与 Title 标签搜索 Letras，返回首个匹配；不能据此保证中文曲库、逐行时间轴或实时可用性。播放器支持也有完整与部分支持之分，例如 foobar2000 需要额外的 `foo_cad` plugin。[官方说明与支持列表](https://docs.rainmeter.net/manual/measures/nowplaying/)

WebNowPlaying 最初用于把浏览器媒体信息提供给 Rainmeter，后来加入桌面播放器支持。当前官方生态包括 browser extension、adapter library，以及 Rainmeter、OBS、CLI adapters。[官方介绍](https://wnp.keifufu.dev/what-is-webnowplaying)

WebNowPlaying 的 desktop 支持在所查文档中限于 Windows，读取已接入 Windows media controls 的桌面播放器；浏览器由 extension 路径处理，desktop 路径明确排除浏览器，避免冲突。可读取哪些字段、可执行哪些操作仍由播放器实现决定。[Desktop Players](https://wnp.keifufu.dev/desktop-players)

新的集成应看当前 [WebNowPlaying-Library](https://github.com/keifufu/WebNowPlaying-Library) 及其 header；旧的 C# [WebNowPlaying-Adapter-Library](https://github.com/keifufu/WebNowPlaying-Adapter-Library) 已归档，并在 README 中要求改用新库。当前 header 的 `cover` 为本地 PNG 路径，也可能为空；其公开播放器数据结构没有歌词字段。[wnp.h](https://github.com/keifufu/WebNowPlaying-Library/blob/main/include/wnp.h)

## Windows 原生读取范围

GSMTC 的 session manager 从 Windows 10 version 1809 / build 17763 引入。`GetSessions()` 枚举接入 SMTC 的可用 sessions；`GetCurrentSession()` 返回系统认为用户最可能想控制的 session。它不保证就是唯一正在发声的音乐播放器，多应用同时播放时应允许用户选择来源，并结合各 session 的播放状态判断。[Microsoft API](https://learn.microsoft.com/en-us/uwp/api/windows.media.control.globalsystemmediatransportcontrolssessionmanager?view=winrt-26100)

Microsoft 官方 C++ 示例使用 `<winrt/Windows.Media.Control.h>`，通过 `RequestAsync()` 获取 manager，再读取各 session 的 metadata、timeline 和 playback info。文章明确指出：这些信息来自播放器，播放器可以选择提供多少信息。因此曲名、封面和进度缺失都应视为正常情况；GSMTC 不是通过录音或听歌识曲恢复这些字段。[Raymond Chen 的官方示例](https://devblogs.microsoft.com/oldnewthing/20231108-00/?p=108980)

这里的“专辑图标”更准确地对应 artwork / cover art。GSMTC 的 `Thumbnail` 是当前媒体关联的缩略图流引用，并不承诺始终是完整、高分辨率专辑封面。其属性清单包括 `AlbumArtist`、`AlbumTitle`、`Artist`、`Thumbnail`、`Title` 等，但没有 Lyrics。[Media properties 清单](https://learn.microsoft.com/en-us/uwp/api/windows.media.control.globalsystemmediatransportcontrolssessionmediaproperties?view=winrt-26100)

## 歌词来源

**LRCLIB** 提供独立 HTTP API。`GET /api/get` 按曲目匹配歌词，必需 `track_name` 与 `artist_name`，推荐提供 `album_name`、`duration` 提高匹配精度；返回值包括普通文本 `plainLyrics` 和带行时间戳的 LRC `syncedLyrics`，也可能无匹配。它不负责发现电脑当前播放的歌曲，须先从 GSMTC 或其他 adapter 得到曲目信息。[LRCLIB API](https://lrclib.net/docs.txt)

LRCLIB 匿名调用无需 API key，但要求标识客户端，并在限流时遵守 `Retry-After`。集成时宜在切歌后查询、缓存结果，以播放器 timeline 推进歌词显示；上述缓存与更新方式是基于 API 能力提出的实现建议，尚未落地。[客户端要求](https://lrclib.net/docs.txt)

如果需要更复杂的逐字歌词和中文平台格式，可进一步参考 **[Lyricify Lyrics Helper](https://github.com/WXRIW/Lyricify-Lyrics-Helper)**。它是 Apache-2.0 的 .NET 歌词工具库，提供歌词搜索、匹配、获取及解析，支持 LRC、QRC、KRC、YRC、TTML 等格式。它属于歌词处理层，不能替代系统当前播放 session 的发现。

## 对 SpectrumEngine 的建议

若目标是给现有 Windows C++ 可视化增加当前曲名、封面与同步歌词，建议先验证 **C++/WinRT + GSMTC → 曲目信息与 timeline → LRCLIB → 歌词显示**。这条路径可直接使用原生 API；Microsoft 已提供读取其他应用播放信息的 C++ 示例。若希望同时接入浏览器 extension、Rainmeter/OBS 生态，则优先评估 **WebNowPlaying-Library + 独立歌词来源**。这是调研后的选型建议，不构成本仓库已采用的架构决策。[Microsoft 示例](https://devblogs.microsoft.com/oldnewthing/20231108-00/?p=108980)、[WebNowPlaying adapter library](https://github.com/keifufu/WebNowPlaying-Library)、[LRCLIB](https://lrclib.net/docs.txt)

兼容性验证应至少覆盖目标播放器的曲名/歌手/封面缺失、暂停与 seek、切歌、多个 session，以及歌词未匹配。歌词对齐效果取决于播放器实际提供的 timeline 和所匹配版本；本次来源核查不能替代这些实测。[Microsoft 对播放器信息来源的说明](https://devblogs.microsoft.com/oldnewthing/20231108-00/?p=108980)

若将来需要 Linux，可另看 [playerctl](https://github.com/altdesktop/playerctl)：它是控制实现 MPRIS D-Bus interface 的播放器的 CLI/library，也可读取当前曲名、歌手等 metadata，license 为 LGPL-3.0。它是另一个平台入口，本报告不将其视为 Windows 方案。
