# 离线渲染参数、曲目提取与排错参考

本文件是 [muse-render](../SKILL.md) 的按需查阅手册，字段名、取值范围与查找顺序均与当前 `muse` 宿主实现严格对齐。实际调用前仍应以运行中宿主 `tools/list` 返回的 `inputSchema` 为准。

## 1. MCP 工具与精确参数

### `muse_start_render`

提交异步离屏渲染任务（单任务独占，不修改桌面状态与 `settings.json`）。

| 字段 | 类型 | 必填 | 默认值与约束 |
| --- | --- | --- | --- |
| `audioPath` | `string` | 是 | ≤ 4096 字符；本机可读音频文件（Ogg Vorbis 或 Windows Media Foundation 支持格式，如 MP3/WAV/FLAC/M4A/AAC）；不可与 `outputPath` 指向同一文件 |
| `outputPath` | `string` | 是 | ≤ 4096 字符；本机可写 `.mp4` 文件路径，父目录须已存在且不可为目录；编码时先落同目录临时文件 `.{filename}.muse-{jobId}.tmp.mp4`，成功后原子提交 |
| `overwrite` | `boolean` | 否 | 默认 `false`；目标已存在时拒绝静默覆盖，仅在用户明确允许时设为 `true` |
| `wallpaperId` | `string` | 否 | ≤ 256 字符；省略时使用当前选中壁纸 |
| `wallpaperSettings` | `object` | 否 | 按目标壁纸 Manifest 校验的参数 patch |
| `resetWallpaperSettings` | `boolean` | 否 | 默认 `false`；`true` 从 Manifest 默认值起步，`false` 从当前已保存快照起步再叠 patch |
| `width` | `integer` | 否 | 默认 `1920`；`256–7680` 内正偶数（H.264 `yuv420p` 约束） |
| `height` | `integer` | 否 | 默认 `1080`；`256–4320` 内正偶数 |
| `fps` | `number` | 否 | 默认 `60`；有限数 `[1, 120]`；离线模式覆盖壁纸与挂件自身的 `frameRate` 节流 |
| `startSeconds` | `number` | 否 | 默认 `0`；有限非负数，须小于音频总时长 |
| `endSeconds` | `number` | 否 | 可选；有限数，须严格大于 `startSeconds`；省略则至曲尾 |
| `audioSource` | `string` | 否 | 枚举：`mix`、`vocals`、`drums`、`bass`、`other`、`accompaniment`；省略时沿用壁纸参数中的有效值，否则为 `mix` |
| `theme` | `string` | 否 | 枚举：`dark`、`light`；省略时沿用当前宿主主题 |
| `widgets` | `array` | 否 | 0–4 项透明展示态桌面挂件，不可含重复 `id`（结构见下表） |
| `track` | `object` | 否 | 显式 **离线曲目信息（Offline Track Metadata）**（结构见下表） |

**`widgets[]` 项字段**：

| 字段 | 类型 | 规则 |
| --- | --- | --- |
| `id` | `string` | 必填，已安装挂件 ID，不可重复 |
| `settings` | `object` | 可选，按挂件 Manifest 校验的参数 patch |
| `resetSettings` | `boolean` | 默认 `false`，是否从 Manifest 默认值起步 |
| `width` / `height` | `integer` | 可选，覆盖挂件逻辑内容区宽高（受 Manifest `sizeProfiles`/尺寸上下限约束） |
| `x` / `y` | `integer` | 可选，相对输出视频画布左上角的像素坐标；与 `relativeX` / `relativeY` 互斥 |
| `relativeX` / `relativeY` | `number` | 可选，`[0, 1]` 归一化坐标，映射到 `round(r * max(0, videoSize - widgetSize))`；与 `x` / `y` 互斥；均省略时默认沿用该挂件在桌面（运行中实例或已保存窗口位置）相对所在屏幕的相对位置 |

**`track` 对象字段**：

| 字段 | 类型 | 规则 |
| --- | --- | --- |
| `title` / `artist` / `album` | `string` | 各 ≤ 512 字符 |
| `artwork` | `string` | 本地图片路径（≤ 32 MiB，自动缩放至最大边 1024 并编码 data URL）或 Base64 `data:image/...;base64,...`（≤ 2,097,152 字符） |
| `lyrics` | `string` | ≤ 524,288 字符，内联 LRC 文本；与 `lyricsPath` 互斥 |
| `lyricsPath` | `string` | ≤ 4096 字符，本地 UTF-8 `.lrc` 文件路径（≤ 512 KiB，自动去 BOM）；与 `lyrics` 互斥 |

