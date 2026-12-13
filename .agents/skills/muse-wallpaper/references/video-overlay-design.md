# 循环视频叠加层补充设计与工程避坑手册

当壁纸基于已有循环视频或场景底片（来自 `muse-wallpaper-loop` 或外部成片），需要在画面之上叠加频谱、同步歌词、曲目题签、程序化星空/粒子或调速控制时，按本手册完成补充设计与验收。先用 [muse-design](../../muse-design/SKILL.md) 敲定视觉主次与空态取舍，再按以下条目实现。

## 1. 源画幅坐标绑定与遮挡避让

- **复用源视频 `cover` 坐标系**：所有前景舞台（题签、歌词、频谱）与程序化氛围层（星空、微尘、前景粒子）按源视频归一化坐标 `(nx, ny)` 定位，通过与 `<video object-fit: cover>` 一致的 `scale / offsetX / offsetY` 投射到视口，确保 `16:9`、`16:10`、`21:9` 超宽屏下都不撞击主体或亮云。
- **窄屏与竖屏安全区**：宽高比小于约 `1.15`、侧边留白被裁切时，把前景整体平滑收束至顶部或底部暗空安全区，避免压脸或溢出视口。
- **晴空/前景遮挡曲线**：对首帧 `poster` 实测暗空与前景（人物发丝、亮云、栏杆）边界，写出平滑羽化的遮挡曲线，把程序化星星与粒子严格约束在清晰背景区域；在半透明极光与歌词文字区做局部透明度柔化，防抢字。

## 2. 排版层级、定锚与字体选择

- **固定槽位防跳动**：标题区与歌词区各自保留固定高度槽位，无歌词时仅置空透明，不使用 `display: none` 塌缩高度，也不对容器施加垂直位移动画；实测有词与无词切换时标题 `top` 偏移须为 `0 px`。
- **主次层级与呼吸间距**：歌名字号可大于歌词、歌手作为极轻副标收在歌名下方，标题块与歌词之间留出充裕垂直间距（防止歌词向上消散粒子撞上标题）。单行标题与单行歌词通过实测 `scrollWidth` 自适应微缩字号，保持居中单行不折行。
- **Windows 轻字重陷阱**：`Microsoft YaHei UI` 仅有 Regular (`400`) 与 Bold，排在字体栈首位会阻断系统细体回退。需要纤细星光字形时，优先使用 `"Noto Sans SC"` / `"Noto Serif SC"`（`font-weight: 200`）→ `"DengXian Light"` → `"Microsoft YaHei Light"`，并可在 Hub 暴露无衬线/宋体气质切换。

## 3. 视觉语汇统一与 1:1 质感复核

- **配色锚定原片主光源**：频谱与粒子默认从原片主光色系取色，保持场景色温统一；需要自由配色时提供独立预设或自定义色选项，默认不把高饱和专辑封面强行染进冷色调场景。
- **同源光学形态**：频谱本体、峰值标记（`Peak Marker`）与背景星辰共用同一光学语汇。细柱峰值用**极细渐变十字微芒 + 针尖亮核**，避免厚实心多边形叠加大半径 `canvas` blur 晕球在 4K 下糊成白团。
- **1:1 局部特写必检**：全屏缩图会掩盖粒子过大、相邻峰值粘连、笔画模糊和边沿双影；验收前必须截取目标高分屏（如 4K / 1.5× DPI）的 **1:1 局部特写**逐项核对。

## 4. 程序化氛围层与歌词粒子消散

- **节奏微闪的边界**：程序化星空/粒子在静音时保持平静自然微呼吸；播放音乐时结合 `beatPulse`、`onsetPulse` 与音频能量分批错落微闪（`Smooth Release`），避免全场齐闪像频闪灯。含人物眨眼或发丝飘动的视频默认保持纯手动调速，不用音频能量拉扯视频倍速。
- **逐像素风蚀消散（如《对马岛之魂》风感）**：
  - **精确 DOM 逐字测量**：旧句替换前用 `Range.getBoundingClientRect()` 逐字读取实际 DOM 渲染坐标与宽度，并按特效 `<canvas>` 实际 `getBoundingClientRect()` 的 `scaleX / scaleY` 映射后逐字绘制到离屏画布，彻底消除 Canvas `letterSpacing`、字体回退与高 DPI 分数像素缩放造成的宽度偏差。
  - **分层配额防右半段截断**：采样离屏画布关闭 `shadowBlur` 获取纯净笔画，将有机噪点风蚀波分为时间桶（如 64 桶），按各桶有效笔画像素占比**预先分层分配粒子配额**，确保从首字最左到末字最右 `0%–100%` 均匀剥离，避免全局粒子上限在半句处提前打满。
  - **边散边现与漂移方向**：粒子朝远离主体的暗空飘散并淡出；粒子运动与新句延迟约 `200–260 ms` 的凝结浮现必须统一消费宿主 **帧时钟（Frame Clock）** 的 `delta`（禁止用 `performance.now()`、`setTimeout` 或墙钟 CSS `animation` / `transition` 驱动），兼顾快歌卡拍与飘散余韵，并在 Hub 提供独立开关。

