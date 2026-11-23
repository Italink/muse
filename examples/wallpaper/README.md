# muse Wallpaper

单页 WebGL2 壁纸，保留 Zippy Zaps 的18轮 domain warp、细流光、镜头摇摆与真实前帧拖尾。系统输出由 C++ `AudioSession` 采集，经 `StemAnalyzer` 实时分离后驱动网页；音频只在本机处理。

## 运行

已有本地桥、模型和 runtime 时，双击 [StartWallpaper.cmd](StartWallpaper.cmd) 即可启动服务并打开浏览器。保持启动窗口打开，按 `Ctrl+C` 停止服务。

需要 Windows、MSVC、CMake、Ninja、Qt 6 Core / Gui / Network，以及现有 SCNet FP16 model bundle 和 ONNX Runtime / DirectML。脚本从 `QTDIR` 或已有 MSVC 构建缓存读取 Qt、模型和 runtime 路径：

```powershell
./examples/wallpaper/build-native.ps1
node examples/wallpaper/server.mjs
```

打开 <http://127.0.0.1:8765/wallpaper/>，在外部播放器中播放音乐。页面自动采集系统默认输出，无需选择音源或浏览器共享屏幕；连接断开后自动重连。界面仅保留顶部居中的专辑封面、曲名/歌手、下方歌词、右侧效果设置和底部人声频谱。

构建也可显式传入 `-QtRoot`、`-ModelBundle` 和 `-RuntimeDirectory`。本地桥产物为 `build/wallpaper/SpectrumWebBridge.exe`；脚本将 LowLatency 对应的 `scnet-0.4875-fp16.onnx`、external weights、模型许可/来源记录与 runtime 一起部署到旁边的 `stems/`。服务可通过 `SPECTRUM_NATIVE_BRIDGE` 指定其他 bridge 路径。

本模式使用 `StemPerformance::LowLatency` 和 DirectML，不复制 SDK 内部性能参数。模型历史长度不等于固定等待延迟。页面显示加载、预热、等待输入、运行与失败状态；模型或分析未 ready 时，频谱与声部发光保持空白，不使用混音冒充分离结果。

## 声部与画面

| 数据源 | 默认目标 | 驱动内容 |
| --- | --- | --- |
| Drums | A 组电弧 | 该组流光、独立移动、音头/重音放电 |
| Bass | B 组电弧 | 该组流光、独立移动、音头/重音放电 |
| Other | C 组电弧 | 该组流光、独立移动、音头/重音放电 |
| Vocals | 底部256柱频谱 | 直接显示 C++ 返回的 heights |

这里的三个 BGM 输入是三个估计声部，未再将混音切为低、中、高频。`Other` 表示其他乐器，不等于完整伴奏；完整 `Accompaniment` 为 Drums + Bass + Other。

背景主时钟、镜头和整体明暗只读取 BGM。鼓的瞬态推动主流动，其他伴奏声部也保留自身的动态作用；人声不会加入背景驱动。每组电弧仍使用本声部的完整谱形分配局部放电，声部内部不同频率的表现可以不同。

18层电弧按 A/B/C 交错分配，每组6层，避免把某组集中在原场贡献很弱的末尾层。A/B/C 可改绑任一 BGM 声部或停止驱动，也可单独观察；底部始终是 Vocals，不随背景的观察组切换。声部分离可能存在其他乐器或人声残留，不等同于原始录音工程中的独立音轨。

人声由 C++ 原生分析输出256个频带，频谱显示区域最大高度为原来的2倍。频谱不增加网页端时间平滑；输入过期后只衰减显示。背景保留连续相位、静音后平滑停止、重音快速提亮和间隙变暗；明暗包络在前帧历史合成后施加，拖尾不会盖住节奏起伏。镜头摇摆、拖尾长度、节奏明暗、响应强度、速度和画质均可调整。关闭节奏响应可对照原 Shader 的匀速动画。

当前页面仅支持 C++ 实时系统输出，不显示文件、共享、示例、播放、音量、进度和设备操作。右上角按钮可隐藏或显示效果面板，Esc 可隐藏；选择保存在 `localStorage`。手机默认隐藏设置。

## 当前播放

复用 算法控制台 的 `MediaSessionSource` 和 `LyricsClient`，显示 GSMTC 提供的当前曲目、歌手、专辑封面、播放位置和同步歌词。同步歌词不可用时展示已有的普通歌词；等待、缺失和查询过程不占用歌词区域。歌词匹配与来源说明见 [当前播放与歌词](../../docs/design/now-playing.md)。页面不控制外部播放器，关闭页面会释放原生采集进程。

## 数据链路

