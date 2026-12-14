---
name: muse-render
description: 为 muse 执行离线渲染（Offline Rendering），将本地音频与指定壁纸、可选桌面挂件及显式曲目信息或同步歌词合成为音画同步 MP4 视频。用户要求用本地音频与壁纸出片、导出指定画幅/帧率或副歌片段视频、叠加挂件/封面/歌词渲染导出，或查看与取消离线渲染任务时使用；纯设计讨论、安装包或实时桌面调参不适用。
---

# muse 离线渲染编排

按以下步骤顺序完成一次 **离线渲染任务（Offline Render Job）**。任务运行在运行中 `muse` 宿主的离屏环境中，与桌面壁纸、桌面挂件及 `settings.json` 完全隔离。完整字段约束、本地标签/歌词提取方法与排错矩阵见 [离线渲染参数与排错参考](references/render-reference.md)。

## 1. 解析出片规格与覆盖保护

从用户请求提取并确认以下要素，未指定的项按默认规则落定：

- **必选路径**：本机可读音频 `audioPath`、本机可写输出 MP4 `outputPath`（父目录须已存在，且不能与 `audioPath` 指向同一文件）。
- **画幅与帧率**：默认 `1920 × 1080`、`60 fps`。`width`（`256–7680`）与 `height`（`256–4320`）必须为正偶数，`fps` 须在 `[1, 120]` 内。
- **区间与声部**：可选 `startSeconds`（默认 `0`）与 `endSeconds`（省略则至曲尾）；离线分析仍先对完整音频执行非因果计算再截取区间，画面从片段第 0 帧冷启动。`audioSource` 支持 `mix`、`vocals`、`drums`、`bass`、`other`、`accompaniment`（派生伴奏）；省略时沿用壁纸参数中的有效 `audioSource`，否则为 `mix`。
- **渲染合成（Render Composition）**：目标 `wallpaperId`（省略时沿用当前壁纸）、`wallpaperSettings` / `resetWallpaperSettings`、`theme`（`dark` / `light`），以及 `0–4` 个透明展示态 **桌面挂件（Desktop Widget）**（`widgets`：默认沿用桌面相对位置，可按任务覆写参数、尺寸或 `x`/`y`、`relativeX`/`relativeY`）。
- **覆盖保护**：默认 `overwrite: false`。若目标 `outputPath` 已存在，先向用户确认改名或由用户明确要求覆盖，绝不静默设置 `overwrite: true`。

> **完成门禁**：必要路径、偶数分辨率、帧率及是否允许覆盖已有文件均已明确无歧义。

## 2. 连接宿主 MCP 与前置核对

1. 按 [muse-control](../muse-control/SKILL.md) 与 [本机连接手册](../muse-control/references/connection.md) 连接运行中的 `muse` 内置 MCP Server（不回显、不泄露 `token`）。
2. **先查任务占坑状态**：调用 `muse_get_render_status`。**若 `busy: true`（宿主采用单任务独占、不排队），严禁擅自调用 `muse_cancel_render` 取消用户已有任务**；立即向用户汇报占用任务的 `jobId`、`stage`、`progress`（`currentFrame / totalFrames`）与 `output.outputPath`，询问等待完成还是由用户明确指示取消。
3. **核对包与参数 Schema**：调用 `muse_get_state` 与 `muse_list_packages`（需要检查参数范围与键名时调用 `muse_get_package`），确认目标壁纸及每个叠加挂件已安装且所有参数覆写符合 Manifest 声明。
4. **严守桌面隔离**：直接将壁纸参数、挂件列表与布局覆写作为 `muse_start_render` 快照参数传入，不调用 `muse_apply_wallpaper`、`muse_set_settings` 或 `muse_set_widget` 改动当前桌面状态或用户持久化设置。

> **完成门禁**：离线渲染槽位空闲（或已按用户指示处理占用），所有包 ID、参数与挂件几何覆写均经 Manifest 核对有效。

## 3. 按需准备离线曲目信息与同步歌词

宿主离线渲染默认**仅输入音频**：既不读取系统 **媒体会话（Media Session）**，也不隐式读取音频文件内嵌标签。

- **纯音频出片**：用户未要求展示歌名、艺人、封面或歌词时，省略 `track` 字段。
- **需要展示曲目或同步歌词（Synced Lyrics）时**：由 Agent 按需从本地音频标签、同目录或用户指定的封面图片、外部 `.lrc` 文件显式提取并传入 `track`（`title`、`artist`、`album`、`artwork`、`lyrics` 或 `lyricsPath`，后二者互斥；本地提取命令与格式约束见 [references/render-reference.md](references/render-reference.md)）。同时在 `wallpaperSettings` 或挂件 `settings` 中确认对应展示开关（如 `showNowPlaying`、`showCover`、`showLyrics`）已启用。