**视频编码、无头并行与输出规格**：
- **受控无头 Worker 与硬件编码**：离线渲染在隔离的 `muse.exe --render-worker` 子进程中执行（强制 `dpr = 1.0`、无 VSync 限速，零干扰桌面与 `settings.json`）。主进程启动前自动探测本地 `ffmpeg` 的 `h264_nvenc`（`-preset p4 -rc vbr -cq 24 -b:v 0 -pix_fmt yuv420p`），不支持或设置 `MUSE_FFMPEG_DISABLE_HWENC=1` 时透明回退至同 `ffmpeg` 内的 `libx264`（`-preset fast -crf 18 -pix_fmt yuv420p`，多 Worker 下自动限制单路 `-threads`）；音频编码为裁剪区间的 `aac`（`192k`），写入 `+faststart` MP4。
- **自适应多 Worker 分段并行**：当输出时长 `≥ 20 s`、总帧数 `≥ 600`、物理核数支持并发且合成中全部壁纸与挂件均声明 `ready.capabilities.parallelSlice: true` 时，自动按 `K = 2..4` 切分并行渲染（内部切点避开 LRC 换句后 `2.0 s` 动效窗口，非首段注入 `2.0 s` `warmup: true` 静默状态预热），各 Worker 独立编码无音频分段视频后在 `muxing` 阶段由本地 `ffmpeg -f concat -safe 0 ... -c:v copy` 毫秒级无损拼接并与原音混流封装；短片段或含路径累积积分的作品（`parallelSlice: false`，如 `rain-glass`）自动保持单 Worker 一步直出（可用 `MUSE_RENDER_WORKERS` 环境变量覆写限流以做对比测试）。
- **性能预期**：具备独显与多核 CPU 的桌面机型在 `1920×1080 @ 60fps` 下单 Worker 可超实时运行，开启 `K = 4` 多 Worker 并行后 `5` 分钟以上长视频导出可压缩至约 `1–2.5` 分钟（若开启 `stems` 离线分轨会额外叠加分轨阶段耗时）。

### `muse_get_render_status`、`muse_cancel_render`、`muse_get_render_frame`

- **`muse_get_render_status({ jobId? })`**：返回 `{ hasJob, busy, job }`。`stage` 演进为 `decoding` → `stems`（仅非 `mix`）→ `analyzing` → `preparing` → `rendering` → `muxing` → `completed` / `failed` / `cancelled`。核心进度字段：`progress`（`0–1`）、`stageProgress`、`currentFrame`（多 Worker 下自动聚合全部切片已完成帧数）、`totalFrames`、`sampleFrameAvailable`、`warnings`、`error`、`input`、`composition`、`analysis`、`output`（含 `videoEncoder`、`videoPreset`、`hardwareAccelerated`、`workerCount`、`parallelSlice`、`fileSizeBytes`、`durationSeconds`、`committed`）、`diagnostics`（含 `workerCount`、`parallelSlice`、`sliceBoundaries`、`encoder`、`wallpaper`/`widgets` 页面诊断与 `ffmpegStderr`）。
- **`muse_cancel_render({ jobId? })`**：仅在用户明确要求取消时调用；经同一 Windows Job Object 终止全部并发 Worker、分段 `ffmpeg` 与拼接 `ffmpeg`，并彻底清理全部分片、拼接清单、分析数据与临时输出，返回 `{ cancelled, busy: false, job }`。
- **`muse_get_render_frame({ jobId?, sample? })`**：`sample` 取 `"auto"`（默认：运行中优先 `"latest"`，终态优先 `"representative"`）、`"latest"` 或 `"representative"`（由覆盖中段 20%–85% 最高能量帧的对应切片 Worker 精准提供）。返回 PNG `image` content 及 `{ jobId, stage, sample, frameIndex, timestampSeconds, width, height, sha256 }`。

## 2. 离线曲目信息与同步歌词本地准备

仅在用户要求画面显示曲名/艺人/封面/歌词时执行本地提取，宿主绝不隐式读取音频标签或系统媒体会话：

1. **提取音频内嵌标签与封面**：
   - 若本机有 `ffprobe` / `ffmpeg`，可用 `ffprobe -v quiet -print_format json -show_format "<audioPath>"` 读取 `format.tags`（`title`、`artist`、`album`）；若需导出音频内嵌封面，可用 `ffmpeg -y -i "<audioPath>" -an -vcodec copy "<temp-cover.jpg>"` 导出到临时文件，再把路径传入 `track.artwork`。
   - 若本机有 Python（如 `mutagen`）或其他标签工具，也可直接读取 `title`/`artist`/`album` 与封面字节。