`AudioSession.pcmReader()` → `StemAnalyzer` → 四个 `AnalysisReader` → NDJSON → 本机 Node SSE → 网页。仅创建一个 PCM reader，不在网页重复分析系统输出。

Vocals 订阅 `Spectrum | Level`；三路 BGM 订阅 `Spectrum | Level | Onset | Accent`，Drums 额外订阅 `Beat`。四路都不订阅按低/中/高划分的 `Energy`。Native frame schemaVersion 为2，携带 `stems.drums/bass/other/vocals`、各自 `features`、`epoch`、`streamId`、时钟，以及整体 `separation` 状态和 provider。

网页核对 feature readiness 与源 stream；只有音源 stream 改变时重置全局画面和拖尾；同一音源内 generation、epoch 或 readiness 改变时，只清理对应声部的分析和放电数据，连续保留相位与亮度包络，让前帧拖尾自然消退。恢复后的首帧用于建立音头/重音计数基线，不将已有累计计数重放为新事件。重复的状态心跳不刷新分析数据的有效期，过期的声部不会持续驱动画面。Shader 的64×3 `R32F` texture 每行对应一个背景电弧组，仅存放该组绑定 BGM 的放电能量；Vocals 不进入这个 texture。`uArcPhase` 控制三组独立相位，`uHistory` 保留前帧位置，copy pass 的 `uExposure` 控制节奏明暗；全屏曝光采用40ms attack 和每秒最多4单位的变化限制，避免内部重置或瞬态把画面一帧推亮。局部流光仍响应真实音头。

接口为 `/native/status`、`/native/devices`、`/native/stream` 和 `/native/control`；限本机 Host/同源 Origin，关闭 SSE 会终止对应采集进程。当前视觉脉冲根据分析累计计数变化触发，未逐条按原始 Rhythm Event 时刻回放；未测量输入到显示的完整延迟。

## 验证

```powershell
node examples/wallpaper/verify.mjs
```

`verify-stems` 检查四声部路由、人声与背景隔离、BGM 强弱、预热/失败、源变化、epoch 与过期输入。`verify-bindings` 使用真实 WebGL2 像素检查三组独立纹理、运动隔离及 UI 改绑；fixture 用于验证路由，不用于宣称分离音质。`verify-motion` 检查原场运动、镜头、前帧拖尾和节奏明暗。

`verify-native` 需要已构建 bridge 和可用输出设备，使用真实 C++ 采集及 SCNet / DirectML，检查四声部、无 WASM 二次分析、默认自动连接、断线自动重连、页面关闭释放进程、居中封面、底部仅频谱、设置隐藏/记忆、媒体/封面/歌词、文本转义及390px布局。测试会创建零音量 AudioContext，使没有外部声音时仍存在输出流；不改变系统音量或播放器状态。

2026-11-23：上述检查通过，真实链路输出44.1kHz分离分析；QQ音乐曲名、封面及同步歌词继续可用。截图和结果保存到 ignored 的 `build/web-visualizer-check/`。`verify` 顺序运行全部七项检查；`verify-stability` 覆盖连续音源的反复分析 epoch 重置、readiness 抖动、累计重音基线和全屏亮度逐帧连续性，也支持传入实际 Native frame trace JSON 重放；`verify-flow` 检查 BGM 驱动的时钟强弱与静音收敛，`verify-rhythm` 检查实际 GPU 输出中的音头提亮与拖尾消退。

## 来源

原作：[Zippy Zaps / SnoopethDuckDuck](https://www.shadertoy.com/view/XXyGzh)。实现参考明确署名的 [MisterRooster OpenGL 移植，固定 commit ec016050](https://github.com/MisterRooster/ogl-gui-starter/blob/ec0160506ce5330dc2a9f106f6a55648dd696ed3/src/shaders/lightningStorm.frag)，保留作者与来源声明。新增音频映射、帧间拖尾、镜头摇摆和声部独立相位不归为原作算法。未宣称与原网页逐像素对照。模型、runtime 与其他依赖沿用 [第三方说明](../../docs/THIRD_PARTY_NOTICES.md)。

2026-11-23 闪烁修复：实际采集 trace 重放发现，同一音源的内部分析重置会触发全局 reset，造成单帧曝光从1.25跌至0.28；计数重放与8ms提亮放大了闪烁。修复后，同一段527帧 trace 的全局 reset 从305次降到首次连接的1次，内部重置不再造成曝光硬清零，60Hz逐帧曝光最大变化由约0.97降到约0.067。256柱和3倍显示高度保持原样。该 trace 包含诊断采集产生的额外原生进程负载，不将其中的重置频率当成单实例的性能测量。

频谱高度调整：按当前要求，最大显示高度由原来的3倍降为2倍，256柱及闪烁修复保持不变。