## 5. 视频层、媒体层解耦与帧时钟同步

- **首帧瞬切防双影**：同源 `poster` 仅用于视频就绪前兜底与关闭动态时的静帧；`<video>` 在 `loadeddata` 后立即切显，不做数百毫秒的墙钟 `opacity` 慢速淡入，避免视频已起播而透明度未满导致人物发丝双曝光重影，也避免违背宿主帧时钟约束。
- **实时与离线时钟严格解耦**：
  - 实时模式下，手动 `videoSpeed`（如 `0.25×–4.0×`）与 `videoMotion` 只作用于背景视频，绝不干扰同步歌词依赖的 **Media Playback Position**；`document.hidden` 或宿主暂停时立刻暂停视频，完全静止时发送 `{"type":"frameClock","version":1,"idle":true}` 暂停宿主时钟推送（仅无宿主 Bridge 的独立浏览器预览中停止回退 `rAF`）。
  - 离线模式（`mode === "offline"`）下必须暂停 `<video>` 自动播放（`video.pause()`、`video.loop = false`），优先使用 **WebCodecs `VideoDecoder` 流式顺序解码**（例如参考 `wallpapers/aurora-night/offline-video.js`）按宿主 `timestamp * videoSpeed` 对视频时长取模定位到目标源帧：同源帧复用执行 `0` 次解码，相邻帧 `O(1)` 顺序吐帧，切忌在 GOP 中途逐帧 `flush()`，并在窗口滑过与页面销毁时立即调用 `VideoFrame.close()` 防止显存泄漏（仅在非 WebM 或不支持 WebCodecs 时回退 `<video>.currentTime` + `seeked`）。常规离线帧完成绘制后等待**一次** `requestAnimationFrame` 即回执 `{"type":"frameDone","version":1,"frameIndex":<n>}`；所有前景动效（星空、频谱、歌词进场/淡出与粒子消散）均忽略壁纸自身 `frameRate` 节流并严格按宿主 `timestamp` / `delta` 推进。
  - **多 Worker 切片并行与静默预热**：若全部程序化氛围层与粒子相位的更新均仅依赖当前时间戳或可在 `1–2 s` 内收敛的因果状态（避免从 `t = 0` 持续累加的离散步进计数或路径积分），在就绪握手中声明 `capabilities: { frameClock: true, parallelSlice: true }`；收到 `warmup: true` 的离线帧时，仅推进音频频谱、星空节奏与歌词/粒子数学状态，跳过视频解码、Canvas 重绘与 `requestAnimationFrame` 并立即回执 `frameDone`。
- **静音、暂停与纯音乐空态**：静音且无播放、或播放器暂停（`playing: false` 且无声）时，前景按宿主帧时钟 `delta` 平滑淡出还原纯动态夜景并停止重绘 Canvas；有声但无歌词（纯音乐、前奏、未匹配 LRC）时保留频谱与轻题签、自动过滤 LRC 作词/作曲制作人署名行且不显示“暂无歌词”提示。

## 6. Hub 参数树与大体积视频包实机迭代

- **严格祖先链参数树**：遵循 [参数布局原则](../../../../docs/agents/parameter-layout.md)，将条件参数挂在直接控制项下（例如 `videoMotion → videoSpeed`、`showSpectrum → spectrumStyle → barCount`、`showStars → starDensity / starRhythm`、`showLyrics → lyricDissolve / lyricScale / lyricsOffsetMs`），并在提交前用 `apps/muse/hub/settings-tree.js` 校验无环、无远端依赖，实测收放父开关不丢子值。
- **大视频包实机热重载**：超过 MCP 单次安装限制（6 MiB）的壁纸包通过复制目录到 `%LOCALAPPDATA%/muse/wallpapers/` 安装。更新运行中壁纸的视频文件前，先经 MCP 临时切到其他壁纸释放 Qt WebEngine 文件句柄与 `MemoryHttpCache`，再覆盖资源、调用 `muse_reload_packages` 并切回目标壁纸验收。
