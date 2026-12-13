---
name: muse-wallpaper
description: 实现已确认的 muse 壁纸设计，在已有循环视频或场景底片上做频谱、歌词、星空/粒子与调速等实时叠加层补充设计，或按给定规格修改音频可视化壁纸。交付可分享的 Wallpaper Package，声明 Hub 参数并验证频谱与宿主表现。
---

# 制作 muse 壁纸

新创作或改版先用 [muse-design](../muse-design/SKILL.md) 与用户定方案；回到制作时沿用已确认的取舍，不重新访谈。若需要从零生成底图、做视频闭环/超分或局部动景裁切，先使用 [muse-wallpaper-loop](../muse-wallpaper-loop/SKILL.md) 产出循环素材再接手打包；**已有成品循环视频、只需做实时叠加层补充设计时，直接从本流程执行，不重跑视频生成**。

需要在运行中的 muse 安装、应用或调试时，使用同发行包的 [muse-control](../muse-control/SKILL.md)，通过内置 MCP 操作并验证；无需重新编译或重启宿主。没有可调用宿主时继续离线包创作，并明确未验证 Host。

1. **梳理分层与映射**：从设计简报或视频画面契约提取构图、留白坐标、主光色系与运动规律，确定视觉元素与频谱、重音、节拍的映射、静音/暂停空态及 Hub 参数。**凡基于循环视频或场景底片叠加频谱、歌词、题签、星空/粒子或调速控制，先阅读并执行[循环视频叠加层补充设计手册](references/video-overlay-design.md)。**
2. **搭建 Package 与参数树**：阅读仓库根目录的 [Wallpaper Package v1](../../../wallpapers/README.md)，从 [参考包](../../../wallpapers/spectrum-bars/) 复制骨架到独立目录。分配唯一 `id`，在 `wallpaper.json` 声明入口、默认值和可调范围，资源使用包内相对路径。声明或修改参数时，执行[参数布局原则](../../../docs/agents/parameter-layout.md)，用 `parent` / `visibleWhen` 将条件参数嵌套在控制项下，并用 `apps/muse/hub/settings-tree.js` 校验依赖树。
3. **实现渲染与宿主帧时钟（硬性约束）**：用 HTML/CSS 实现布局，Canvas 2D 适合柱线、星空与粒子消散效果，WebGL2 适合 Shader 和多层 GPU 效果。必须先注册 `window.muse`（兼容 `window.chrome?.webview`）`message` 监听，再发送 `{"type":"ready","version":1,"capabilities":{"frameClock":true,"parallelSlice":true}}`（若含从 `t = 0` 累积的无衰减路径积分状态，省略或设 `parallelSlice: false`）。严格遵守以下 **帧时钟（Frame Clock）** 契约（详见 [Wallpaper Package v1](../../../wallpapers/README.md#宿主帧时钟frame-clock)）：
   - **统一消费宿主时间基准**：全部视觉动态效果——包括频谱 **时间响应（Temporal Response）**、**峰值标记（Peak Marker）**、**氛围背景（Ambient Background）** 过渡、粒子与星空、**同步歌词（Synced Lyrics）** 时间推演与进场/消散——都必须严格由宿主 `frame` 消息提供的 `timestamp` 与 `delta`（单位秒，`mode: "realtime" | "offline"`）驱动，并正确处理尺寸与 DPR 变化。
   - **宿主模式禁用墙钟**：接入 Host Bridge 时，禁止用墙钟 `requestAnimationFrame` 主循环、`performance.now()` / `Date.now()`、`setInterval` / 超时 watchdog 以及依赖墙钟的 CSS `animation` / `transition` 驱动视觉动效；仅在无宿主 Bridge 的独立浏览器预览中回退至 `requestAnimationFrame` 驱动同一套内部 `step(timestamp, delta)` 逻辑。
   - **离线 `1-rAF` 提交与静默预热（`mode === "offline"`）**：必须忽略壁纸自身的 `frameRate` 节流，不得跳过任何离线帧。常规离线帧串行完成当帧异步资源/视频帧就绪与绘制后，等待**一次** `requestAnimationFrame` 即回复一一对应的 `{"type":"frameDone","version":1,"frameIndex":<n>}`（由宿主帧交换事件保障精准读回，不再盲等 `3-rAF`）。声明 `parallelSlice: true` 的壁纸在收到 `warmup: true` 预热帧时，照常消费真实音频与时间戳推进全部因果数学状态，但跳过视频解码、Canvas/WebGL 重绘与 `requestAnimationFrame`，直接回执 `frameDone`。
   - **循环视频离线流式解码**：含循环背景或局部动景 WebM 视频的壁纸，在 `mode === "offline"` 下必须暂停 `<video>` 自动播放（`video.pause()`），优先采用 **WebCodecs `VideoDecoder` 流式顺序解码**按宿主 `timestamp`（含倍速参数）取模定位、复用同一源帧并及时 `.close()` 旧 `VideoFrame` 防显存泄漏，避免长 GOP `<video>.currentTime` 触发 `O(N²)` 逐帧回退解码；仅在 WebCodecs 不可用或非 WebM 容器时回退至 `<video>` `currentTime` + `seeked`（`readyState >= 2`）。
   - **实时空闲停绘提示**：实时模式下进入完全静止状态时，可发送 `{"type":"frameClock","version":1,"idle":true}` 暂停宿主时钟推送；页面内部产生异步重绘需求时发送 `idle: false`。
   - **无旧时钟兜底**：未在 `ready.capabilities.frameClock` 声明 `true` 的壁纸包将被 **离线渲染（Offline Rendering）** 直接拒绝，宿主不保留旧时钟兼容分支，也不劫持浏览器全局时间 API。
4. **预览与实机验收**：优先提供可双击的浏览器预览，使用合成频谱与示例媒体（支持 `?silent=1&empty=1` 及查询参数覆盖）；依赖 HTTP origin 时补充静态服务步骤。逐项核对静音、暂停、无歌词、音频变化、每项设置、宽窄/竖屏裁切、高分屏 **1:1 局部特写**及断网资源加载。若可调用 muse Host，再在真实宿主中验证加载、`frameClock` 握手与回卷、参数持久化及关闭 Hub 后壁纸继续运行；需要验收离线出片效果时配合 [muse-render](../muse-render/SKILL.md) 核查。
5. **封面与洁净交付**：从代表性预览截取封面保存到包内（约 `640 × 360`、≤ `256 KiB`），并通过 Manifest 的 `thumbnail` 声明。交付能整体复制的目录、预览方式、外部素材来源/许可说明与实际验证范围（明确区分浏览器预览、窗口预览与真实桌面挂载）。