> **完成门禁**：所需 `track` 字段（路径存在、LRC 含 `[mm:ss]` 时间戳）及对应壁纸/挂件显示开关已准备就绪。

## 4. 发起任务与分阶段轮询

1. 调用 `muse_start_render` 提交任务，保存返回的 `jobId`。若因并发竞争返回 `isError: true` 且 `structuredContent.busy === true`，回到步骤 2 汇报 `activeJob` 并征询用户意见。
2. 以合理间隔（分析与准备期约 `1–2 s`，逐帧渲染与无损拼接封装期约 `2–4 s`；支持硬件编码与自适应多 Worker 并行，长曲目 `1080p 60fps` 导出通常显著快于实时）持续轮询 `muse_get_render_status`（携带 `jobId`），跟踪阶段演进与聚合帧进度（`currentFrame / totalFrames`）：
   `decoding` → `stems`（仅非 `mix` 时）→ `analyzing` → `preparing` → `rendering` → `muxing` → 终态（`completed` / `failed` / `cancelled`）。
3. 遇到致命错误（`stage === "failed"` 或启动被拒）时停止轮询，清晰向用户汇报 `error`、`diagnostics` 与修复步骤，重点区分：
   - **缺失本地 `ffmpeg`**：Windows 发行包默认随包携带 `<appDir>/ffmpeg.exe`；宿主依次查找 `<appDir>/ffmpeg.exe` → `<appDir>/tools/ffmpeg.exe` → `MUSE_FFMPEG_PATH` → 系统 `PATH`，无回退编码器。若目录中缺失，指引用户保留随包 `ffmpeg.exe` 或配置路径。
   - **不支持宿主帧时钟（Frame Clock）**：目标壁纸或挂件未在 `ready.capabilities.frameClock` 声明 `true`，宿主直接拒绝；指引按 `muse-wallpaper` / `muse-widget` 规范接入帧时钟。
   - **目标已存在未授权覆盖 / 缺少分轨模型包 / 单帧超时**：对照 [references/render-reference.md](references/render-reference.md) 的排错矩阵给出精确处置建议。

> **完成门禁**：任务进入 `rendering` 后已有采样帧可供抽检，并最终抵达明确终态。

## 5. 采样帧 PNG 视觉验收

在 `rendering` 阶段（`sampleFrameAvailable: true`）可先调用 `muse_get_render_frame(jobId, sample: "latest")` 提前排查黑屏或构图偏差；任务进入 `completed` 后，调用 `muse_get_render_frame(jobId, sample: "representative")`（或 `"auto"`）获取真实离屏合成代表帧 PNG，并逐项核对：

- **画幅与构图**：分辨率与目标 `width × height` 一致，无黑屏、拉伸或裁剪错位。
- **频谱与动态元素**：**频谱本体（Spectrum Body）**、**峰值标记（Peak Marker）** 与背景视觉元素呈现正常，有音频响应。
- **离线曲目与歌词**：启用 `track` 时，曲名、艺人、封面与同步歌词清晰可读，与渲染时间轴位置一致。
- **挂件透明展示态**：叠加挂件无 **挂件编辑态（Widget Editing Mode）** 边框或工具栏，相对位置与尺寸符合预期，外扩透明辉光（`renderPadding`）未被截断。
- **诊断与告警**：检查 `muse_get_render_status` 中的 `warnings` 与 `diagnostics`（页面 JS 错误、被拦截外部资源、子资源超时跳过、非定时 LRC 告警、DirectML 回退 CPU 等）。

> **完成门禁**：已实看至少一张真实离屏合成采样帧 PNG，并完成画质、布局与 `warnings` 核对；若发现严重缺陷，向用户说明问题并由用户决定调参重跑。

## 6. 成品交付与状态确认

仅在 `stage === "completed"` 且 `output.committed === true` 后宣布成功，向用户交付：

- **成品信息**：`output.outputPath`、文件大小（`output.fileSizeBytes`）、视频时长（`output.durationSeconds`）、画幅与帧率（`composition.width × height @ fps`）、实际编码器（`output.videoEncoder` / `output.videoPreset` / `output.hardwareAccelerated`）与并发信息（`output.workerCount` / `output.parallelSlice`）。
- **分析与合成摘要**：实际裁剪区间（`clipStartSeconds`–`clipEndSeconds`）、`audioSource`、壁纸与叠加挂件列表、`estimatedBpm` / `referenceRmsDb`（如启用分轨，附 `stemProvider` 与 `stemModel`）。
- **验收与诊断**：采样帧验收结果（附 `frameIndex`、`timestampSeconds`）及全部非致命 `warnings`（无警告则明示无警告）。
- **隔离确认**：明示本次离线渲染未修改当前桌面壁纸、桌面挂件或持久化 `settings.json`。
