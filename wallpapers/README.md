# Wallpaper Package v1

一个 Wallpaper Package 对应一个目录，可整体复制或压缩分享。每个包包含一个 UTF-8 `wallpaper.json`、入口 HTML 和所需静态资源。muse 启动时扫描应用旁的 `wallpapers/` 和 `%LOCALAPPDATA%/muse/wallpapers/` 的直接子目录。

## 制作与导入

1. 复制 `spectrum-bars/`，在 `wallpaper.json` 中设置独立的 `id` 和显示名称。双击 `index.html` 查看合成频谱。
2. 将整个目录复制到 `%LOCALAPPDATA%/muse/wallpapers/`，从托盘退出 muse 后重新打开。
3. 在 Hub 搜索包的名称或 ID，点击缩略图查看详情，再点「应用壁纸」。
4. 从首页点当前壁纸缩略图进入设置。参数立即生效，「恢复默认」还原 Manifest 默认值。

## Manifest

| 字段 | 规则 |
| --- | --- |
| `schemaVersion` | 整数 `1`，标识 Manifest 格式 |
| `bridgeVersion` | 整数 `1`，标识 Web Bridge 协议 |
| `id` | 小写反向域名，例如 `io.muse.spectrum-bars`，作为跨机器稳定标识 |
| `name` | Hub 显示名称 |
| `version` | 可选字符串，建议用 SemVer，例如 `1.0.0` |
| `entry` | 包内相对 `.html` 路径 |
| `thumbnail` | 可选，包内相对 PNG、JPEG 或 WebP 路径，用于 Hub 卡片和分享目录 |
| `settings` | 设置数组，按声明顺序生成表单，允许为空 |

设置项有唯一 `key`（以字母开头，后接字母、数字或下划线）、显示用 `label`、`type` 和 `default`。支持 `boolean`、`color`（六位 `#RRGGBB`）、`number`（有限数，需声明 `min`、`max`、正数 `step`）和 `select`（非空 `options`，每项含唯一字符串 `value` 与 `label`）。默认值满足类型、范围和选项约束。Hub 读取已保存值时重新校验，缺失或非法值使用 Manifest 默认值。

设置项可用 `group` 指定 Hub 分组。需要选择分析输入的壁纸可声明 `audioSource`，选项值为 `mix`、`vocals`、`drums`、`bass`、`other` 或 `accompaniment`。可再声明 `stemPerformance`，选项为 `low`、`balanced`、`quality`。混音直接使用 WASAPI 分析。分轨由带模型的应用版本按需启动，准备中或不可用时发送空频带，Hub 显示状态。

`visibleWhen` 可将其他参数的 key 映射到一个值或一组允许值。所有条件满足时显示对应控件。隐藏控件保留其值，例如切回混音后仍记住分轨性能档。

可选 `parent` 引用同包另一个参数 key，将当前控件嵌套在该控制项下面；禁止未知引用、自引用和环。省略时 Hub 从 `visibleWhen` 推断最深控制项。父子归属优先于 `group`，整个子树保持同组同列；隐藏与切换不重置值。具体规则与验收见[参数布局原则](../docs/agents/parameter-layout.md)。

宿主还识别「壁纸示例」Manifest 中的分析参数 `analysisAdapt`、`analysisGainDb`、`analysisResponse`、`analysisPeakWidth`、`analysisContrast`、`analysisValleyFloor` 和 `analysisToneWeight`。这些参数作用于 SDK 分析输出。页面自己的 `gain` 和 `releaseMs` 等参数用于绘制。

入口与资源放在包目录内，`entry` 和 `thumbnail` 路径使用英文、数字、下划线或连字符命名，可包含用 `/` 分隔的子目录。Host 跳过格式或版本无效、入口缺失以及包含链接的包。同一 ID 优先使用内置包，分享副本要分配新 ID。发布时带齐本地资源，接收者可直接复制目录。

## Web Bridge v1

页面通过 `window.muse.addEventListener('message', handler)` 注册接收器，再以 `window.muse.postMessage({type: 'ready', version: 1})` 发送就绪消息。Qt Host 同时保留 `window.chrome.webview` 兼容别名。Host 仅接受当前包主页面的 `ready`。收到后先发送完整 `settings`，随后持续发送 `audio` 快照。修改设置时重新发送完整 `settings`。切换页面后重新握手。

