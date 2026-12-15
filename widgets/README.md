# Widget Package v1

桌面挂件是独立于 Hub 的可拖拽悬浮窗口。Hub 首页的「挂件」Tab 展示已安装的包，点击卡片可调整设置、启用或关闭挂件。顶部「当前挂件」也可直接进入设置。每个包启用一个实例，最多同时启用四个。muse 按包 ID 保存屏幕位置和设置，挂件关闭后再次启用时会回到记住的位置。

双击任意挂件，Host 会显示置顶、设置和关闭按钮，并叠加浅色半透明背景与边框，进入编辑态。拖动四边或角落可调整尺寸，松开后保存当前布局尺寸；再次双击收起并恢复透明展示。设置按钮打开该挂件在 Hub 中的参数页。挂件默认置顶，muse 按包保存置顶状态。这些操作由 Host 提供，每个 Widget Package 自动获得。

## 制作与预览

复制 [流光频谱](spectrum/) 目录，设置独立 `id`。双击 `index.html` 可看合成频谱预览。将完整目录复制到 `%LOCALAPPDATA%/muse/widgets/`，重启 muse 后在 Hub 的「挂件」Tab 选择。

用 Agent 创作时，在 muse 项目中指定 [muse-widget skill](../.agents/skills/muse-widget/SKILL.md)，说明想要的挂件效果和可调参数。

`widget.json` 使用 UTF-8。`schemaVersion` 和 `bridgeVersion` 均为整数 `1`，`id` 采用小写反向域名，`name` 是显示名，`entry` 是包内相对 HTML 路径。`size.width` 为 180–640 的整数，`size.height` 为 64–600 的整数，按 96 DPI 下的逻辑像素声明。可选 `version`、`author`、`description` 与 Wallpaper Package 一致。

用 `thumbnail` 声明包内 PNG、JPEG 或 WebP 缩略图，建议用 640 × 360、至多 256 KiB 的预览截图。Hub 在「挂件」Tab 和顶部当前挂件区显示同一张图。省略或读图失败时使用默认封面。

在可拖拽的区域使用 CSS `app-region: drag`。窗口层级和位置由 Host 管理。页面与资源放在包内，使用本地 HTML、CSS、JavaScript。

