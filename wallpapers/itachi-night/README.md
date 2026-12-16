# itachi (`io.muse.itachi-night`)

暗黑电影写实风格的宇智波鼬动态音频可视化壁纸包，内置 2.7K 双状态无缝衔接视频引擎（风动待机 `State A` 与万花筒写轮眼觉醒 `State B`）、左侧电影海报级纯黑留白排版（刻本宋体字族与体积光影灰鸦羽切词动效），以及 WebGL2 HDR 人物海报级光学频谱管线。

## 视觉与状态设计

- **State A（常态风动闭环）**：`assets/state-a-loop.webm`（`2688×1512`、24 fps、114 帧 / 4.75s、无音轨 VP9），经光流相位闭环与 `1344×756 → Kandinsky 6.0 VSR 2.0 2x（2688×1512）` 无降采样超分，呈现持续夜风吹拂逆光刘海与细腻呼吸感。
- **State B（万花筒写轮眼觉醒）**：`assets/state-b-awakening.webm`（`2688×1512`、24 fps、243 帧 / 10.13s、无音轨 VP9），首尾与 `State A` 锚定对齐并经桥接垫帧超分与边缘门控反卷积精修；演出流程为低头闭眼 → 抬头睁眼同步展开万花筒旋转并平滑刹停 → 忧郁凝视 → 闭眼回归 `State A`。
- **WebGL2 HDR 人物海报级频谱（`spectrum-webgl.js`）**：内置 `RGBA16F` + Dual-Kawase 线性光晕 + ACES Tone Mapping 渲染管线，提供三套无硬框海报级 Shader 形态与轻量 2D 回退，全部保持 256 频段高密度精度与默认居中对称：
  - `mist-veil`（默认）：**磨砂水墨（月夜柔焦）**——无硬边纵向拉丝磨砂光雾柱、悬浮月光星点、湿润黑水倒影与细腻冷银水波焦散。
  - `silver-filament`：**银盐光柱（海报极细）**——无边框实心高密度银盐光丝与柔光柱顶。
  - `obsidian-blade`：**哑光黑曜（暗调薄片）**——无白框拉丝深黑薄片，顺人物同方向冷月光单侧微反光。
  - `hairline`：**极简细线（2D 轻量）**——不依赖 WebGL2 的轻量 Canvas 2D 回退形态。
- **刻本排版、硬派电影海报待机时钟与鸦羽切词**：曲目与歌词使用系统刻本宋体字族（`Noto Serif SC` / `Source Han Serif SC` / `Songti SC`），搭配左脊暗红菱形印记与 1/3 精致比例的体积光影灰鸦羽飘散切词特效；未播放歌曲时在左下黑夜留白平滑切换为随包 `Bebas Neue`（SIL OFL，13 KB，系统回退 `Bahnschrift Condensed`）窄高冷钢拉丝质感大号时间与电影片头式日期（默认开启，可关闭）。
- **宿主帧时钟（Frame Clock）**：声明 `capabilities: { frameClock: true, parallelSlice: true }`，在线与离线渲染模式统一由宿主 `frame` 时钟确定性驱动，离线模式通过 WebCodecs `VideoDecoder`（`offline-video.js`）顺序解码双状态视频。

## 本地预览

包内已内置合成频谱与示例歌词，通过任意静态文件服务即可在浏览器预览：

```powershell
python -m http.server 8766 --bind 127.0.0.1 --directory wallpapers/itachi-night
```

常用预览参数：

- 默认播放态（磨砂水墨）：`http://127.0.0.1:8766/index.html`（按 `B` 键可预约在当前风动循环末尾无缝切入 State B 万花筒觉醒）
- 切换频谱形态：`?spectrumStyle=silver-filament` / `?spectrumStyle=obsidian-blade` / `?spectrumStyle=hairline`
- 纯净静音空态：`http://127.0.0.1:8766/index.html?silent=1&empty=1`
- 静音极简时钟态：`http://127.0.0.1:8766/index.html?silent=1&empty=1&showIdleClock=1`

## Hub 参数结构

- **场景与动作**：动态画面（画面倍速、万花筒觉醒模式 → 觉醒间隔 / 切歌与高潮触发觉醒）、画面亮度、暗夜微尘（微尘密度）
- **频谱**：显示频谱（频谱形态 → 频带密度 / 低频居中左右镜像 / 水面焦散与微光浮粒、配色气质 → 自定义强调色、频谱灵敏度、微光强度、回落平滑）
- **歌词与曲目**：同步歌词（鸦羽消散切词特效、歌词字体 [自动识别全部系统字体]、歌词字号比例、歌词提前量）、极简曲目标签、未播放歌曲时显示时间日期（时间日期字体 [自动识别全部系统字体]）
- **音频 / 渲染性能 / 高级**：频谱源与分轨性能、帧率上限、暗夜暗角与 Engine 原生分析参数
