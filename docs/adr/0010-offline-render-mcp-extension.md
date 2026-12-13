# 扩展进程内 MCP 支持离屏离线渲染任务与本机文件边界

状态：accepted。日期：2026-12-13（2026-12-13 补充同二进制受控无头 `--render-worker` 子进程隔离边界、自适应多 Worker 分段并行渲染与静默预热契约）。

离线渲染向 Agent 与 Skill 提供端到端成片能力（输入本地音频、壁纸及可选桌面挂件、参数、画幅与帧率，输出带原声的成品 MP4）。本决策沿用 [ADR 0007](0007-in-process-agent-mcp.md) 以运行中 `muse.exe` 的进程内 MCP 作为统一对外控制入口，扩展离屏离线渲染接口，不对外暴露独立 CLI 或第二套持久化设置文件。每次离线渲染任务（Offline Render Job）持有隔离的渲染合成（Render Composition）快照、离线分析结果与可选离线曲目信息：壁纸与叠加的透明展示态桌面挂件共享同一份离线分析与曲目信息，挂件默认沿用桌面相对位置并支持按任务覆写；整个过程不改变当前运行的桌面壁纸、挂件或持久化用户设置。

在宿主内部实现上，离线渲染不直接在桌面主进程中创建离屏 WebEngine 视图，而是由主进程的 `OfflineRenderManager` 完成参数校验与整曲离线解码/分轨/分析后，将紧凑二进制分析数据（共享只读 `analysis.bin`）与任务清单交付给按需拉起的**同二进制受控无头子进程（`muse.exe --render-worker <manifestPath>`）**执行离屏渲染与 FFmpeg 封装。该子进程不创建 Hub、系统托盘、桌面壁纸宿主、WASAPI 音频采集、系统媒体会话（Media Session）或 MCP Server，从而可独占进程级离屏参数——强制 `dpr = 1.0`（`QT_ENABLE_HIGHDPI_SCALING=0` 与 `--force-device-scale-factor=1`，消除高 DPI 屏幕上的 2.25× 离屏超采样与 CPU 降采样）与无 VSync 限速（`--disable-frame-rate-limit --disable-gpu-vsync`）——同时完全不损害可见 Hub 与桌面壁纸的高 DPI 清晰度、不触发桌面撕裂或空转耗电，也不阻塞桌面主线程。

在编码与多核扩展上，主进程先自动探测本机 `ffmpeg` 的硬件编码能力（优先 `h264_nvenc`，不可用时透明回退同 `ffmpeg` 内的 `libx264`），并基于页面就绪握手中的可选能力声明 `ready.capabilities.parallelSlice`（布尔值，默认 `false`）实施**自适应多 Worker 分段并行渲染**：
- **安全能力门控**：仅当参与渲染合成的壁纸与全部挂件均显式声明 `parallelSlice: true`、输出时长不短于 `20 s` 且目标帧数不低于 `600`、并且物理核数允许并发度 `K >= 2` 时，才启用多 Worker 分段并行（自适应选取 `K = clamp(physicalCores / 4, 2, min(4, max(2, floor(duration / 20))))`）；短片段或含路径累积积分状态的作品（如 `rain-glass` 从 `t = 0` 持续积分的 `rainTime`）自动保持单 Worker 一步直出带原音 MP4，零拼接开销且避免交界跳变。
- **零额外启动探测与静默预热**：主进程先拉起 Worker 0 完成页面就绪握手与 `parallelSlice` 汇总，确认并发度 `K >= 2` 后立即向 Worker 0 下发首段切片并同步拉起 Workers `1..K-1` 共享只读 `analysis.bin`。输出区间第 0 帧仍按 [ADR 0008](0008-offline-noncausal-analysis.md) 冷启动；所有内部切片 `i > 0` 在正式输出首帧 `s_i` 前注入最多 `2.0 s` 的真实离线分析帧并附带 `warmup: true` 标记，页面仅推进因果视觉数学状态并跳过视频解码、画布重绘与 `requestAnimationFrame`，在几十毫秒内完成状态收敛以保证内部切点视觉连续无接缝。若任务提供显式 **同步歌词（Synced Lyrics）**，内部切点在弹性窗口（`±3.0 s`）内主动避开 LRC 换句后的 `[t_line, t_line + 2.0 s]` 动画与粒子消散期，避免截断换句特效。
- **无损拼接与全进程树回收**：并行切片模式下，各 Worker 使用完全一致的编码参数（软件 `libx264` 按 `max(2, logicalCores / K)` 控制单路线程避免过载争抢）独立输出无音频临时分段视频 `seg-i.mp4`；全部分段完成后主进程进入 `muxing` 阶段，调用本地 `ffmpeg -f concat -safe 0 -i concat.txt -i <audio> -map 0:v:0 -map 1:a:0 -c:v copy ... -c:a aac -movflags +faststart` 毫秒级无损拼接并与裁剪原音精确封装，沿用同目录临时文件原子替换目标路径。主进程通过同一个 Windows Job Object（`JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE`）托管全部并发 Worker、分段 `ffmpeg.exe` 与拼接 `ffmpeg.exe` 整个进程树，配合管道取消协议，确保任一 Worker 失败、用户取消或宿主异常退出时由操作系统自动回收全部子进程并彻底清理分段、拼接清单、分析文件与临时输出，做到零孤儿进程与零临时文件残留。

由于整曲离线分析与逐帧渲染耗时可达数分钟，任务模型沿用 ADR 0007 的 stateless JSON-RPC 风格，拆分为提交任务、轮询阶段进度与诊断、以及显式取消，不引入 SSE。同一时刻仅允许单个离线渲染任务独占执行，忙时直接拒绝新请求并返回当前占用状态，避免排队积压过期任务；宿主退出时安全中止任务并清理临时文件。页面内非致命外部资源加载超时允许跳过并记录警告继续出片，音频损坏、路径无效、不支持宿主帧时钟或渲染崩溃等致命错误则中止任务。

本决策补充并修订 [ADR 0007](0007-in-process-agent-mcp.md) 中“禁止任意本机文件路径读写”的边界：仅限离线渲染任务接口，允许已通过本机 loopback 与 Bearer token 认证的 MCP 客户端指定任意可读本机输入路径（音频文件及显式封面、歌词文件）与可写输出路径（成品 MP4）；输出路径默认拒绝静默覆盖已有文件，需显式声明允许覆盖。既有包安装与包内文件读取工具的受限目录策略不变，仍不提供任意 Shell 或通用页面 JavaScript 执行。