2. **匹配封面与外部 `.lrc` 歌词**：
   - 优先使用用户显式提供的封面图片与 `.lrc` 文件路径。
   - 若用户要求“自动带同目录歌词/封面”，可检查与音频同名的 `.lrc` 文件及常见封面文件（如 `cover.jpg`/`cover.png`/`folder.jpg`），确认存在并告知用户后再传入 `track.artwork` 与 `track.lyricsPath`。
   - 推荐本地歌词文件走 `track.lyricsPath`（避免超大内联 JSON）；确保内容含 `[mm:ss]` 或 `[mm:ss.xx]` 时间戳，否则宿主会记录非致命警告且逐行同步歌词无法显示。
3. **对齐壁纸/挂件参数开关**：
   - 检查目标壁纸与挂件的 Manifest（`muse_get_package`），按需在快照中打开 `showNowPlaying`、`showCover`、`showLyrics` 等开关；声明了 `media: false` 的纯频谱挂件不会接收媒体与歌词消息。

## 3. 常见错误与非致命警告排错矩阵

| 现象 / 错误 | 原因 | 处置方式 |
| --- | --- | --- |
| `busy: true` 且附 `activeJob` | 已有离线渲染任务在运行（单任务独占，不排队） | **严禁擅自取消**；向用户汇报 `activeJob.jobId`、`stage`、`progress` 与输出路径，待用户决定等待或取消 |
| `Local ffmpeg executable not found` 或 `MUSE_FFMPEG_PATH does not point to a valid ffmpeg executable` | 本地未找到可用 `ffmpeg`（查找顺序：`<appDir>/ffmpeg.exe` → `<appDir>/tools/ffmpeg.exe` → `MUSE_FFMPEG_PATH` → 系统 `PATH`，无回退编码器；设置了无效 `MUSE_FFMPEG_PATH` 时不会回退 `PATH`） | 指引用户将 `ffmpeg.exe` 放到 `<appDir>/` 或 `<appDir>/tools/`，或修正 `MUSE_FFMPEG_PATH` / `PATH` 后重试 |
| `Output file already exists; set overwrite=true to replace it` | 目标 MP4 已存在且默认 `overwrite: false` | 询问用户更换文件名或明确确认覆盖后再设 `overwrite: true` |
| `... does not support host Frame Clock (ready.capabilities.frameClock must be true)` | 目标壁纸或挂件未接入宿主 **帧时钟（Frame Clock）** 契约 | 告知用户该包不支持确定性离线渲染，指引按 `muse-wallpaper` / `muse-widget` 规范改造后重装 |
| `Stem separation model bundle not found` 或 `does not include offline stem separation support` | 请求了非 `mix` 声部但构建无分轨支持，或缺少模型包（查找顺序：`MUSE_STEMS_DIR` → `<appDir>/stems` → `<dataDir>/stems`，需含 `.onnx` 与 `runtime/onnxruntime.dll`） | 询问用户改用 `audioSource: "mix"`，或补齐本地 `stems` 模型包与 `MUSE_STEMS_DIR` |
| `Timed out waiting for offline ... frame N` | 页面在离线帧（或预热帧）未按契约回执 `frameDone`，或异步视频解码 / 合成器帧交换卡死 | 检查 `diagnostics` 中的页面 JS 错误，核对页面离线分支是否在 `warmup: true` 时跳过重绘/rAF 直接回执，以及常规帧是否在 `1-rAF` 后回复 `{ type: "frameDone", version: 1, frameIndex }` |
| `warnings`: `DirectML stem backend unavailable ... retrying on CPU backend` | DirectML 分轨初始化失败，宿主已自动回退 CPU 后端 | 非致命告警；继续等待完成，在交付报告中注明实际 `analysis.stemProvider` |
| `warnings`: `Non-fatal resource warning` / `Non-fatal page resource load timed out` | 页面引用了被沙箱拦截的外链或子资源加载超时，宿主跳过并继续出片 | 非致命告警；通过 `muse_get_render_frame` 核对画面文字字体或素材是否缺失，并在交付时如实汇报 |
| `warnings`: `Explicit track lyrics do not contain timed LRC timestamps` | 传入歌词无 `[mm:ss]` 时间戳 | 核对 `.lrc` 文件格式；如需同步歌词，替换为带时间戳的 LRC 后重跑 |
