---
name: muse-widget
description: 实现已确认的 muse 桌面挂件设计，或按给定规格修改挂件。适用于可拖拽的悬浮播放器、歌词小窗或频谱卡片，交付带 Hub 参数、缩略图和本地预览的 Widget Package。
---

# 制作 muse 挂件

新创作或改版先用 [muse-design](../muse-design/SKILL.md) 与用户定方案；回到制作时沿用已确认的取舍，不重新访谈。

需要在运行中的 muse 安装、启用或调试时，使用同发行包的 [muse-control](../muse-control/SKILL.md)，通过内置 MCP 操作并验证；没有可调用宿主时继续离线包创作，明确未验证 Host。

1. 阅读 [Widget Package v1](../../../widgets/README.md)。从参考确定布局、音频响应、静音与交互状态。以 [纯频谱挂件示例](../../../widgets/now-playing/) 为底稿，按目标增加实际需要的元素。
2. 建立独立挂件目录，在 `widget.json` 声明唯一 `id`、入口、尺寸与 `settings`。声明或修改参数时，阅读并执行[参数布局原则](../../../docs/agents/parameter-layout.md)，用 `parent` / `visibleWhen` 将条件参数嵌套在控制项下。多布局尺寸联动按规范声明 `sizeProfiles`；纯频谱声明 `media: false`。沿用示例的生成 schema 时，修改 Manifest 后运行 `tools/sync-widget-schema.py`，确认离线默认值与 Host 一致。
3. **实现渲染与宿主帧时钟（硬性约束）**：在 CSS 用 `app-region: drag` 标记拖动区域，有按钮或输入框时在交互区域用 `app-region: no-drag`。挂件页面保持透明展示态（可按协议申请 `renderPadding` 透明辉光扩展），不自绘 **挂件编辑态（Widget Editing Mode）** 边框。Host 模式先注册 `window.muse`（兼容 `window.chrome?.webview`）监听，再发送 `{"type":"ready","version":1,"capabilities":{"frameClock":true,"parallelSlice":true}}`（若含从 `t = 0` 累积的无衰减路径积分状态，省略或设 `parallelSlice: false`）。频谱读取 `audio`，完整设置来自 `settings.values`。需要媒体时将 `media` 设为 `true` 或省略该字段；需要歌词时再声明 `showLyrics`，根据 `mediaPosition` 显示同步行，没有当前歌词行时收起歌词区域。必须严格遵守以下 **帧时钟（Frame Clock）** 契约（详见 [Widget Package v1](../../../widgets/README.md#web-bridge)）：
   - **统一消费宿主时间基准**：全部视觉动态效果——包括频谱 **时间响应（Temporal Response）**、**峰值标记（Peak Marker）**、**同步歌词（Synced Lyrics）** 时间推演及过渡动效——必须严格消费宿主 `frame` 消息提供的 `timestamp` 与 `delta`（单位秒，`mode: "realtime" | "offline"`）。
   - **宿主模式禁用墙钟**：接入 Host Bridge 时，禁止依赖墙钟 `requestAnimationFrame` 主循环、`performance.now()` / `Date.now()`、`setInterval` / 超时 watchdog 以及依赖墙钟的 CSS `animation` / `transition` 驱动视觉动效；仅在无宿主 Bridge 的独立浏览器预览中回退至 `requestAnimationFrame` 驱动同一套内部 `step(timestamp, delta)` 逻辑。
   - **离线 `1-rAF` 提交与静默预热（`mode === "offline"`）**：必须忽略挂件自身的 `frameRate` 节流，不得跳过任何离线帧。常规离线帧完成当帧绘制（WebGL 建议 `gl.flush()`）后等待**一次** `requestAnimationFrame` 即回复一一对应的 `{"type":"frameDone","version":1,"frameIndex":<n>}`（由宿主帧交换事件保障精准读回）。声明 `parallelSlice: true` 的挂件在收到 `warmup: true` 预热帧时，仅用当帧音频与时间戳推进因果状态数学，跳过 Canvas/WebGL 重绘与 `requestAnimationFrame`，直接回执 `frameDone`。若挂件含循环 WebM 视频，离线模式下优先使用 WebCodecs 流式顺序解码并回退 `<video>` 定位。
   - **实时空闲停绘提示**：实时模式下进入静音完全静止时，可发送 `{"type":"frameClock","version":1,"idle":true}` 暂停宿主时钟推送；页面产生异步重绘需求时发送 `idle: false`。
   - **无旧时钟兜底**：未在 `ready.capabilities.frameClock` 声明 `true` 的挂件包将被 **离线渲染（Offline Rendering）** 直接拒绝，宿主不保留旧时钟兼容分支，也不劫持浏览器全局时间 API。
4. **预览与缩略图**：让入口 HTML 能双击预览。浏览器预览使用回退 `requestAnimationFrame` 驱动合成频谱和样例曲目，Host 模式使用真实数据与宿主帧时钟。检查静音、缺少媒体数据、窗口尺寸变化及每项设置的效果。从预览截取 16:9 缩略图，保存到包内并在 Manifest 声明 `thumbnail`。
5. 交付可整体复制的目录，包括 Manifest、入口、用到的资源和缩略图。用户需要在 muse 中使用时，将整个目录放到 `%LOCALAPPDATA%/muse/widgets/`。muse 下次启动后可在 Hub 的「挂件」Tab 找到它。若本次在 Host 验证，检查缩略图、设置、拖动、启用和关闭，并在交付时说明实际覆盖的预览或 Host 场景。