```json
{"type":"settings","version":1,"values":{"accentColor":"#62D9FF","gain":1}}
```

```json
{"type":"audio","version":1,"streamId":"1","timeSeconds":3.25,"bands":[0.13,0.34,0.49],"beatPulse":0.3}
```

`bands` 按频率从低到高排列，长度由 Host 决定，元素在 `[0, 1]`，没有有效频谱时为空。`timeSeconds` 是当前 Audio Stream 的分析时间；换源后用新的 `streamId` 且重新累计时间。`beatPulse` 为 `[0, 1]` 的节拍脉冲强度，未跟踪到节拍时为 `0`。Host 合并待发送的快照，页面独立绘制并在静音时保持可用。首版消息以混音分析为输入。

Host 也可附带 `onsetPulse`，取值 `[0, 1]`，表示音头检测后随分析时间快速衰减的强度。可用于短促的亮度或尺度变化。页面兼容缺少该字段的 Host。

支持频谱源选择的 Host 在 `source` 返回当前输入，并在切换输入时改变 `streamId`。壁纸把 `streamId` 视为不透明字符串。

声明并启用 `showNowPlaying`、`showCover` 或 `showLyrics` 后，Host 可以发送 `media` 消息（曲名、歌手、专辑、封面 data URL、LRC）和 `mediaPosition` 消息（秒数位置、时长、播放状态和速率）。`media.lyricsResolved` 表示本次查询是否完成。歌词使用 Windows Media Session 的播放位置。参考包在频谱上方显示曲目信息，并在当前时点有同步歌词时显示歌词行。启用歌词后 Host 使用曲目信息查询 LRCLIB，并在缺少匹配同步歌词时尝试 QQ 音乐和网易云音乐。

## 低依赖创作与预览

[雨夜唱片店](rain-glass/) 使用局部视频播放左街人流，前景雨玻璃、景深与橱窗导光条实时绘制。频谱始终固定在橱窗中：「玻璃前」清晰，「玻璃后」漫射，两档的频带与时间响应相同。右侧窗台陈列当前唱片；橱窗左上横排歌名，歌手与雾写歌词排在下方，比标题向右收进一点。没有媒体时保留原来的空橱窗。双击包内 [preview.html](rain-glass/preview.html) 可用原创示例预览。

有封面时，建议从合成频谱预览中截取一帧，保存为约 640 × 360、至多 256 KiB 的静态图片，主体留在画面中央。缺少封面、路径校验失败或图片无法解码时，Hub 显示带壁纸名称的默认封面。封面随壁纸目录一起分享。

[壁纸示例](spectrum-bars/) 是独立参考包，以封面衍生配色、柔光、颗粒与暗角形成静态电影氛围，媒体信息与频谱集中在下方，上方保留桌面留白。原有音频、Engine 分析、频谱绘制、配色、布局和正在播放 25 项参数完整保留，新增背景、排版、光效和性能 35 项，以及默认开启的频带镜像，共 61 项。左右频带镜像与上下生长方向互相独立。稳定 ID `io.muse.spectrum-bars`、目录和已有设置 key 不变，原有配置继续有效。复制目录后即可用文本编辑器修改，直接双击 `index.html` 查看带合成曲目/封面/歌词的离线预览。同一入口在 Qt WebEngine 中使用真实 Bridge。通过 `?silent=1&empty=1` 检查无媒体静音画面，通过 `?gain=2&accentColor=%23FFCC00` 检查参数；Manifest 中的参数均可通过查询字符串传给独立预览。细节见包内 [README](spectrum-bars/README.md)。

低配置优先使用 Canvas 2D 和受限的渲染像素数。参考包默认 DPR 上限 1.5、频谱帧率上限 60 FPS，可切换 30 FPS 和像素倍率。背景只在封面或设置变化时更新，谱形不变或静音后停止实际重绘；歌词按下一行时间调度，不用常驻轮询刷新。复杂效果可用 WebGL2，建议提供可调渲染分辨率并实测，不将帧率上限等同于全机型满帧保证。分轨模型、独立浏览器和开发工具链无需随 Wallpaper Package 分发。
