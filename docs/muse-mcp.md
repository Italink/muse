# muse Agent 控制

muse 内置 MCP Server，运行中的 `muse.exe` 就是 Agent 的执行入口，不需要另一个 CLI 或 C++ 开发环境。Agent 负责生成 Wallpaper Package / Widget Package 或编排 **离线渲染（Offline Rendering）**，muse 负责校验、运行、离屏渲染与返回真实结果。基础控制取舍见 [ADR 0007](adr/0007-in-process-agent-mcp.md)（实现：[#31](https://github.com/Italink/muse/issues/31)），离线渲染扩展与本机路径边界见 [ADR 0010](adr/0010-offline-render-mcp-extension.md)。

## 使用入口

1. 启动完整发行目录中的 `muse.exe`，保留 Qt、WebEngine 和资源目录。
2. 给 Agent 使用发行包的 [.agents/skills/muse-control/SKILL.md](../.agents/skills/muse-control/SKILL.md) 执行常规控制，或使用 [.agents/skills/muse-render/SKILL.md](../.agents/skills/muse-render/SKILL.md) 编排离线视频出片。客户端连接和 HTTP 示例见 [connection.md](../.agents/skills/muse-control/references/connection.md)。
3. Agent 从当前数据目录的 `mcp.json` 读取地址与认证信息。默认数据目录是 `%LOCALAPPDATA%/muse/`，不是 EXE 所在目录。

Server 使用 Streamable HTTP，默认 URL 为 `http://127.0.0.1:38684/mcp`；端口被占用时回退至可用端口，应以发现文件为准。Token 随数据目录保持稳定。退出宿主后发现文件删除；关闭 Hub 仅隐藏窗口，MCP 仍可调用。

MCP 是本机控制能力，不是外网 Web API。所有请求要求 Bearer token，拒绝浏览器 Origin、错误 Host、未授权请求和过大请求；凭证文件仅 owner 可读写。不要将 token 放入壁纸、截图、报告或共享配置。不同 Agent 共用同一宿主状态，修改操作顺序执行。

## 能力

以 `tools/list` 返回的 `inputSchema` 为参数来源：

| Tool | 行为 |
| --- | --- |
| `muse_get_state` | 当前壁纸、挂件、真实音频快照、页面就绪状态、generation 和 JavaScript 错误 |
| `muse_list_packages` | 已安装包与参数声明 |
| `muse_get_package` | Manifest、当前参数和包内文件清单 |
| `muse_read_package_file` | 读取已安装包内文件，返回 SHA256；不读取任意文件系统路径 |
| `muse_install_package` | 暂存、校验或安装完整包；显式替换时备份原目录并刷新内容库 |
| `muse_apply_wallpaper` | 与 Hub 同一壁纸选择操作 |
| `muse_reload_packages` | 重新扫描目录、重建活动页面，保留有效参数和活动包 ID |
| `muse_set_settings` | 按 Manifest 原子校验参数 patch，持久化并同步页面、Hub 和 Analysis Engine |
| `muse_set_widget` | 启用或关闭挂件，仍受四个活动挂件限制 |
| `muse_capture` | 返回真实渲染窗口的 PNG image content 与所属 ID、generation，不是生成效果图 |
| `muse_start_render` | 提交异步离屏 **离线渲染任务（Offline Render Job）**，单任务独占，不改动实时桌面与 `settings.json` |
| `muse_get_render_status` | 轮询当前或最近一次离线渲染任务的阶段、进度、分析摘要、输出信息、警告与诊断 |
| `muse_cancel_render` | 显式取消运行中的离线渲染任务，终止本地 `ffmpeg` 并清理临时文件 |
| `muse_get_render_frame` | 返回运行中或已完成离线渲染任务的真实离屏合成采样帧 PNG（`auto` / `latest` / `representative`） |

`resources/list` 提供包规范和最小壁纸模板：`muse://docs/wallpaper`、`muse://docs/widget`、`muse://templates/wallpaper`。规范随发行目录部署，创作无需源码。

应用、安装刷新和重载不等待 WebEngine 加载完成。Agent 需确认目标 ID、`ready=true`、`page.loaded=true` 以及最新 generation，再截图检查。`audioFrame` 表示输入数据；它不能单独证明页面实际绘制了频谱。`preview=true` 或 `mounted=false` 也不能作为桌面挂载成功的证据。

### 包写入边界

安装使用完整替换而非增量 patch：最多 256 个文件、解码后 6 MiB，HTTP 请求最多 8 MiB。仅允许包内 portable 路径，拒绝 links / junctions。内置包不能被此接口覆盖；复制创作时分配新 ID。替换结果中的 `backup` 是原包完整目录，可通过同一工具重新安装恢复。既有包安装与 `muse_read_package_file` 保持受限目录边界，仍不提供任意 Shell、通用页面 JS evaluate、SSE 订阅、远程访问或超大素材上传。

### 离线渲染任务与本机路径边界（ADR 0010）

离线渲染工具沿用 stateless JSON-RPC 轮询模型（不引入 SSE），与当前桌面展示及持久化 `settings.json` 完全隔离：

- **单任务独占**：同一时刻仅允许执行一个离线渲染任务，不排队；若已有活跃任务，`muse_start_render` 返回 `isError: true`，并在 `structuredContent` 中给出 `{"error": "...", "busy": true, "activeJob": {...}}`。宿主退出时自动安全中止任务并清理临时文件。
- **阶段枚举**：活跃阶段依次为 `decoding` → `stems`（仅 `audioSource` 非 `mix` 时）→ `analyzing` → `preparing` → `rendering` → `muxing`；终态为 `completed`、`failed` 或 `cancelled`。
- **渲染合成与帧时钟**：`muse_start_render` 必填 `audioPath`、`outputPath`，可选 `overwrite`（默认 `false`）、`wallpaperId`、`wallpaperSettings`、`resetWallpaperSettings`、`width`（`256–7680` 正偶数，默认 `1920`）、`height`（`256–4320` 正偶数，默认 `1080`）、`fps`（`[1, 120]`，默认 `60`）、`startSeconds`/`endSeconds`、`audioSource`（`mix`/`vocals`/`drums`/`bass`/`other`/`accompaniment`）、`theme`（`dark`/`light`）、0–4 个透明展示态 `widgets`（支持 `id`/`settings`/`resetSettings`/`width`/`height`/`x`/`y`/`relativeX`/`relativeY`，默认沿用桌面相对位置，不含 **挂件编辑态（Widget Editing Mode）** 边框，支持 `renderPadding` 0–256）以及显式 `track`（**离线曲目信息（Offline Track Metadata）**：`title`/`artist`/`album`/`artwork`/`lyrics`/`lyricsPath`，不读取系统 **媒体会话（Media Session）**，也不隐式读音频内嵌标签）。参与渲染的壁纸与挂件必须在就绪握手中声明 `ready.capabilities.frameClock: true`，否则直接失败拒绝。
- **无头子进程隔离与自适应多 Worker 并行**：主进程完成整曲离线分析后写出共享只读 `analysis.bin`，按需拉起同二进制无头子进程（`muse.exe --render-worker <manifestPath>`，强制 `dpr = 1.0` 且解除离屏 VSync 限速，不创建 Hub/托盘/桌面视图）执行离屏渲染。当输出时长 `≥ 20 s`、总帧数 `≥ 600`、物理核数支持并发且合成中全部壁纸与挂件均声明 `ready.capabilities.parallelSlice: true` 时，自动按 `K = 2..4` 分段并行渲染（内部切点避开 LRC 换句动效窗口，非首段执行 `2 s` 静默状态预热），全部切片完成后经本地 `ffmpeg -f concat -safe 0 ... -c:v copy` 无损拼接并与裁剪原音封装为最终 MP4；短片段或未声明 `parallelSlice` 的作品（如路径累积积分壁纸）自动保持单 Worker 直出。全部并发 Worker 与 `ffmpeg` 受同一 Windows Job Object 托管，任务取消、失败或宿主退出时彻底回收进程树与临时文件。
- **采样帧验收与诊断**：通过 `muse_get_render_frame`（`sample: "auto" | "latest" | "representative"`）读取真实离屏合成 PNG image content 与 `frameIndex`/`timestampSeconds`/`sha256`（`auto` 在活跃期返回 `latest`，终态返回中段 20%–85% 能量最高的 `representative`）。`muse_get_render_status` 汇总全部并发 Worker 的进度（`currentFrame` / `totalFrames`），并在 `output` 与 `diagnostics` 中报告 `videoEncoder`、`videoPreset`、`hardwareAccelerated`、`workerCount`、`parallelSlice`、`sliceBoundaries` 与 `encoder.framePoolSlots`。页面内非致命外部资源拦截或子资源超时跳过会记入 `warnings` 并继续出片；音频损坏、路径无效、缺失依赖或页面崩溃等致命错误中止任务并记入 `error` 与 `diagnostics`。
- **本机读写路径与覆盖保护（修订 ADR 0007）**：仅限已通过 `127.0.0.1` loopback、Host 校验与 Bearer token 认证的客户端调用离线渲染工具时，允许指定任意可读本机输入路径（`audioPath`、`track.artwork`、`track.lyricsPath`）与可写输出路径（`outputPath`；父目录须存在且不可为目录，也不可与 `audioPath` 指向同一文件）。默认 `overwrite: false` 拒绝静默覆盖已有文件，仅在显式传入 `overwrite: true` 时允许替换；编码阶段始终先写同目录临时文件 `.{filename}.muse-{jobId}.tmp.mp4`，完成后原子提交目标文件，失败或取消时自动清理临时文件。
- **随包 `ffmpeg`、硬件编码与分轨依赖**：Windows 应用构建与发行包默认随包携带 `<appDir>/ffmpeg.exe`（`FFmpeg 9.1 essentials_build`），MP4 编码优先调用内置副本，查找顺序为 `<appDir>/ffmpeg.exe` → `<appDir>/tools/ffmpeg.exe` → `MUSE_FFMPEG_PATH`（若已设置但无效则直接报错）→ 系统 `PATH`，无内置回退编码器。启动前自动探测 `h264_nvenc`（`-preset p4 -rc vbr -cq 24 -b:v 0 -pix_fmt yuv420p`），不可用或设置 `MUSE_FFMPEG_DISABLE_HWENC=1` 时透明回退至 `libx264`（`-preset fast -crf 18 -pix_fmt yuv420p`，多 Worker 下自动限制单路编码线程数），音频封装为 `aac 192k` + `+faststart` MP4（可选环境变量 `MUSE_RENDER_WORKERS` 用于对比测试限流）。非 `mix` 声部需带分轨支持的构建与本地模型包（依次查找 `MUSE_STEMS_DIR` → `<appDir>/stems` → `<dataDir>/stems`；DirectML 不可用时自动告警并回退 CPU）。

完整离线视频导出编排流程（意图解析、显式曲目/歌词提取、忙时处理与采样帧验收）见 [.agents/skills/muse-render/SKILL.md](../.agents/skills/muse-render/SKILL.md)。

## 验证

协议与包事务测试不需要 WebEngine：

```powershell
ctest --test-dir build/muse-qt-mcp -R '^muse.app.mcp$' --output-on-failure
```

真实宿主的端到端测试使用官方 Python MCP SDK（本次验证版本 `1.30.0`），运行前在独立 Python 环境安装 `mcp>=1.25,<2`：

```powershell
python apps/muse/tests/McpIntegration.py `
  build/muse-qt-mcp/apps/muse/Release/muse.exe `
  tests/fixtures/tone.ogg build/agent-mcp/integration
```

测试启动独立数据目录的预览实例，不干预默认实例；真实调用十个实时控制工具，覆盖校验、安装、应用、参数与 Engine 同步、原子失败、重载、错误读取、截图、备份与额外副本恢复、挂件启停及原状态恢复。报告记录 EXE SHA256、工具输入与结果，截图字节单独保存，不记录 token。文件音频与窗口预览不等于实际系统采集或桌面挂载验收。
