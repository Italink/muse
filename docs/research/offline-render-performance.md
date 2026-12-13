# muse 离线渲染（Offline Rendering）性能瓶颈解剖与架构级优化研究

日期：2026-12-13。本文针对 `Italink/muse` 现行 **离线渲染（Offline Rendering）** 管线在 `1920×1080 @ 60fps` 导出场景下远慢于实时播放的问题，基于仓库第一手源码、本机安装的 Qt 6.12.1 / QtWebEngine 6.140.0（`Chrome/140.0.7339.264`）头文件与二进制实证、Chromium / W3C WebCodecs / Chrome DevTools Protocol / FFmpeg / Microsoft Learn 一手规范，以及全链路隔离微基准实测数据，系统剖析逐帧耗时瓶颈并给出分阶段可落地架构路线图。

---

## 核心结论摘要

针对用户实测场景——全长 `05:38.33`（`338.33 s`，`60 fps` 共 `20,300` 帧）的 OGG 音频搭配「极光夜咏（`io.muse.aurora-night`）」导出 `1920×1080 @ 60fps` MP4：

1. **为什么当前慢到近 1.5 小时（~3.8 fps 均速）？根因是三重串行放大叠加，而非音频分析或 FFmpeg 编码**：
   - **第一杀手（视频底片 `O(N²)` Seek 雪崩，占循环中后段 75%–90% 耗时）**：`aurora-loop.webm`（`3328×1920` 10-bit VP9 Profile 2，`24 fps`，`275` 帧）采用单 GOP（`-g 275`，全片仅 `n=0` 一个关键帧）。[aurora-night/wallpaper.js](../../wallpapers/aurora-night/wallpaper.js#L197-L200) 每输出帧均执行 `video.currentTime = target`，在 Chromium `FFmpegDemuxer::Seek` 中触发回退至关键帧 `0` 并逐帧重解至目标帧。单帧耗时实测按 `~50 ms + 1.56 ms × 源帧序号` 线性恶化，循环尾部跌至 **`2.50 fps`（`399 ms/f`）**，单循环（`11.46 s`）总解码帧数从 `275` 帧暴涨至 **`~94,944` 帧（`345×` 膨胀）**。整曲 `20,300` 帧均速仅 **`~3.79 fps`**，预计总耗时 **`~89 分钟`**。
   - **第二杀手（`3-rAF` 60 Hz 合成器屏障，制造 `≤ 20 fps` 硬天花板）**：即便完全关闭视频底片（`spectrum-bars`、`aurora-night` `videoMotion: false`、`rain-glass` `sceneMotion: false`），所有页面均通过连续 3 次 `requestAnimationFrame`（`commitOfflineFrame`）等待 Chromium Viz 与 Qt `QQuickWidget` 同步。即使本机物理显示器为 `160 Hz`，离屏 `Qt::WA_DontShowOnScreen` 窗口在 QtWebEngine 中仍回落至 Chromium 60 Hz（`16.67 ms`）`DelayBasedBeginFrameSource`，使 `3-rAF` 强制锁死在 **`~50 ms/帧（18.6–20.1 fps）`**。
   - **第三杀手（高 DPI 隐性超采样 + CPU 缩放 + 逐帧整帧拷贝）**：本机 `3840×2160` 屏幕为 `150%` Windows 缩放（`devicePixelRatio = 1.5`）。[WebSurface.cpp](../../apps/muse/WebSurface.cpp#L389-L421) 以逻辑尺寸 `1920×1080` 建窗，实际物理缓冲为 **`2880×1620`（`466.56 万` 像素 / `18.66 MB`，`2.25×` 超采样）**，导致 `pixmap.size() != targetSize` 绕过快速路径，每帧执行 CPU `QPainter::SmoothPixmapTransform` 降采样，再加上 [OfflineRenderer.cpp](../../apps/muse/OfflineRenderer.cpp#L1425-L1488) 无挂件时的 `fill(Qt::black)` + `SourceOver` 全帧混合 + `pendingFrameBytes` 逐帧 `8.29 MB` 堆分配与 `memcpy`。仅将离屏 `dpr` 修正为 `1.0`，纯零 rAF 捕获耗时即从 **`56.50 ms/f` 骤降至 `12.12 ms/f`（`4.66×` 提速）**。
2. **两项常见先验猜想的实测证伪**：
   - **管道与 FFmpeg 编码当前不是瓶颈**：[FfmpegMuxer.cpp](../../apps/muse/FfmpegMuxer.cpp#L205) 实际已配置 `4 MiB` 匿名管道（并非 `0`/4 KB）；本机实测 `libx264 -preset medium -crf 18` 吞吐达 **`156.3 fps`**（`h264_nvenc -preset p4` 达 **`248.2 fps`**），`swscale` 仅占 `~0.33 ms/帧`。只有在渲染侧突破 `150+ fps`（如多 Worker 并行）或在中低配 CPU 上运行时，编码与 GPU 硬件编码器才成为决定性优化点。
   - **离线声部分离（`stems`）远没有 4.5 分钟那么慢**：对 `15 s` 与 `60 s` 音频实测 `scnet-3.9-fp16.onnx`（DirectML）耗时分别为 `3.04 s` 与 `5.72 s`——剥离一次性 DirectML 会话编译冷启动 `~2.15 s` 后，稳态吞吐达 **`16.77×` 实时**（`59.6 ms/秒音频`）。整首 `05:38.33` 音频离线分轨在本机仅需 **`~22.3 秒`**（此前按 6s 含冷启动外推 4.5 分钟高估了约 12 倍）。
3. **两项关键平台实证（避免架构踩坑）**：
   - **QtWebEngine 6.140 不支持 `HeadlessExperimental.beginFrame`**：二进制扫描确认 `Qt6WebEngineCore.dll` 未编入 `--enable-begin-frame-control`（出现次数 `0`），实时 CDP 调用 `HeadlessExperimental.enable / beginFrame` 直接返回 `-32601 Method not found`；同时实测 CDP `Page.captureScreenshot`（PNG `131.1 ms/f`、JPEG `63.6 ms/f`）远慢于 `QWidget::grab()`。
   - **QtWebEngine 6.140 的 WebCodecs `VideoDecoder` 原生硬解 10-bit VP9 极其高效**：实测 `VideoDecoder` + `prefer-hardware` 解码并 `drawImage` 全部 `275` 帧 `3328×1920` 10-bit VP9 仅耗时 **`1,036.8 ms`（`3.77 ms/视频帧`，`265.2 fps`）**；端到端接入流式 WebCodecs + `dpr=1.0` + `--disable-frame-rate-limit` + `1-rAF` 流水线后，单进程实测达到 **`72.15 fps`（超越实时 `1.20×`，较基线提速 `16.6×`）**，`K=4` 并行实例达到 **`112.85 fps`（`1.88×` 实时，较基线提速 `25.9×`）**，叠加轻量化 `--render-worker`、零拷贝捕获与 `h264_nvenc` 后可达 **`150–250+ fps`**（`05:38` 成片压至 **`1.4–2.3 分钟`**）。

---

## 实验环境与边界声明

所有实测均在独立临时目录执行（`build/offline-verify/apps/muse/Release/muse.exe --preview --data-dir <scratch>` + `MUSE_TEST_QUIET=1`），未触碰运行中的桌面 `muse.exe` 实例及 `%LOCALAPPDATA%\muse\settings.json`，未修改仓库内任何业务代码。

| 项目 | 实测环境规格 |
| --- | --- |
| CPU | AMD Ryzen 9 9950X（16 物理核 / 32 逻辑处理器） |
| GPU | NVIDIA GeForce RTX 5090 D（驱动 `32.0.16.2147`）+ AMD Radeon 集显 |
| 显示器与缩放 | `3840×2160 @ 160 Hz`，Windows DPI 缩放 **`150%`（`devicePixelRatio = 1.5`）** |
| Qt / QtWebEngine | Qt `6.12.1` MSVC 2022 x64，`Qt6WebEngineCore.dll` `6.140.0.0`（内嵌 **`Chrome/140.0.7339.264`**，`QT_FEATURE_webengine_proprietary_codecs = -1`） |
| FFmpeg | `ffmpeg-win-x86_64-v9.0.2.exe`（FFmpeg `9.0.2-essentials_build`，含 `libx264`、`h264_nvenc`、`hevc_nvenc`、`vp9_cuvid`、`d3d11va`、`libvpx-vp9`） |
| 测试音频 | `48 kHz` stereo 合成和弦+脉冲瞬态 OGG（`15 s` 与 `60 s`），确保频谱与星辰持续活跃 |

> **证据边界**：本机属高端桌面配置（9950X + RTX 5090 D）。绝对 FPS 数字不可直接泛化为集显或中低端笔记本保证，但各瓶颈的**比例关系、算法复杂度阶数（`O(N²)` vs `O(1)`）及同步屏障机制（`3-rAF` 60 Hz 锁帧、HiDPI 2.25× 超采样、WebCodecs 规范约束）**在所有 Windows 机型上普遍成立。

---

## 维度 1：当前端到端逐帧耗时精确解剖（源码审查 + 本机实测）

### 1.1 现行单帧关键路径全链路剖析

以 `1920×1080 @ 60fps`（单帧未压缩 BGRA = `1920 × 1080 × 4 = 8,294,400 bytes ≈ 8.29 MB`）为例，追踪当前 [OfflineRenderer.cpp](../../apps/muse/OfflineRenderer.cpp#L1302-L1529)、[WebSurface.cpp](../../apps/muse/WebSurface.cpp#L131-L155)、[WebSurface.cpp](../../apps/muse/WebSurface.cpp#L350-L421) 与 [FfmpegMuxer.cpp](../../apps/muse/FfmpegMuxer.cpp#L203-L492) 中**完全串行、零流水线重叠**的单帧执行链：

```mermaid
flowchart LR
  A["1. JSON 序列化<br/>audio/mediaPos/frame"] --> B["2. WebChannel IPC<br/>2-3 次跨进程 JSON.parse"]
  B --> C["3. 页面 offlineQueue<br/>video.currentTime seek (O(N))"]
  C --> D["4. JS/Canvas/WebGL<br/>step() 绘制"]
  D --> E["5. 3-rAF 屏障<br/>3 x 16.67ms = 50ms"]
  E --> F["6. frameDone IPC<br/>回传 C++ 主线程"]
  F --> G["7. QWidget::grab()<br/>GPU->CPU 读回 + HiDPI 缩放"]
  G --> H["8. QPainter 合成<br/>fill+SourceOver+sampleCopy"]
  H --> I["9. 8.29MB memcpy<br/>堆分配 + 入队异步写 Pipe"]
  I --> J["10. QTimer(0)<br/>派发下一帧"]
  I -. "异步线程" .-> K["WriteFile -> 4MiB Pipe<br/>FFmpeg swscale + libx264"]
```

逐步骤定位源码与实际内存/耗时开销：

1. **宿主侧 JSON 序列化与 2–3 次独立 IPC（[OfflineRenderer.cpp](../../apps/muse/OfflineRenderer.cpp#L1347-L1358)、[AudioRuntime.cpp](../../apps/muse/AudioRuntime.cpp#L54-L68)）**：
   - 每帧分别 `dump()` `audio`（含 256 个双精度 `bands`，文本约 4–5 KB）、可选 `mediaPosition` 以及 `frame`（[WebSurface.cpp](../../apps/muse/WebSurface.cpp#L350-L353)），通过 `WebBridge::message` 信号分 2–3 次推送至 `QWebChannel` 并在渲染进程执行 2–3 次 `JSON.parse`（[WebSurface.cpp](../../apps/muse/WebSurface.cpp#L151)）。实测该环节本身约 `0.5–1.0 ms/帧`，并非当前主瓶颈，但在百帧级目标下可合并为单条离线帧包减少 IPC 次数。
2. **页面 `<video>` 确定性 Seek（[aurora-night/wallpaper.js](../../wallpapers/aurora-night/wallpaper.js#L177-L206)、[rain-glass/street-film.js](../../wallpapers/rain-glass/street-film.js#L55-L75)）**：
   - 阈值判断 `Math.abs(video.currentTime - target) >= 0.0005`（`0.5 ms`）。在 `60 fps` 下相邻帧 `Δtarget = 16.67 ms >> 0.5 ms`，因此**即便 24 fps 源视频每帧对应 2.5 个输出帧，也逐帧强制触发 `video.currentTime = target`**，等待 `seeked` 事件。详析见维度 2。
3. **页面 2D Canvas / WebGL 绘制**：
   - `aurora-night`：[starfield.js](../../wallpapers/aurora-night/starfield.js#L282-L323) 绘制约 116 颗星（每帧大量 `createRadialGradient` / `createLinearGradient`）+ [wallpaper.js](../../wallpapers/aurora-night/wallpaper.js#L610-L630) 128 根细柱/峰值星芒 + `ctx.filter = blur(5.5*dpr px)` 离屏辉光；实测纯绘制耗时 `< 2 ms/帧`（且 `videoMotion: false` 下与空页面几乎一致）。
   - `rain-glass`：[wallpaper.js](../../wallpapers/rain-glass/wallpaper.js#L161-L229) 执行多 Pass WebGL2（`scene` + `bokeh` + `defocus` + `depth` + `glass`）+ `gl.flush()`；实测在 RTX 5090 D 上仅额外增加约 `~2–4 ms/帧`。
4. **`3-rAF` Compositor 同步屏障（[aurora-night/wallpaper.js](../../wallpapers/aurora-night/wallpaper.js#L295-L298)、[rain-glass/wallpaper.js](../../wallpapers/rain-glass/wallpaper.js#L270-L273)、[spectrum-bars/wallpaper.js](../../wallpapers/spectrum-bars/wallpaper.js#L216-L219)、[now-playing/widget.js](../../widgets/now-playing/widget.js#L191-L194)）**：
   - 所有壁纸与挂件均以嵌套三次 `requestAnimationFrame` 实现 `commitOfflineFrame()`，再发送 `frameDone`。详析见维度 3。
5. **`QWidget::grab()` GPU→CPU 读回与隐性 HiDPI 超采样惩罚（[WebSurface.cpp](../../apps/muse/WebSurface.cpp#L389-L421)）**：
   - `QWebEngineView` 内部通过 `QtWebEngineCore::WebEngineQuickWidget`（继承自 `QQuickWidget`，见本地私有头 `E:\Qt\6.12.1\msvc2022_64\include\QtWebEngineWidgets\6.140.0\QtWebEngineWidgets\private\qwebengineview_p.h:28,53`）渲染 Chromium 合成帧。
   - **重大发现（源码漏洞级瓶颈）**：`setOffscreenSize(QSize(1920, 1080))` 设置的是 **逻辑像素（DIP）** 尺寸；在 Windows `150%` 缩放显示器上（`devicePixelRatio = 1.5`），离屏 `QQuickWidget` 实际以 **`2880×1620` 物理像素（`18.66 MB`，`2.25×` 像素量）** 光栅化并读回 `QPixmap`。随后 [WebSurface.cpp](../../apps/muse/WebSurface.cpp#L406) 判断 `pixmap.size() == targetSize`（`2880×1620 != 1920×1080`）**必然失败**，回落到 L412–L419 创建 `1920×1080` `QImage` 并用 `QPainter::SmoothPixmapTransform` 在 CPU 上每帧做高质量重采样缩小！
   - 即便 `dpr = 1.0`，`QWidget::grab()` 仍经过 `QQuickWidget::grabFramebuffer()`（QRhi GPU→CPU 读回 `QImage`）→ 绘制到 `QPixmap` → `pixmap.toImage()` → `convertToFormat(Format_ARGB32_Premultiplied)` 多重中间拷贝。
6. **无挂件时的冗余整帧混合与逐帧大块内存分配（[OfflineRenderer.cpp](../../apps/muse/OfflineRenderer.cpp#L1425-L1489)）**：
   - **0 挂件路径**：L1425–L1431 仍然分配全新 `QImage composite(1920, 1080, ARGB32_Premultiplied)`（`8.29 MB`）、执行 `composite.fill(Qt::black)`（写入 `8.29 MB`），再以 `QPainter::CompositionMode_SourceOver` 对全部 207 万像素执行带 Alpha 混合计算的全屏拷贝。
   - **采样帧拷贝**：L1452–L1458 每 `15` 帧（或 `≥ 250 ms`）执行一次 `composite.copy()`（额外 `8.29 MB`）。
   - **推送缓冲分配与 `memcpy`**：L1480–L1488 将 `composite` `memcpy` 到 `pendingFrameBytes`（`8.29 MB`），L1502 按值传入 `muxer.tryPushFrame(pendingFrameBytes, ...)`，L1512 `pendingFrameBytes.clear()`。由于 `8.29 MB` 远超 Windows CRT/Heap 512 KB 大块阈值，每帧触发数次 `VirtualAlloc / VirtualFree` 及软缺页零填充（每帧合计 `~33–52 MB` 虚拟内存流量）。
7. **匿名管道与 FFmpeg 编码（[FfmpegMuxer.cpp](../../apps/muse/FfmpegMuxer.cpp#L205-L258), [L475-L490](../../apps/muse/FfmpegMuxer.cpp#L475-L490)）**：
   - 经核查源码，`FfmpegMuxer.cpp:205` 已显式指定 `CreatePipe(..., 4 * 1024 * 1024)`（`4 MiB` 缓冲，而非 `0`），在独立 `writerThread` 线程中以 `1 MiB` 分块异步 `WriteFile` 至 `ffmpeg.exe`（`maxQueuedFrames = 6`），参数为 `-f rawvideo -pixel_format bgra ... -c:v libx264 -preset medium -crf 18 -pix_fmt yuv420p`。由于与渲染异步并行，只要编码器 FPS 高于渲染 FPS，它不阻塞主循环。

### 1.2 本机端到端实测基线（`1920×1080 @ 60fps`）

使用 `build/offline-verify/apps/muse/Release/muse.exe`（默认 Chromium 参数，当前生产逻辑）实测结果：

| 场景（均输出 `60 fps`，`resetWallpaperSettings=true`） | 分辨率 | 帧数 | 渲染耗时 | 平均 FPS | 单帧耗时 | 分段 FPS 趋势（轮询采集） |
| --- | --- | ---: | ---: | ---: | ---: | --- |
| `spectrum-bars`（无视频） | `1920×1080` | 120 | `6,459 ms` | **`18.58 fps`** | `53.83 ms` | 稳定 `18.1–20.9 fps` |
| `spectrum-bars`（720p 对照） | `1280×720` | 120 | `5,955 ms` | **`20.15 fps`** | `49.62 ms` | 稳定 `19.2–21.1 fps`（像素减 `2.25×` 仍卡 50 ms！） |
| `rain-glass`（`sceneMotion: false`） | `1920×1080` | 120 | `6,684 ms` | **`17.95 fps`** | `55.70 ms` | `15.4–20.7 fps` |
| `rain-glass`（`sceneMotion: true`，352×384 VP9） | `1920×1080` | 120 | `8,454 ms` | **`14.19 fps`** | `70.45 ms` | `15.9 → 12.4 fps`（视频 seek 增 `+14.75 ms/f`） |
| `aurora-night`（`videoMotion: false`） | `1920×1080` | 120 | `6,151 ms` | **`19.51 fps`** | `51.26 ms` | 稳定 `17.5–20.7 fps`（证明星空/频谱/blur 本身极快） |
| `aurora-night`（`videoMotion: false` + `now-playing` 挂件） | `1920×1080` | 120 | `6,262 ms` | **`19.16 fps`** | `52.18 ms` | 稳定 `16.2–20.8 fps`（叠加 1 挂件仅增 `+0.92 ms/f`） |
| `aurora-night`（`videoMotion: true`, `1.0x`, `0–2s` 循环头） | `1920×1080` | 120 | `9,442 ms` | **`12.71 fps`** | `78.68 ms` | `f0-12: 15.6` → `f61-74: 14.2` → `f99-111: 9.7 fps` |
| `aurora-night`（`videoMotion: true`, `2.5x`, `0–2s` 扫 `0–5s`） | `1920×1080` | 120 | `15,637 ms` | **`7.67 fps`** | `130.31 ms` | `f2-14: 15.0` → `f50-62: 8.8` → `f98-110: 4.88 fps` |
| `aurora-night`（`videoMotion: true`, `4.0x`, `0–2.5s` 扫 `0–10s`） | `1920×1080` | 150 | `34,504 ms` | **`4.35 fps`** | `230.03 ms` | **`f0-12: 16.0` → `f61-73: 4.55` → `f133-145: 2.50 fps`！** |

> 注：[OfflineRenderer.cpp](../../apps/muse/OfflineRenderer.cpp#L1342) 将输出区间第 0 帧的 `frameTimestamp` 固定从 `0.0` 起算，因此通过 `videoSpeed = 4.0`（`0–2.5 s` 扫描循环 `0–10.0 s`）可直接观测单 GOP 循环头、中、尾全段表现。

### 1.3 纯宿主与 FFmpeg 编码链路微基准

#### A. 纯捕获/合成基线（定制空白/纯色探针壁纸 `io.muse.probe-raf`，`1920×1080`，`0 rAF`，`draw = 0.1 ms`）

| 测试条件 | 物理表面像素 | 120 帧耗时 | 实测 FPS | 单帧耗时 | 揭示的开销 |
| --- | --- | ---: | ---: | ---: | --- |
| 默认 DPI（`dpr = 1.5`），`0 rAF` 逐帧重绘 | `2880×1620` | `6,780 ms` | `17.70 fps` | `56.50 ms` | `2880×1620` 读回 + CPU `SmoothPixmapTransform` 缩放 + 合成 |
| 强制 `dpr = 1.0`，`0 rAF` 逐帧重绘（默认 flags） | `1920×1080` | `1,455 ms` | **`82.47 fps`** | **`12.12 ms`** | 仅消除 HiDPI 超采样即省 **`44.38 ms/帧`（`4.66×`）** |
| 强制 `dpr = 1.0`，`0 rAF` 逐帧重绘（`novsync`） | `1920×1080` | `1,326 ms` | **`90.50 fps`** | **`11.05 ms`** | 纯 `WebChannel + QWidget::grab(1080p) + QPainter + memcpy` 净开销 |

#### B. FFmpeg 管道与编码器吞吐实测（`1920×1080 BGRA @ 60fps`，`300` 帧 = `2.49 GB` 动态渐变+噪点+谱柱画面，Win32 `CreatePipe` 直推）

| 测试项（均使用 `ffmpeg-win-x86_64-v9.0.2.exe`） | 管道缓冲 | 总耗时（300f） | 吞吐 FPS | 单帧耗时 | 原始带宽 | 5s 输出体积 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 纯管道吞吐（`-c:v copy -f null -`） | `0`（默认 4 KB） | `0.565 s` | `530.8 fps` | `1.88 ms` | `4.20 GB/s` | — |
| 纯管道吞吐（`-c:v copy -f null -`） | `4 MiB`（现行） | `0.489 s` | `613.0 fps` | `1.63 ms` | `4.85 GB/s` | — |
| 纯管道吞吐（`-c:v copy -f null -`） | `16 MiB` | `0.450 s` | `666.9 fps` | `1.50 ms` | `5.28 GB/s` | — |
| 管道 + `swscale`（BGRA→YUV420P `-f null -`） | `4 MiB` | `0.588 s` | `510.5 fps` | `1.96 ms` | `4.04 GB/s` | — |
| 管道 + `swscale`（`-filter_threads 8`） | `4 MiB` | `0.595 s` | `504.2 fps` | `1.98 ms` | `3.99 GB/s` | — |
| `libx264 -preset medium -crf 18`（现行配置） | `4 MiB` | `1.920 s` | **`156.3 fps`** | `6.40 ms` | `1.24 GB/s` | `8.63 MB` |
| `libx264 -preset medium -crf 18` | `0`（默认 4 KB） | `1.871 s` | `160.3 fps` | `6.24 ms` | `1.27 GB/s` | `8.63 MB` |
| `libx264 -preset medium -crf 18` | `16 MiB` | `1.834 s` | `163.6 fps` | `6.11 ms` | `1.29 GB/s` | `8.63 MB` |
| `libx264 -preset fast -crf 18` | `4 MiB` | `1.539 s` | **`194.9 fps`** | `5.13 ms` | `1.54 GB/s` | `8.93 MB` |
| `libx264 -preset veryfast -crf 18` | `4 MiB` | `1.098 s` | **`273.1 fps`** | `3.66 ms` | `2.16 GB/s` | `8.14 MB` |
| `libx264 -preset ultrafast -crf 18` | `4 MiB` | `0.866 s` | `346.4 fps` | `2.89 ms` | `2.74 GB/s` | `26.98 MB`（3.1× 膨胀） |
| `h264_nvenc -preset p1 -rc vbr -cq 18 -b:v 0` | `4 MiB` | `1.145 s` | **`262.1 fps`** | `3.81 ms` | `2.07 GB/s` | `25.17 MB` |
| `h264_nvenc -preset p4 -rc vbr -cq 18 -b:v 0` | `4 MiB` | `1.209 s` | **`248.2 fps`** | `4.03 ms` | `1.96 GB/s` | `25.08 MB` |
| `h264_nvenc -preset p6 -rc vbr -cq 18 -b:v 0` | `4 MiB` | `1.483 s` | `202.3 fps` | `4.94 ms` | `1.60 GB/s` | `25.59 MB` |
| `hevc_nvenc -preset p4 -rc vbr -cq 18 -b:v 0` | `4 MiB` | `0.921 s` | **`325.6 fps`** | `3.07 ms` | `2.58 GB/s` | `10.14 MB` |

---

## 维度 2：视频底片壁纸的 `O(N²)` Seek 根因与 `O(1)` 确定性解码方案

### 2.1 Chromium 媒体管线 Seek 机制与两张内置视频壁纸的 GOP 实测

根据 Chromium 一手媒体管线源码（`media/filters/ffmpeg_demuxer.cc`、`media/filters/decoder_stream.cc`、`third_party/blink/renderer/core/html/media/html_media_element.cc`）：

1. 当脚本赋值 `video.currentTime = target` 时，`WebMediaPlayerImpl` 向 `PipelineController` 发起精确 Seek。
2. `FFmpegDemuxer::Seek` 调用 `av_seek_frame` 回退到 **`≤ target` 的最近关键帧（I-frame / Keyframe）**；`DecoderStream` 随即将解码器 Flush/Reset（强制要求 seek 后首个送入包满足 `buffer->is_key_frame()`），并进入 **Preroll** 阶段：从该关键帧开始**连续解码所有中间 P/B 帧直至 `pts >= target`**，丢弃全部中间帧后才触发 `seeked` 事件。
3. 本仓库两个视频素材的实测流特征（经 `ffmpeg -vf "select='eq(pict_type,I)',showinfo"` 实查）：

| 素材 | 分辨率 / 色彩格式 | 编解码器 | 时长 / 帧数 / FPS | 体积 | 关键帧位置（GOP） | 顺序全解耗时（FFmpeg CPU 多线程） |
| --- | --- | --- | --- | ---: | --- | ---: |
| `aurora-night/assets/aurora-loop.webm` | `3328×1920`（`639 万` 像素），`yuv420p10le`（10-bit） | VP9 Profile 2 | `11.459 s` / `275 f` / `24 fps` | `25.93 MB` | **仅 1 个（`n=0, t=0s`，`-g 275`）** | `989.5 ms`（`3.60 ms/f`，单线程 `3,690 ms`） |
| `rain-glass/film-data.js`（内嵌 WebM） | `352×384`（`13.5 万` 像素），`yuv420p`（8-bit） | VP9 Profile 0 | `21.667 s` / `520 f` / `24 fps` | `0.68 MB` | 5 个（`0/5/10/15/20 s`，`-g 120`） | `99.2 ms`（`0.19 ms/f`） |

4. **`aurora-loop.webm` 解码膨胀数学量化**：
   - 在 `60 fps`、`videoSpeed = 1.0` 下，一个 `11.458 s` 循环包含 `688` 个输出帧。由于 [aurora-night/wallpaper.js](../../wallpapers/aurora-night/wallpaper.js#L197) 判定阈值为 `0.5 ms`，每个输出帧 `k`（对应源帧 `f_k = floor(24·k/60)`）都重新从关键帧 `0` 解码 `f_k + 1` 帧（连落在**同一源帧**的 2.5 个连续输出帧也全部重解！）。
   - 单循环累计解码帧数：`∑_{k=0}^{687} (floor(0.4k) + 1) ≈ 94,944` 帧，相比顺序播放所需的 `275` 帧放大了 **`345.3×`**！整首 `05:38.33`（`29.53` 个循环）累计重复解码 **`~280 万` 帧 `3328×1920` 10-bit VP9**！
   - 实测 `def_aurora_video_4x_0to2.5s_tail` 拟合曲线完美吻合线性规律：
     $$\text{ms/frame} \approx 50\,\text{ms（3-rAF 基线）} + 1.56\,\text{ms} \times \text{sourceFrameIndex}$$
     在循环末端（`sourceFrameIndex = 274`），单输出帧耗时高达 **`~477 ms`（`2.10 fps`）**；全循环均值 **`264 ms/帧`（`3.79 fps`）**。
   - 同时检查 `ffmpeg` 单点精确 Seek 实测（`ffmpeg -i aurora-loop.webm -ss <t> -frames:v 1 -f null -`）：CPU 自动线程从 `t=0s: 237 ms` 线性升至 `t=11.4s: 774 ms`；CPU 单线程从 `t=0s: 145 ms` 暴涨至 `t=11.4s: 6,511 ms`！
   - **像素超采样浪费**：`3328×1920`（`6,389,760` 像素）导出到 `1920×1080`（`2,073,600` 像素）时，每次解码像素量是输出画幅的 **`3.08×`**；按 `O(N²)` 放大后更是灾难性的像素吞吐浪费。

### 2.2 四类 `O(1)` 确定性解码方案深度对比与本机实测

#### 方案 1：WebCodecs `VideoDecoder` + 轻量容器解封装顺序解码（页面离线分支 / 共享 helper）

- **一手规范核查**：
  - W3C WebCodecs Specification（`w3.org/TR/webcodecs/`）与 VP9 WebCodecs Registration（`w3.org/TR/webcodecs-vp9-codec-registration/`）规定 VP9 必须使用完整 `vp09.<PP>.<LL>.<DD>...` 编解码串，Profile 2 10-bit 对应 `vp09.02.50.10.01.01.01.01`。
  - Chromium 源码 `media/gpu/windows/d3d11_video_decoder.cc` 明确对 `VP9PROFILE_PROFILE2` 启用 10-bit 硬件解码路径（D3D11VA），无硬件能力时自动回退至 `libvpx` 软件解码（`I420P10`）。
  - 本机 `Qt6WebEngineCore` 头文件 `qtwebenginecore-config_p.h:20` 定义 `#define QT_FEATURE_webengine_proprietary_codecs -1`，因此 H.264/HEVC 不可用，**VP8 / VP9（含 10-bit Profile 2）/ AV1 均为免专利内置支持**。
- **本机 QtWebEngine 6.140（`Chrome/140.0.7339.264`）实测结果**：
  1. `VideoDecoder.isConfigSupported` 探针验证：
     - `vp09.02.50.10.01.01.01.01`（`3328×1920` 10-bit）：`prefer-hardware` → **`supported: true`**；`prefer-software` → **`supported: true`**。
     - `vp09.00.41.08`（8-bit VP9）与 `av01.0.12M.10`（10-bit AV1）：均 **`supported: true`**。
     - `avc1.640028`（H.264）：**`supported: false`**（与 `proprietary_codecs = -1` 精确一致）。
  2. 全片 `275` 帧顺序解码 + `ctx.drawImage(VideoFrame, 0, 0, 1920, 1080)` 微基准实测：
     - 拉取 `25.93 MB` `aurora-loop.webm`（`muse://`）：**`72.9 ms`**；纯 JS EBML 解析 `275` 个 `SimpleBlock`：**`1.9 ms`**（仅 ~50 行零依赖 JS，内存常驻压缩包 `25.9 MB`）。
     - **硬件解码（`prefer-hardware`）**：`VideoFrame.format === null`（GPU 显存直驻纹理），`275` 帧全解 + 全绘制仅耗时 **`1,036.8 ms`（`3.77 ms/视频帧`，`265.2 fps`）**，其中 `drawImage` GPU-to-GPU 拷贝仅占 **`0.27 ms/帧`**（`75.3 ms / 275`）！
     - **软件解码（`prefer-software`）**：输出 `I420P10`，`275` 帧全解 + 全绘制耗时 **`2,833.0 ms`（`10.30 ms/视频帧`，`97.1 fps`）**，依然远快于 60 fps 输出。
  3. **实测捕获的 W3C WebCodecs 关键实现陷阱**：
     - 根据 W3C WebCodecs 规范 §3.3，`VideoDecoder.flush()` 会将内部状态 `[[key chunk required]]` 置为 `true`。若在 GOP 中途逐帧调用 `flush()`，下一帧送入 delta chunk 会立刻抛出 `DataError: A key frame is required after configure() or flush()`（已在探针 3 中复现）。
     - **正确流式算法**：配置 `optimizeForLatency: true`，保持单个 `VideoDecoder` 实例在整个 GOP 内持续打开，**绝不在 GOP 中途调用 `flush()`**；维护前瞻滑窗（`LOOKAHEAD = 4` 个 chunk）以驱动硬件解码管线吐帧，将 `output(frame)` 缓存入 `Map` 并立即 `.close()` 已越过的旧 `VideoFrame`（严格防止 GPU 纹理池泄漏）；**仅在循环回卷（`targetIdx < displayedIdx`）时 `close()` 并从关键帧 `0` 重建解码器**，且若同源帧复用（60fps 输出下约 60% 的帧满足 `targetIdx === displayedIdx`），执行 **`0` 次解码**！
  4. **端到端实测验证**（`proto-aurora-wc`，`150` 帧 `1920×1080 @ 60fps`，`videoSpeed = 4.0` 扫 `0–10s`，解码 `243` 个 3.3K 10-bit 视频帧）：
     - JS 视频同步均摊仅 **`0.65 ms/输出帧`**（`videoSpeed = 1.0` 时更降至 **`~0.16 ms/输出帧`**），`drawImage` + 128 柱频谱绘制 **`0.74 ms/帧`**；整条离线渲染管线直接从 **`4.35 fps` 跃升至 `18.92 fps`（3-rAF 默认） / `72.15 fps`（1-rAF + novsync）**，全片 `0` 报错！
     - 且天然支持 `rain-glass`（`gl.texSubImage2D(..., videoFrame)` 直接将 `VideoFrame` 上传 WebGL2 纹理，零 CPU 拷贝）与 `aurora-night`（离线分支将 `<video>` 换为 `<canvas>` 绘制 `VideoFrame` 或作为离屏背景层，支持 `filter: brightness(...)` 与 `object-fit: cover` 几何等价绘制）。

#### 方案 2：宿主侧 FFmpeg 预转码短 GOP / 全关键帧临时缓存，或宿主原生顺序供帧（类似 Remotion `<OffthreadVideo>`）

- **本机 FFmpeg 预处理实测**（`aurora-loop.webm` → 临时缓存）：
  - `1080p 8-bit VP9 -g 1`（全关键帧，`deadline realtime -cpu-used 8`）：预处理耗时 **`3.28 s`**，缓存体积 **`64.47 MB`**，尾部 `t=11.4s` 单点 seek 降至 `88.8 ms`（含进程启动）。但仍要经 `<video>` DOM seek 状态机与 10-bit→8-bit 精度损失。
  - `1080p MJPEG -q:v 2`：预处理仅 **`1.09 s`**，体积 **`33.33 MB`**；但 Chromium `<video>` 不支持 MJPEG，需宿主自定义 `muse-frame://` 协议按帧号返回 JPEG 图像（类似 Remotion `<OffthreadVideo>`），带来额外 `<img>` 解码 + HTTP 往返 + 有损压缩。
  - **宿主原生 FFmpeg 顺序解码 + 共享内存/自定义协议**：若由宿主拦截 `muse://` 下的 `.webm` 请求或提供宿主视频帧 Bridge API，通用性较强（甚至可解 H.264/HEVC，绕过 `proprietary_codecs = -1`），但工程复杂度显著高于 WebCodecs，且对已用 `data:video/webm;base64,...` 内联的壁纸（如 [rain-glass/film-data.js](../../wallpapers/rain-glass/film-data.js#L2)）无法仅靠 URL 拦截生效。

#### 方案 3：调整视频素材自身 GOP（如 `aurora-loop.webm` 从 `-g 275` 改为 `-g 24`）

- **本机实测**：重编 `3328×1920` 10-bit VP9（`-profile:v 2 -pix_fmt yuv420p10le -g 24 -crf 9`）体积仅由 `25.93 MB` 增至 **`29.37 MB`（`+13.3%`）**，单点最差 seek 帧数从 `275` 降至 `≤ 24`（理论最坏降 `11.5×`）。
- **局限**：**治标不治本**。即便 `-g 24`，平均每次 seek 仍要重解 `12` 帧 `3328×1920` 10-bit VP9（约 `+20–25 ms/帧`），无法达到 `60+ fps`；且对第三方或未来创作的新视频壁纸无通用保障（不过可作为 `muse-wallpaper-loop` Skill 的良好实践建议：默认推荐 `-g 24` 或 `-g 48`，兼顾随机 seek 友好性）。

#### 方案 4：四类方案横向对比

| 维度 | 方案 1：WebCodecs 流式顺序解码（推荐） | 方案 2A：宿主临时转码 `-g 1` VP9 缓存 | 方案 2B：宿主 FFmpeg 逐帧供图（OffthreadVideo 式） | 方案 3：素材改 `-g 24` |
| --- | --- | --- | --- | --- |
| 均摊解码复杂度 | **`O(1)`（同源帧 `0` 次，下一帧 `1` 次）** | `O(1)`（每帧解 1 个大 I-frame） | `O(1)` 顺序解 | `O(G)`（均解 `12` 帧） |
| 实测 `aurora` 均摊耗时 | **`0.16 ms/f`（1×） / `0.65 ms/f`（4×）** | ~5–10 ms/f（含 `<video>` seek） | ~3–6 ms/f（含解码+IPC） | ~20–30 ms/f |
| 10-bit 画质与原片保真 | **100% 原始比特流无二次压缩** | 二次有损转码（降 8-bit） | 取决于中间格式（JPEG 有损 / RAW 占内存） | 需重编素材 |
| 首帧启动延迟 | **~75 ms**（内存解析） | `2.2–3.3 s`（临时转码） | `~0.1 s`（起 FFmpeg 管道） | `0 ms` |
| 磁盘临时空间 | **0 MB**（常驻 ~26 MB RAM） | `64 MB+` / 源视频 | `0–50 MB` | 素材包 `+3.4 MB` |
| 第三方任意视频壁纸通用性 | 需接入统一离线解码 Helper（契约式，符合 ADR 0009） | 仅能拦截独立文件，难覆盖 `data:` 内联 | 需壁纸接入专用协议/标签 | 仅影响单包 |
| 硬件加速与软解回退 | **D3D11VA 硬解 + libvpx 软解全支持** | 依赖 `<video>` | 支持 `vp9_cuvid` / CPU 多线程 | 依赖 `<video>` |

**结论**：**首选方案 1（在宿主注入或官方共享脚本中提供轻量 `MuseOfflineVideo` WebCodecs 流式解码器，壁纸离线分支零依赖复用，并优雅回退至 `<video>` seek 兼容非 VP9/AV1 极端情况）**；同时在 `muse-wallpaper-loop` 中补充 `-g 24` 编码建议作为防劣化兜底。另外，针对 `3328×1920` 超分源片，WebCodecs 硬件解码 + GPU `drawImage` 缩放到 `1920×1080` 已仅耗 `0.16–0.65 ms/帧`，无需再为了“降分辨率省解码”引入有损预转码。

---

## 维度 3：打破 `3-rAF` 50 ms 天花板与 Chromium / QtWebEngine 离屏确定性步进机制

### 3.1 为什么当前必须 `3-rAF`，以及为什么它在 `160 Hz` 屏幕上仍被锁在 `20 fps`？

结合 QtWebEngine 架构（`RenderWidgetHostViewQt`、`WebEngineQuickWidget`、`DelegatedFrameNode`）与 Chromium Viz 管线（`components/viz/common/frame_sinks/begin_frame_source.cc`）以及我们的逐帧颜色编码实测探针（`io.muse.probe-raf`，向每帧画布写入与 `frameIndex` 一一对应的 RGB 编码并在输出 MP4 中逐帧校验）：

| `rafCount` | 默认 flags（`dpr=1.5`）FPS & 单帧耗时 | 默认 flags 帧同步精确度（120 帧） | `novsync`（`dpr=1.5`）帧同步精确度 | 机理剖析 |
| ---: | --- | --- | --- | --- |
| `0` | `17.70 fps`（`56.50 ms`） | `0/120` 精确；`114` 帧 lag=1，`5` 帧 lag=2–3 | `0/120` 精确；`119` 帧 lag=1 | 绘制尚未提交到 Viz 即被 `grab()` |
| `1` | `35.72 fps`（`27.99 ms`） | **`0/120` 精确；`119/120` 帧精确 `lag=1`！** | **`0/120` 精确；`119/120` 帧精确 `lag=1`！** | `rAF #1` 触发时刚进入 Blink `BeginMainFrame`，Viz 帧尚未 Swap 至 Qt `DelegatedFrameNode`，`grab()` 读到**上一帧已完成 Swap 的稳定画面** |
| `2` | `22.16 fps`（`45.13 ms`） | `104/120` 精确，`16` 帧 lag=1–2，`7` 次重复 | `1/120` 精确，`118` 帧 lag=1 | Qt `QQuickWidget` 场景图同步与 Viz 提交存在竞态，时而读到新帧、时而读到旧帧 |
| `3` | `15.12 fps`（`66.14 ms`） | `118/120` 精确（仍有 `2` 帧 lag=2） | **`120/120` 精确（0 重复，0 滞后）** | 多等 2 个 16.67 ms 周期强行赌赢异步 Swap，代价是 `≥ 50 ms/帧` |

**为什么 `160 Hz` 显示器上 `rAF` 仍是 `16.7 ms`（`60 Hz`）？**
- 探针实测 `rafDeltaP50Ms = 16.7 ms`（精准 `60.0 Hz`），`rafDeltaP95Ms = 50.0 ms`。
- 根因：离屏 `WebSurface` 设置了 `Qt::WA_DontShowOnScreen`（[WebSurface.cpp](../../apps/muse/WebSurface.cpp#L217)），没有绑定到物理显示器的 DWM/DXGI SwapChain VSync 事件，QtWebEngine 的合成器因此回落至 Chromium 的默认合成时钟 `DelayBasedBeginFrameSource`（`BeginFrameArgs::DefaultInterval() = base::Hertz(60) ≈ 16.667 ms`，见 `components/viz/common/frame_sinks/begin_frame_source.cc`）。连等 3 个周期即形成不可逾越的 **`50 ms（≤ 20 fps）`** 天花板。

### 3.2 方案 A：`--disable-frame-rate-limit` + `--disable-gpu-vsync`（单进程 vs 独立 Worker）

- **Chromium 一手源码行为**：
  - `content/browser/gpu/gpu_process_host.cc` 中 `--disable-frame-rate-limit` 自动派生 `--disable-gpu-vsync`；
  - `ui/compositor/compositor.cc` 忽略 `SetDisplayVSyncParameters` 限速；`cc/scheduler/scheduler_state_machine.cc` 跳过 `IsDrawThrottled()` 门控；`ui/gl/direct_composition_surface_win.cc` 开启 `AllowTearing()`。
- **本机 QtWebEngine 6.140 实测真相（极其关键！）**：
  - 仅开启 `--disable-frame-rate-limit --disable-gpu-vsync` **而不改 `3-rAF`**：`spectrum-bars`（`dpr=1.0`）仅从 `19.63 fps` 小幅升至 **`21.63–27.29 fps`**，且 `rafDeltaP50Ms` 仍高达 **`17.0 ms`**！这是因为在 `Qt6WebEngineCore.dll` 离屏 `QQuickWidget` 中，页面连续 2 次空转 `rAF`（无 DOM/Canvas 脏区）仍由 Qt/Chromium 定时驱动。
  - **但一旦配合 `1-rAF`（或事件驱动 Swap 同步）+ `dpr = 1.0`**：
    - `dpr1_novsync_raf1_solid_1080p`：`rafDeltaP50Ms` 从 `16.7 ms` 降至 **`10.6 ms`**，实测飙升至 **`95.62 fps`（`10.46 ms/f`）**！
    - `wc_dpr1_novsync_r1_4x_150f`（含 3.3K 10-bit VP9 WebCodecs 解码 + 128 柱绘制）：实测达到 **`72.15 fps`（`13.86 ms/f`）**！
- **单进程 `muse.exe` 开启进程级开关的安全性与兼容性评估**：
  - 虽然 `#37` 已将内置壁纸与挂件的实时渲染切换为宿主 `16 ms` `QTimer` 帧时钟（[App.cpp](../../apps/muse/App.cpp#L221-L222)）且源码审计确认三套内置壁纸与 `now-playing` 在宿主实时模式下均不调用 `requestAnimationFrame`，**但仍严禁对桌面常驻主进程 `muse.exe` 全局开启上述开关**，原因有三：
    1. **Hub 窗口存在 18 处 CSS `transition` 与 `@keyframes context-pop`**（[apps/muse/hub/hub.css](../../apps/muse/hub/hub.css#L247-L1160)）以及 Chromium 平滑滚动动画；无 VSync 限速下鼠标悬停/滚动与实时 `<video>` 桌面播放会引发 GPU 满载飙帧与画面撕裂（`AllowTearing`）。
    2. **无法隔绝第三方壁纸/挂件**：任何自定义页面若含 CSS 动画或未遵守规范的 `rAF`，将导致整个桌面进程 GPU 100% 空转耗电。
    3. **更致命的 HiDPI 冲突**：`QT_ENABLE_HIGHDPI_SCALING=0` 与 `--force-device-scale-factor=1` 同样是进程级开关；若加在主 `muse.exe` 上，用户 150%/200% 屏幕上的 **Hub 窗口与桌面壁纸将全部变模糊/缩小**！

### 3.3 方案 B：Chromium `HeadlessExperimental.beginFrame` 与独立 `--render-worker` 子进程架构

- **QtWebEngine 6.140 一手实证**：
  - 二进制检索本机 `E:\Qt\6.12.1\msvc2022_64\bin\Qt6WebEngineCore.dll`：
    - `enable-begin-frame-control`: **`0` 次**（未编译进 QtWebEngine）
    - `deterministic-mode`: **`0` 次**
    - `HeadlessExperimental.beginFrame`: **`0` 次**
    - `disable-frame-rate-limit` / `disable-gpu-vsync` / `run-all-compositor-stages-before-draw`: 各 **`1` 次**（已编译）
  - 实时 CDP WebSocket 实测（`--remote-debugging-port=19223`）：尽管 `/json/protocol` 静态协议描述符列出了 `HeadlessExperimental`，实际向页面目标调用 `HeadlessExperimental.enable` 和 `HeadlessExperimental.beginFrame` 均返回：
    ```json
    {"id": 2, "error": {"code": -32601, "message": "'HeadlessExperimental.beginFrame' wasn't found"}}
    ```
  - **原因**：`HeadlessExperimentalHandler` 位于 Chromium `headless/lib/browser/protocol/headless_experimental_handler.cc`，属于独立 Headless Shell 嵌入层，而 QtWebEngine 直接基于 `content/` 构建，未链接 `headless/`。且即便在独立 Chrome Headless 中，`--enable-begin-frame-control` 也是进程级开关，会冻结同进程所有非 BeginFrameControl 可见窗口的自动刷新。
  - **结论**：**在 QtWebEngine 内部放弃 CDP `HeadlessExperimental.beginFrame` 路线**；若未来需要真零延迟一步出帧，可通过 Qt 原生 `QQuickRenderControl` 或独立受控子进程实现。
- **受控离屏渲染子进程（`muse.exe --render-worker`）架构评估**：
  - 保持 [ADR 0010](../adr/0010-offline-render-mcp-extension.md) 的对外单一入口不变：用户与 Agent 仍只对接运行中 `muse.exe` 的进程内 MCP Server（`muse_start_render / status / cancel / frame`），不暴露独立 CLI 或第二套状态存储。
  - 在 `OfflineRenderManager` 内部按需拉起同二进制 `muse.exe --render-worker` 子进程（不创建 Hub、托盘、桌面壁纸、WASAPI `AudioRuntime` 或 `MediaSession`，仅托管离屏渲染上下文），主进程通过命名管道/匿名管道或共享内存向 Worker 下发已预计算好的离线分析结果与配置快照，并在任务结束、取消或宿主退出时（结合 Windows Job Object `JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE`）100% 清理子进程。
  - **四重核心收益**：(1) 专属启用 `QT_ENABLE_HIGHDPI_SCALING=0` + `--force-device-scale-factor=1` 彻底根除 HiDPI 超采样；(2) 专属启用 `--disable-frame-rate-limit --disable-gpu-vsync` 零风险释放帧率；(3) 彻底解除 `QWidget::grab()` 对实时桌面壁纸 `16 ms` 帧时钟与 Hub UI 主线程的阻塞；(4) 直接打开 **`K`-Worker 分段并行渲染** 大门。

### 3.4 方案 C：帧捕获方式对比（取代 `QWidget::grab()`）与消除 `3-rAF` 盲等

| 捕获方案 | 实测 / 预期 `1080p` 延迟 | 覆盖范围（DOM+CSS+文字+视频+Canvas/WebGL） | 同步确定性机制 | 改造复杂度与可行性 |
| --- | ---: | --- | --- | --- |
| **现行 `QWidget::grab()`（`dpr=1.5`）** | `28–56 ms` | 全覆盖 | 无（需 `3-rAF` 盲等） | 现状 |
| **`QQuickWidget::grabFramebuffer()` 直读（`dpr=1.0`）+ 跳过 `composite`** | **`~5–8 ms`** | **全覆盖** | 配合 `QQuickWindow::afterRendering` / `frameSwapped` 或 `1-rAF` 流水线 | **低（极高性价比，优先推荐）** |
| **`QQuickRenderControl` + `QQuickWebEngineView`（QRhi/D3D11 纹理 + 双缓冲 Staging 读回）** | **`~2–4 ms`** | **全覆盖** | 宿主通过 `QQuickRenderControl::polishItems/sync/render` 主动驱动场景图 + 监听 Chromium Swap 脏信号 | 中高（需引入 `Qt6::WebEngineQuick` 模块；零 `QPixmap` 中转，支持双缓冲异步 GPU 读回） |
| **CDP `Page.captureScreenshot`** | **PNG `131.1 ms` / JPEG `63.6 ms`（本机实测）** | 全覆盖 | 内部走 `CopyOutputRequest`，但被 PNG/JPEG 编码 + Base64 拖垮 | **淘汰（比现状更慢）** |
| **JS `ctx.getImageData` / `gl.readPixels`** | **`28.7 ms`（本机实测 `getImageData` 1080p）** | **不完整（丢失 DOM 歌词/题签/CSS 暗角/`<video>` 合成层）** | 同步 | **淘汰（更慢且不通用）** |

**如何根治 `3-rAF` 盲等（两种高确定性同步机制）**：
1. **机制 1（零协议破坏的 `1-rAF` 流水线深度 = 1，或 `frameToken` 像素校验）**：
   - 如 §3.1 探针证实，在 `1-rAF` 下 Chromium 与 Qt 构成天然 1 帧流水线（`lagCounts: {"1": 119}`）。然而纯依赖“永远精确 lag=1”在重载/低配机上仍存在偶发 `lag=2` 风险。
   - **彻底确定性方案**：在 `QWebEngineView` 内部的 `QQuickWidget` 上，Chromium 每次提交完一帧新的 `CompositorFrame` 后都会调用 `QQuickItem::update()` 触发 `QQuickWindow::afterRendering` / `frameSwapped`（或通过在页面 1×1 隐蔽角点/离屏 metadata 甚至 Qt `DelegatedFrameNode` 提交计数确认新帧已真正落入 `QQuickWidget` 帧缓冲）。
   - 具体流程：宿主发 `frame k` → 页面同步完成 `WebCodecs` 解码 + `step()` 绘制 → 仅等待 **`1` 次 `requestAnimationFrame`**（确保 Blink 将脏区提交至 Viz）即发 `frameDone(k)` → 宿主收到 `frameDone(k)` 后**等待下一次 `QQuickWindow::afterRendering`（确认本次提交的帧已被 Qt SceneGraph 消费上屏）立即执行 `grabFramebuffer()`**！
   - 这样既彻底消除 `3-rAF` 盲等（从 `50 ms` 降至 **`10–14 ms`**），又在任意快慢硬件上达到 **100% 帧号精确同步（`0` 丢帧、`0` 错位、`0` 重复帧）**！
2. **机制 2（离线渲染流水线重叠）**：
   - `QQuickWidget::grabFramebuffer()` 完成的瞬间（拿到 `QImage` 像素后），**立刻向页面派发 `frame k+1`**，将本帧的挂件合成、采样帧更新、内存拷贝与管道入队全部与页面渲染 `frame k+1` 并行重叠，直接把 `2–4 ms` CPU 尾开销隐藏到下一帧 GPU/JS 时间窗中。

### 3.5 方案 D：多 Worker 分段并行渲染（类 Remotion 架构）

借助 `#36` 已实现的整曲离线非因果分析（全曲 `05:38` 仅需 `~1.5 s`）与 `#37` 确定性帧时钟，可将 `[0, N)` 总帧数切分为 `K` 个连续区间交由 `K` 个 `--render-worker` 进程并行渲染，各区间独立输出临时无音频 H.264 段（`-c:v ... -f mp4` 或 `.ts`/`.mkv`），最后由 `ffmpeg -f concat -safe 0 -i list.txt -i audio -c:v copy -c:a aac -movflags +faststart` **零重编码毫秒级无损拼接**（`copy` 拼接 5 分钟视频仅耗时 `< 0.5 s`）。

- **本机实测验证（`K = 4` 并行 `muse.exe`，流式 WebCodecs `aurora` 1080p60，`videoSpeed = 4.0` 压力负载）**：
  - 即使尚未做轻量化 `--render-worker`（每个测试进程仍背负了多余的 Hub + Preview Wallpaper，共 `12` 个 WebEngine 视图 + `4` 个 `libx264` 并发，且视频解码负荷是正常 `1×` 速度的 `4×`！），`4` 个进程并行渲染 `600` 帧最大单段渲染耗时 `5,317 ms`，**聚合吞吐已达 `112.85 fps`（`1.88×` 实时）**！
  - 改为轻量化 `--render-worker`（无 Hub/Preview）+ 正常 `1×` 视频倍速 + 共享 NVENC/受控线程 `libx264`（每 Worker `-threads 4` 避免 4×16 线程争抢）后，`K = 4` 预期可达 **`200–260+ fps`**。
- **切分边界视觉连续性约束（源码级审查发现，极易踩坑！）**：
  1. **常规因果时间响应收敛（短记忆）**：查阅各壁纸源码，`aurora-night` 的 `presence`（260/680 ms）、`beatPulse/onsetPulse`（180/140 ms）、`heights`（默认 `releaseMs = 20 ms`，最大 `800 ms`）、`starfield` `smoothEnergy/rhythmPulse`（`360 ms`）均为指数衰减因果滤波，在切片起点前插入 **`1.0–2.0 s`（60–120 帧）静默预热前缀**（向页面正常喂入真实音频帧与时间戳推进状态，但**跳过 `grab()` 与编码**，仅跑 JS 数学逻辑 `step()`，120 帧纯 JS 预热耗时仅 `< 30 ms`！）即可使 `3τ–5τ` 收敛误差 `< 1%`。
  2. **歌词消散粒子切点选择**：[aurora-night/lyric-dissolve.js](../../wallpapers/aurora-night/lyric-dissolve.js) 仅在换句时产生持续 `~1–2 s` 的粒子爆发。切片边界优先避开 LRC 换句后 `2 s` 内（或 `2 s` 纯 JS 预热覆盖），可做到肉眼零接缝。
  3. **路径依赖累积量边界（关键例外）**：[rain-glass/wallpaper.js](../../wallpapers/rain-glass/wallpaper.js#L295) 中 `rainTime += dt * settings.rainSpeed * (1 + reaction * (audio.energy * .18 + audio.pulse * .35))` 是从 `t = 0` 累积的路径积分。对于含此类无衰减累积状态的壁纸，若直接跳到切片起点会导致雨滴位置在切片交界处跳变——可通过三种方式解决：(a) 预热阶段对 `frame 0 .. f_start-1` 仅运行纯 JS `step()` 不画 Canvas（对 `rain-glass` 等需区分 `simulateOnly`）；(b) 在 `ready.capabilities` 中新增 `seekableParallel: true` 能力声明，仅对可切片壁纸启用多 Worker；(c) 即使单 Worker 优化后也已达 `70–100+ fps`，本身已超越实时！
- **内存与显存预算**：单个轻量化 `--render-worker`（1080p 离屏表面 + 26 MB WebM 缓冲）约占 `300–450 MB RAM` 与 `150–250 MB VRAM`。`K = 4` 约 `1.5 GB RAM` / `0.8 GB VRAM`，在本机（`32 GB VRAM`）毫无压力；自适应策略可设为 `K = clamp(floor(physicalCores / 4), 1, min(4, floor(durationSec / 20)))`（短于 20s 片段直接单 Worker 免启动开销）。

---

## 维度 4：CPU/GPU 读回、合成、管道 I/O 与 FFmpeg 编码链路优化

逐项对照源码与 §1.3 实测数据：

1. **修复 HiDPI 隐性超采样（P0 必做，收益最大：`~17–44 ms/帧`）**：
   - 在独立 `--render-worker` 中强制 `QT_ENABLE_HIGHDPI_SCALING=0` + `--force-device-scale-factor=1`；或若在同进程内临时过渡，将 `setOffscreenSize` 设为逻辑尺寸除以 `devicePixelRatioF()`（注意：仅缩逻辑尺寸会导致页面 `window.innerWidth` 变小改变 CSS 布局如 `aurora-night` 的 `layoutStage()`，因此**只有独立 Worker 设置 `dpr = 1.0` 才同时保证 100% 布局一致与零缩放！**）。
2. **直读 `QQuickWidget::grabFramebuffer()` 并消除 0 挂件冗余合成与大块堆分配（预计省 `~4–6 ms/帧`）**：
   - 绕过 `QWidget::grab()` 的 `QPixmap` 中转，直接查找 `QWebEngineView` 内嵌的 `QQuickWidget` 子控件调用 `grabFramebuffer()`（返回即 `QImage`；需确认像素格式，若为 `Format_RGBA8888_Premultiplied` 可直接以 FFmpeg `-pixel_format rgba` 传入，**彻底免除 BGRA↔RGBA 格式转换！**）。
   - [OfflineRenderer.cpp](../../apps/muse/OfflineRenderer.cpp#L1425-L1448)：当 `surfaces.size() == 1`（0 挂件，最常见场景）且壁纸尺寸与格式匹配时，**完全跳过 `QImage composite` 分配、`fill(Qt::black)` 与 `QPainter::SourceOver` 全屏混合**，直接复用壁纸 `QImage`！仅在存在挂件时就地 `QPainter(&wallpaperImage)` 叠加小区域挂件（壁纸本身不透明，无需再建底图与 `fill(Qt::black)`）。
   - [OfflineRenderer.cpp](../../apps/muse/OfflineRenderer.cpp#L1478-L1512) & [FfmpegMuxer.h](../../apps/muse/FfmpegMuxer.h#L63-L68)：将 `FfmpegMuxer` 改为**固定大小预分配缓冲池（例如 `8` 个预分配好的 `8.29 MB` 复用槽，生产/消费双队列归还复用）**，彻底消除每帧 `8.29 MB` 的 `VirtualAlloc / VirtualFree` 与零填充缺页；同时将采样帧复制降频为仅按 `1000 ms` 墙钟间隔（或在编码后台线程浅拷贝引用）而非高频 `frameIdx % 15`。
3. **Win32 匿名管道缓冲区（`CreatePipe`）**：
   - Microsoft Learn `CreatePipe` 官方文档指出 `nSize` 为建议值，系统用于计算管道缓冲并在非分页池分配。源码 [FfmpegMuxer.cpp](../../apps/muse/FfmpegMuxer.cpp#L205) 实际已设为 `4 MiB`（约半帧 1080p BGRA），并非默认 4 KB。
   - 本机实测：`4 MiB` 纯管道吞吐 `613.0 fps`（`4.85 GB/s`），升至 `16 MiB`（可容纳 2 个完整 1080p 帧）小幅升至 `666.9 fps`（`5.28 GB/s`），并将每帧 `WriteFile` 块从 `1 MiB` 增至 `4 MiB`–`8.29 MiB` 可进一步减少内核切换次数。无需引入复杂共享内存。
4. **像素格式、`swscale` 与 FFmpeg 硬件编码器（遵守“仅调用本地 `ffmpeg`，无非 FFmpeg 回退”约束）**：
   - `swscale`（BGRA→YUV420P）本机单线程仅 `~0.33 ms/帧`（`510.5 fps`），并非瓶颈（实测 `-filter_threads 8` 无额外收益反而略慢 1%）。
   - **编码器选型策略**（全部在 `FfmpegMuxer` 调用本地 `ffmpeg.exe` 内部完成）：
     - **高画质软件默认升级**：将 `libx264 -preset medium -crf 18` 评估调整为 **`-preset fast -crf 18`**（本机 `156.3 → 194.9 fps`，体积仅 `+3.5%`：`8.63 → 8.93 MB`，肉眼画质无损）或提供 `quality` / `balanced` / `fast` 编码预设（`veryfast` 可达 `273.1 fps` 且体积反小至 `8.14 MB`）。
     - **可选/自动探测 NVIDIA 硬件编码（`h264_nvenc`）**：本机 `ffmpeg-win-x86_64-v9.0.2.exe` 已内置 `h264_nvenc` / `hevc_nvenc` / `h264_amf` / `h264_qsv`。实测 `h264_nvenc -preset p4 -rc vbr -cq 18 -b:v 0` 达 **`248.2 fps`**（`p1` `262.1 fps`，`hevc_nvenc p4` `325.6 fps`），最大优势是 **零 CPU 占用**，在多 Worker 并行渲染或中低端 CPU（6–8 核，软件 `libx264 medium` 仅 40–60 fps）上能彻底释放 CPU 给 Chromium 渲染。
     - **NVENC 关键注意点**：(a) NVENC `-cq 18` 同等数值下码率远高于 `libx264 -crf 18`（实测 5s 体积 `25.08 MB` vs `8.63 MB`，约 `2.9×`），生产配置应对齐 VMAF/码率使用 **`-preset p5 -rc vbr -cq 22 -b:v 0 -multipass qres`** 或提供显式参数；(b) 启动前用 `ffmpeg` 1 帧空探测（`< 100 ms`）确认本机驱动支持 `h264_nvenc`，失败则透明回退至同 `ffmpeg.exe` 内的 `libx264`；(c) 消费级 NVIDIA GeForce 卡驱动现已支持 8 路并发 NVENC 会话（RTX 5090 D 轻松支持 `K = 4` 并行编码）。

---

## 维度 5：长视频离线声部分离（`stems`）吞吐评估

当用户选择的 `audioSource != "mix"`（如 `vocals`、`drums`、`bass`、`accompaniment`）时，[OfflineRenderer.cpp](../../apps/muse/OfflineRenderer.cpp#L842-L900) 调用 [OfflineStems.cpp](../../engine/musestems/OfflineStems.cpp#L357-L664) 执行整曲非因果分离。

### 5.1 本机实测与线性回归（`scnet-3.9-fp16.onnx` + DirectML）

使用 `build/mixed-capture-qa/sdk/bin/stems` 完整模型包在隔离 `muse.exe` 中对同源 `15 s` 与 `60 s`（`48 kHz stereo` OGG）音频执行真实 `audioSource: "vocals"` 任务：

| 音频时长 | `decoding` | **`stems`（DirectML `scnet-3.9-fp16.onnx`）** | 推理 Chunk 数（`hop = 0.952 s`） | 推算稳态速率 |
| ---: | ---: | ---: | ---: | --- |
| `15.0 s` | `81 ms` | **`3,039 ms`** | `17` | 含 `~2.15 s` 一次性冷启动 |
| `60.0 s` | `83 ms` | **`5,722 ms`** | `64` | `Δ45s / Δ2.683s` = **`16.77× 实时`**（`59.6 ms/秒音频`） |
| **`338.33 s`（`05:38.33` 外推）** | `~450 ms` | **`~22.3 s`**（`= 2.15 + 338.33 × 0.0596`） | `357` | **`15.2× 实时`（含冷启动）** |

**核心区分**：
- **在本机（RTX 5090 D DirectML）上，离线分轨不是长视频渲染的主瓶颈**：整首 `05:38` 分轨仅约 **`22 秒`**，远小于当前未优化渲染的 `~89 分钟`；即便未来将渲染优化到 `1.5–2 分钟`，分轨也仅占总耗时的 `~15%–20%`。
- **但在集显 / CPU 回退机器上，分轨将成为显著瓶颈**：据仓库既有实测（[docs/research/native-stems-overnight.md](native-stems-overnight.md#L79-L83)），AMD 集显单次 `1.95 s` 推理约 `930 ms`，CPU 4 线程 `3.9 s` 约 `642 ms/次`，乘以 `357` 块即达 **`3.8–5.5 分钟`**。

### 5.2 源码级可优化空间审查（[OfflineStems.cpp](../../engine/musestems/OfflineStems.cpp) & [NativeScnet.cpp](../../engine/musestems/native/NativeScnet.cpp)）

1. **重叠率过高（`75%` 总上下文重叠，`4.1×` 算力冗余）**：[OfflineStems.cpp](../../engine/musestems/OfflineStems.cpp#L498-L500) 固定 `hop = contextFrames / 4`（`scnet-3.9` 中 `contextFrames = 171,990 ≈ 3.90 s`，`hop = 41,984 ≈ 0.952 s`，`valid = 2·hop ≈ 1.904 s`，两侧各留 `~1.0 s` 弃用 margin）。若验证 `valid = 3·hop` 或 `hop = contextFrames / 3`（两侧各留 `0.65 s` margin + Hann 淡入淡出）不引入块边界伪影，推理块数可直降 **`25%–33%`**。
2. **STFT 缓存未启用**：[OfflineStems.cpp](../../engine/musestems/OfflineStems.cpp#L443) 硬编码 `reuseInputTransforms = false`（因 [NativeScnet.cpp](../../engine/musestems/native/NativeScnet.cpp#L164-L168) 的平移校验假设窗口步进等于输出长度 `count = valid`，而离线步进为 `hop = valid / 2`）。解耦 `shift` 与 `count` 后可复用 75% 的 STFT 帧（但在 GPU 上 STFT 占比小，主要利好 CPU 路径）。
3. **固定 `batch = 1` 限制**：[NativeScnet.cpp](../../engine/musestems/native/NativeScnet.cpp#L105-L115) 严格校验静态张量形状 `{1, 4, 2049, T}`，当前导出 ONNX 图不支持 `batch > 1`；且单次 `scnet-3.9` 已较饱和 DirectML（`~57 ms/块`），大 batch 收益有限且会成倍抬升显存（单块已需 ~1.1 GB 显存）。
4. **单线程零相位 64-tap Sinc 重采样（[OfflineStems.cpp](../../engine/musestems/OfflineStems.cpp#L250-L281)）**：对 `48 kHz ↔ 44.1 kHz` 双程串行标量卷积（`05:38` 约 `3,200 万` 样本 × 64 tap × 2 声道），改为多线程分块或 SIMD 可将重采样开销压缩 `8×+`。
5. **模型会话跨任务缓存**：同进程常驻缓存 DirectML `Ort::Session`（或空闲 5 分钟释放）可省去每次任务 `~2.15 s` 冷启动。

---

## 维度 6：综合架构推荐与分阶段优化路线图

### 6.1 分阶段优化路线与量化收益预测

以用户实测基准任务——**`05:38.33`（`20,300` 帧）`aurora-night` `1920×1080 @ 60fps`（`mix` 混音，默认 `videoSpeed = 1.0`）** 为统一标尺：

| 阶段 | 核心改造内容 | 涉及文件与 ADR 影响 | 预期 `1080p60` 吞吐（本机） | `05:38` 预计总耗时 | 相对基线提速 |
| --- | --- | --- | ---: | ---: | ---: |
| **现状基线** | `<video>` 逐帧 Seek + `3-rAF` 60 Hz + `dpr=1.5` 隐性超采样 + 冗余合成 | — | **`~3.8 fps`**（尾部 `2.5 fps`） | **`~89 分钟`** | `1.0×` |
| **P0：立竿见影止血**（1–2 天） | 1. **WebCodecs 流式 `O(1)` 视频解码**（封装统一 `MuseOfflineVideo` 逻辑接入 `aurora-night`、`rain-glass`，含 `prefer-hardware` + 软解回退 + 同源帧 0 解码）<br>2. **消除 0 挂件 `composite` 拷贝 & 预分配帧缓冲池**（`OfflineRenderer.cpp` + `FfmpegMuxer.cpp` 管道升至 `16 MiB`）<br>3. `muse-wallpaper-loop` 建议默认 `-g 24` | `wallpapers/aurora-night/wallpaper.js`<br>`wallpapers/rain-glass/street-film.js`<br>`apps/muse/OfflineRenderer.cpp`<br>`apps/muse/FfmpegMuxer.cpp`<br>（**无需新 ADR**，完全符合 ADR 0009/0010） | **`~19–20 fps`**（已消除 O(N²) 塌缩，触及 3-rAF 50 ms 天花板） | **`~17.5 分钟`** | **`5.1×`** |
| **P1：独立 Worker + 打破 50 ms 天花板**（3–5 天） | 1. **引入受控 `--render-worker` 子进程**（同二进制 `muse.exe`，无 Hub/托盘/桌面视图；独享 `QT_ENABLE_HIGHDPI_SCALING=0` + `--force-device-scale-factor=1` + `--disable-frame-rate-limit --disable-gpu-vsync`，Windows Job Object 托管生命周期）<br>2. **Qt 帧交换事件同步 + `1-rAF`（取代 `3-rAF` 盲等）** + `QQuickWidget::grabFramebuffer()` 直读（零 `QPixmap`、零 HiDPI 缩放）<br>3. 捕获后立即派发 `frame k+1` 实现 CPU/GPU 流水线重叠 | `apps/muse/Main.cpp`<br>`apps/muse/OfflineRenderer.*`<br>`apps/muse/WebSurface.*`<br>内置壁纸/挂件 `commitOfflineFrame`（兼容老包保留回退）<br>**修订 ADR 0010**（说明进程内 MCP 内部托管无头同二进制 Worker，外部边界不变）与 **ADR 0009**（允许 `1-rAF` 宿主 Swap 同步契约） | **`~70–100 fps`**（已实测原型 `72.15 fps`；加上直读 `grabFramebuffer` 与去冗余拷贝可达 `90–110 fps`，**超越实时 `1.5×–1.8×`**） | **`~3.1–4.8 分钟`** | **`19×–29×`** |
| **P2：多 Worker 分段并行 + 可选硬件编码**（3–5 天） | 1. **`K`-Worker 时间切片并行渲染**（自适应 `K = 2..4`，切点避开换句 + `1–2 s` 纯 JS 预热，FFmpeg `-f concat -c copy` 毫秒级无损拼接 + 音画封装；通过 `capabilities.parallelSlice` 对路径依赖累积状态壁纸安全门控）<br>2. **FFmpeg 内部编码优化**：`libx264` 提供预设（默认 `fast` / 高速 `veryfast`）+ 自动探测 **`h264_nvenc`**（`-preset p5 -rc vbr -cq 22 -b:v 0`，失败自动回退同 `ffmpeg` 内 `libx264`） | `apps/muse/OfflineRenderer.*`<br>`apps/muse/FfmpegMuxer.*`<br>`wallpapers/README.md`（新增可选 `capabilities` 字段）<br>**新 ADR 或扩展 ADR 0010**（多 Worker 切片与预热契约） | **`~180–260+ fps`**（`3×–4.3×` 实时；未优化版原型 `K=4` 4× 压测已实测 `112.85 fps`） | **`~1.3–1.9 分钟`**（含 `~1.5 s` 音频分析；若开启 `stems` 再加 `~22 s`） | **`47×–68×`** |
| **P3（远期可选）：`QQuickRenderControl` 零拷贝 RHI 读回** | 在 `--render-worker` 中用 `QQuickRenderControl` + `QQuickWebEngineView`（QRhi D3D11 纹理 + 双缓冲 Staging Buffer）替代 `QQuickWidget::grabFramebuffer()`，彻底消除同步 GPU 管线停顿 | `apps/muse/CMakeLists.txt`（引入 `Qt6::WebEngineQuick`）+ Worker 渲染宿主重写 | 单 Worker **`~120–160 fps`**；`K=4` **`300+ fps`** | **`~1.0–1.2 分钟`** | **`75×+`** |

### 6.2 推荐立即执行的落地顺序

1. **优先完成 P0 + P1 组合（性价比最高，直接把 `05:38` 从 `~89 分钟` 压到 `~3–4 分钟`，超越实时渲染！）**：
   - P0 的 WebCodecs 流式解码彻底根治了 `O(N²)` 雪崩，代码量极小（~100 行纯 JS 零外部依赖），画质 100% 原始 10-bit 无损；
   - P1 的 `--render-worker` 同二进制子进程一举解决了 **HiDPI 2.25× 超采样漏洞**、**进程级 Chromium 无 VSync 开关安全隔离**、**实时桌面壁纸防卡顿** 以及 **`1-rAF + Qt Swap` 事件同步打破 50 ms 天花板** 四大结构性难题。
2. **随后落地 P2（面向 5 分钟以上长视频与 4K 导出，压进 `1.3–1.9 分钟` 区间）**：
   - 将长视频切分为 `2–4` 段并行出片 + FFmpeg 自动探测 `h264_nvenc`（对中低端 CPU 用户尤为关键），同时对 `rain-glass` 等含路径累积积分状态的壁纸提供显式 capability 门控或纯 JS 预演以防切片跳变。
3. **暂缓 P3**：在 P1 + P2 已实现 `180–260+ fps`（`05:38` 视频不足 2 分钟出片）且完全基于现有 `QtWebEngineWidgets` 体系的前提下，引入 `QtWebEngineQuick` + `QQuickRenderControl` 的维护成本与收益比偏低，可待未来支持 4K60 或更高吞吐需求时再启动。

### 6.3 风险与取舍清单

| 风险点 | 具体表现 | 缓解措施 |
| --- | --- | --- |
| **WebCodecs 兼容性与显存泄漏** | 未及时调用 `VideoFrame.close()` 会耗尽 GPU 解码帧池导致卡死；非 VP9/AV1 编码（如旧包 MP4/H.264）不受 QtWebEngine 免专利构建支持 | 封装统一 `MuseOfflineVideo` Helper，在 `try/finally` 与滑窗淘汰中强制 `.close()`；容器不支持或 `isConfigSupported` 返回 `false` 时自动回退至 `<video>` seek |
| **`1-rAF` 同步在新硬件/重 WebGL 场景下的竞态** | 仅靠固定 `1-rAF` 而无 Qt SceneGraph 同步信号，在极端卡顿帧可能出现 `lag=1` 变为 `lag=2` | 宿主侧绑定 `QQuickWindow::afterRendering` / `frameSwapped` 计数确认新帧已提交，并保留 1 帧尾冲刷（flush）与集成测试逐帧 RGB 索引校验（如同本次探针 `verify_frame_uniqueness`） |
| **多 Worker 切片边界微弱不连续** | 离散状态机（如 `starfield.js` `beatCycle % 4`）或路径积分（`rain-glass` `rainTime`）在切片边界存在相位差 | 对带状态积分的壁纸默认走单 Worker（已达 `70–100 fps`）；对可并行壁纸执行 `1–2 s` 纯 JS 预热并避开 LRC 换句时刻切分 |
| **NVENC 码率/画质与驱动兼容性** | `-cq 18` 体积偏大；部分无独显/旧驱动机器不可用 | 仅作可配置/自动探测加速项，启动前 1 帧自检，失败无缝回退 `libx264`；校准 `-cq 21–22` 对齐 `libx264 -crf 18` 观感与体积 |
| **孤儿 `--render-worker` 进程残留** | 主进程崩溃退出时可能残留后台 Worker | Windows 创建 Job Object 并设置 `JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE`，将所有 Worker 与 `ffmpeg.exe` 纳入同一 Job 树，保证宿主异常终止时操作系统自动回收全部子进程 |

---

## 第一手参考资料与证据索引

### 仓库源码与架构决策
- [apps/muse/OfflineRenderer.cpp](../../apps/muse/OfflineRenderer.cpp#L842-L936)（离线分析与分轨调度）、[L1302-L1529](../../apps/muse/OfflineRenderer.cpp#L1302-L1529)（逐帧派发、合成、采样、拷贝与推送）
- [apps/muse/WebSurface.cpp](../../apps/muse/WebSurface.cpp#L131-L155)（`QWebChannel` 桥接）、[L214-L219](../../apps/muse/WebSurface.cpp#L214-L219)（`WA_DontShowOnScreen` 离屏窗属性）、[L389-L421](../../apps/muse/WebSurface.cpp#L389-L421)（`setOffscreenSize` 与 `captureImage` HiDPI 降采样路径）
- [apps/muse/FfmpegMuxer.cpp](../../apps/muse/FfmpegMuxer.cpp#L203-L258)（`4 MiB` `CreatePipe` 与 `libx264 -preset medium -crf 18` 参数）、[L459-L492](../../apps/muse/FfmpegMuxer.cpp#L459-L492)（异步写管道线程）
- [apps/muse/App.cpp](../../apps/muse/App.cpp#L67-L130)（实时宿主帧时钟）、[L221-L222](../../apps/muse/App.cpp#L221-L222)（`16 ms` `Qt::PreciseTimer`）
- [wallpapers/aurora-night/wallpaper.js](../../wallpapers/aurora-night/wallpaper.js#L177-L206)（`<video>` 离线 seek）、[L295-L298](../../wallpapers/aurora-night/wallpaper.js#L295-L298)（`3-rAF` `commitOfflineFrame`）
- [wallpapers/rain-glass/street-film.js](../../wallpapers/rain-glass/street-film.js#L55-L75)（局部视频 seek）、[wallpapers/rain-glass/wallpaper.js](../../wallpapers/rain-glass/wallpaper.js#L270-L296)（`3-rAF` 与 `rainTime` 累积状态）
- [wallpapers/spectrum-bars/wallpaper.js](../../wallpapers/spectrum-bars/wallpaper.js#L216-L219)、[widgets/now-playing/widget.js](../../widgets/now-playing/widget.js#L191-L194)（`3-rAF` 屏障）
- [engine/musestems/OfflineStems.cpp](../../engine/musestems/OfflineStems.cpp#L215-L283)（零相位 Sinc 重采样）、[L443](../../engine/musestems/OfflineStems.cpp#L443)（`reuseInputTransforms = false`）、[L498-L500](../../engine/musestems/OfflineStems.cpp#L498-L500)（`hop = contextFrames / 4` 重叠率）
- [engine/musestems/native/NativeScnet.cpp](../../engine/musestems/native/NativeScnet.cpp#L105-L115)（静态 `batch=1` 形状约束）、[L164-L168](../../engine/musestems/native/NativeScnet.cpp#L164-L168)（STFT 缓存平移条件）
- [docs/adr/0008-offline-noncausal-analysis.md](../adr/0008-offline-noncausal-analysis.md)、[docs/adr/0009-host-driven-frame-clock.md](../adr/0009-host-driven-frame-clock.md)、[docs/adr/0010-offline-render-mcp-extension.md](../adr/0010-offline-render-mcp-extension.md)

### 本机 Qt 6.12.1 / QtWebEngine 6.140.0 头文件与二进制实证
- `E:\Qt\6.12.1\msvc2022_64\include\QtWebEngineCore\6.12.0\QtWebEngineCore\private\qtwebenginecore-config_p.h`（`QT_FEATURE_webengine_proprietary_codecs = -1`）
- `E:\Qt\6.12.1\msvc2022_64\include\QtWebEngineWidgets\6.140.0\QtWebEngineWidgets\private\qwebengineview_p.h`（`QtWebEngineCore::WebEngineQuickWidget` 委托结构）
- `E:\Qt\6.12.1\msvc2022_64\include\QtQuickWidgets\qquickwidget.h`（`QQuickWidget::grabFramebuffer()`、`QQuickWindow *quickWindow()`）
- `E:\Qt\6.12.1\msvc2022_64\include\QtQuick\qquickrendercontrol.h`（`QQuickRenderControl` 与 `QRhi` 离屏控制接口）
- `E:\Qt\6.12.1\msvc2022_64\bin\Qt6WebEngineCore.dll`（文件版本 `6.140.0.0`，内嵌 `Chrome/140.0.7339.264`，符号实证无 `enable-begin-frame-control` 与 `HeadlessExperimental.beginFrame`）

### 外部第一手规范与官方源码
- Chromium 源码：`media/filters/ffmpeg_demuxer.cc`、`media/filters/decoder_stream.cc`、`media/gpu/windows/d3d11_video_decoder.cc`（`VP9PROFILE_PROFILE2` 10-bit 路径）、`components/viz/common/frame_sinks/begin_frame_source.cc`（`DelayBasedBeginFrameSource`）、`content/browser/gpu/gpu_process_host.cc`（`kDisableFrameRateLimit` → `kDisableGpuVsync`）、`cc/scheduler/scheduler_state_machine.cc`、`headless/lib/browser/protocol/headless_experimental_handler.cc`、`content/browser/devtools/protocol/page_handler.cc`
- W3C WebCodecs Specification（`https://www.w3.org/TR/webcodecs/`）与 VP9 WebCodecs Registration（`https://www.w3.org/TR/webcodecs-vp9-codec-registration/`）
- Chrome DevTools Protocol 官方规范：`HeadlessExperimental.beginFrame`、`Page.captureScreenshot`（`https://chromedevtools.github.io/devtools-protocol/`）
- Qt 官方文档：`QTWEBENGINE_CHROMIUM_FLAGS`、`QQuickWidget::grabFramebuffer()`、`QQuickRenderControl`、`QWidget::grab()`（`https://doc.qt.io/qt-6/`）
- Microsoft Learn Win32 文档：`CreatePipe`（`nSize` 建议缓冲语义）与 Job Objects `JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE`（`https://learn.microsoft.com/en-us/windows/win32/`）
- FFmpeg 官方编解码与滤镜文档：`libx264`、`h264_nvenc`、`swscale`（`https://ffmpeg.org/ffmpeg-codecs.html`）
- Remotion 官方架构文档：Concurrency 分段并行与 `<OffthreadVideo>` / WebCodecs（`https://www.remotion.dev/docs/`）