可选 `settings` 数组采用 [Wallpaper Package 的参数声明](../wallpapers/README.md#manifest)，由 Hub 生成控件。条件参数可通过 `parent` 明确归属于控制项，遵循[参数布局原则](../docs/agents/parameter-layout.md)。「恢复默认」按 Manifest 还原参数。挂件关闭期间也可编辑设置，再次启用时应用最近保存的值。

Host 识别数值设置 `windowWidth` 和 `windowHeight`。声明后可以修改原生窗口尺寸，范围与 `size` 一致。

需要按布局分别记住尺寸的包可声明可选 `sizeProfiles`：`selector` 引用一个 select 设置，`profiles` 按该设置的每个选项指定宽高参数 key。例如 `{"selector":"spectrumLayout","profiles":{"linear":{"width":"windowWidth","height":"windowHeight"},"radial":{"width":"ringWindowWidth","height":"ringWindowHeight"}}}`。每个尺寸字段必须引用已声明的 number 设置，其范围符合窗口宽高约束，所有 selector 选项都必须有完整映射。Host 在布局或尺寸参数变化时调整真实 Qt 窗口，允许部分位于屏幕外，并按下文的离屏阈值恢复位置；其他参数不会触发内容尺寸变化。不声明该字段时保持原有宽高规则。

内置 3 个标准挂件包：
- **[流光频谱](spectrum/README.md)**（`io.muse.spectrum`）：纯透明桌面频谱挂件（`media: false`），支持经典 GPU 频谱（横向/环形、柱/线/面积/点、单双向生长）以及极光细柱与星芒、极光丝带、北斗星座、日华薄纱、棱镜光瀑、磨砂水墨、银盐光柱共 8 种视觉样式。
- **桌面时钟**（`widgets/clock`，`io.muse.clock`）：透明悬浮时间与日期挂件，支持晴空极简、电影海报金属与磨砂玻璃徽章三种风格及随音乐光晕呼吸。
- **正在播放**（`widgets/media`，`io.muse.media`）：SMTC 曲目信息与逐行同步歌词挂件（`media: true`），支持通透悬浮、磨砂唱片卡片与纯歌词飘带，内置星尘/逆光/残烬切句动效。

## Web Bridge

注册 `window.muse` 的 `message` 监听后发送 `{"type": "ready", "version": 1, "capabilities": {"frameClock": true, "parallelSlice": true}}`，显式声明支持宿主 **帧时钟（Frame Clock）**（以及可选的多 Worker 切片并行能力 `parallelSlice`）。Host 使用同一个 C++ Engine 为挂件和壁纸提供音频数据与统一帧时钟，媒体数据按需求提供。未声明 `capabilities.frameClock: true` 的挂件包在 **离线渲染（Offline Rendering）** 中会被直接拒绝。

Manifest 可声明 `media: false`，表示纯音频可视化内容不消费媒体/歌词，此时不计入媒体订阅需求，也不接收媒体消息。省略时保持旧包的媒体行为。该字段必须是 boolean；不会影响壁纸或其他包自己的媒体订阅。

- `frame` v1 继承 [Wallpaper 宿主帧时钟](../wallpapers/README.md#宿主帧时钟frame-clock) 契约：包含 `mode`（`"realtime"` 或 `"offline"`）、单调递增时间戳 `timestamp`（秒）与帧间隔 `delta`（秒）；离线模式额外携带 `frameIndex`，采用 **`1-rAF` 配合宿主帧交换事件的确定性同步契约**——挂件完成当帧全部绘制（WebGL 建议 `gl.flush()`）后等待一次 `requestAnimationFrame` 并回复 `{"type": "frameDone", "version": 1, "frameIndex": <n>}`。
- **切片并行与静默预热（可选）**：当挂件视觉状态仅依赖当前时间戳或可在 `1–2 s` 内收敛的因果滤波（无从 `t = 0` 持续累积的无衰减状态）时，可声明 `ready.capabilities.parallelSlice: true`（默认 `false`）。收到离线预热帧（`mode === "offline" && warmup === true`）时，仅用当帧音频、`mediaPosition`、`timestamp` 与 `delta` 推进因果状态数学，跳过 Canvas/WebGL 重绘与 `requestAnimationFrame`，直接回复 `{"type": "frameDone", "version": 1, "frameIndex": <n>}`；进入正式输出帧后再完整绘制。
- 宿主模式下，挂件的频谱 **时间响应（Temporal Response）**、**峰值标记（Peak Marker）**、同步歌词推演与过渡动效必须严格消费宿主 `timestamp` 与 `delta`，不得使用墙钟 `requestAnimationFrame` 循环、`performance.now()`、`Date.now()`、超时 watchdog 或墙钟 CSS `animation` / `transition`。仅在无宿主 Bridge 的独立浏览器预览中回退到 `requestAnimationFrame` 驱动同一套内部 `step(timestamp, delta)` 逻辑。
- 离线模式下目标视频帧率覆盖挂件自身的 `frameRate` 节流，挂件不得跳过任何离线帧。实时模式下挂件可在静音且画面完全静止时发送 `{"type": "frameClock", "version": 1, "idle": true}` 让 Host 暂停推送帧时钟，并在异步重绘需求产生时发送 `idle: false`；音频恢复、设置/主题/视口变化或尺寸调整时 Host 会自动唤醒。
- `audio` v1 的 `bands`、`streamId` 和 `source` 继承 [Wallpaper Web Bridge](../wallpapers/README.md) 契约，随当前频谱源更新。
- `settings` v1 在就绪、编辑或恢复默认后提供完整 `values`。
- `media` v1 提供 `title`、`artist`、`album` 和封面 `cover`。封面可用时为 `data:` URL。
- 消费媒体且声明并启用布尔设置 `showLyrics` 后，Host 为挂件提供 LRC `lyrics`、查询完成状态 `lyricsResolved` 和 `mediaPosition` v1。歌词与壁纸共享已有查询，按 Media Playback Position 与宿主帧时钟推演选取当前行；纯频谱示例不请求这些内容。
- `theme` 的 `light` 布尔值与 Hub 主题同步。

## 可选渲染扩展（Bridge v1）

新 Host 向就绪挂件发送 `{type:"viewport",version:1,renderPadding:0}`，并在窗口几何或扩展变化时重发。挂件可发送 `{type:"renderPadding",version:1,padding:55}`，请求四周等量的透明渲染扩展（logical px）。Host 只接受有限数值 0–256，小数向上取整，通过 `viewport.renderPadding` 回执实际值。允许透明扩展超出屏幕，不再为贴合工作区而压缩外扩。包必须使用回执中的实际值，不能假定请求总会完整满足。

宽高设置、`sizeProfiles`、拖拽缩放及 `windows` 中保存的位置与尺寸仍表示内容区；原生窗口为内容区加四周扩展。频谱不因扩展重新缩放，编辑框和工具栏围绕内容区，不覆盖光晕。旧包不发请求时扩展为 0，旧 Host 忽略未知消息时包保留旧尺寸作为兼容回退；不要在每帧根据瞬时音频重复改变窗口。

## 离屏位置恢复

挂件可以部分位于屏幕外。只有逻辑内容区面积严格超过 90% 位于全部已连接显示器之外时，Host 才自动将其恢复到重叠最多或最近屏幕的工作区；恰好 90% 越界不触发。可见面积按显示器几何并集计算，支持负坐标与跨屏，不重复计算镜像/重叠屏幕。透明辉光扩展不参与阈值判断，任务栏占用的工作区差异也不等于屏幕外。恢复只调整位置，不缩小内容尺寸；当屏幕小于内容区时保留部分越界。启动恢复、参数修改、辉光扩展和周期检查使用同一规则。
