# muse Windows 应用

此目录提供 `muse.exe`，包含 Win32 托盘、WebView2 Hub、桌面壁纸和实时音频 Bridge。

## 构建与运行

在 Visual Studio Developer PowerShell x64 中运行，PATH 需包含 CMake 和 Ninja。构建脚本获取固定版本的 WebView2 SDK 和 nlohmann/json 头文件。运行端需要 Windows WebView2 Evergreen Runtime。

```powershell
.\tools\build-muse.ps1
& .\build\muse-app\apps\muse\Release\muse.exe
```

运行时保留 EXE 旁的 `hub/` 和 `wallpapers/`。系统需有 WebView2 Evergreen Runtime 和 Microsoft Visual C++ x64 Redistributable。内置 Spectrum Bars 的设置按音频、频谱、配色和布局分组，支持四种绘制类型和六种频谱源。设置保存在 `%LOCALAPPDATA%/muse/settings.json`。

点击 Hub 标题栏的齿轮，或在托盘菜单选择「muse 设置」，可以打开应用设置。在「音频采集」中，默认使用 Windows 默认输出设备。选择「混合采集（输出 + 输入）」可同时采集 Windows 默认输出和默认输入，供壁纸与挂件使用。采集模式会在重启后恢复。设备不可用时，设置页显示采集错误，Engine 会自动重连。

Host 的 `StateStore` 在内存中维护设置和窗口状态，保存时在同一目录原子替换 `settings.json`。Hub 在重新打开时恢复位置、大小与最大化状态。挂件在拖动结束或关闭时按包 ID 记住坐标，重新启用时恢复到该位置。

同时保留 `widgets/` 以加载内置「正在播放」挂件。在 Hub 首页的「浏览」切换到「挂件」，点击卡片进入设置，启用后拖动悬浮卡片可调整位置。双击任意挂件可打开边缘工具栏，切换置顶、打开该挂件的设置或关闭挂件。最多同时启用四个，启动时恢复启用状态、位置和置顶状态。创作说明见 [Widget Package](../../widgets/README.md)。

使用 `./tools/build-muse.ps1 -StemBundle <模型包路径>` 构建可分轨版本。模型包需要带 `manifest.json`、模型文件和 `runtime/`，构建后与 EXE 同目录。默认混音无需加载模型，选择人声、鼓、贝斯、其他乐器或伴奏后才启动 Stems。分轨默认低延迟，可切换平衡和质量。没有模型的普通构建仍可使用混音。

三个预设分别需要 `scnet-0.4875-fp16.onnx`、`scnet-0.975-fp16.onnx`、`scnet-1.95-fp16.onnx`，共用 `scnet-fp16.weights.bin`。构建与打包在开始前统一校验这些文件；仅含 0.5 s 图的旧精简包不能用于三档构建。运行时缺少所选图或权重会显示具体文件名，其他分离错误保留 Native 原因。

「正在播放」优先显示 Windows 中实际播放且带曲名的 Media Session。Spectrum Bars 将曲目信息和歌词显示在壁纸频谱上方。同步歌词随播放器的播放位置更新，启用后由宿主用曲名和歌手作为关键词查询 LRCLIB、QQ 音乐和网易云音乐。候选曲名需命中至少一个曲名关键词，按曲长误差从小到大选择，接受 4 秒以内的误差。时长差相同或播放器暂未给出曲长时使用搜索顺序，曲长补齐后重新匹配。壁纸仅在当前时点有同步歌词时显示歌词行，查询状态放在设置页。曲目信息、封面和歌词可在壁纸设置中单独开关。设置按可折叠分类显示，选用声部时显示分轨性能。「恢复默认」还原当前壁纸的 Manifest 默认值。

标题栏的太阳／月亮图标和 Hub 中的 Alt+T 快捷键可切换浅色、深色主题。主题和壁纸设置分别保存，标题栏与托盘菜单跟随 Hub 主题。

## 打包 Windows 预览版

在 Git 工作区和相同的 x64 构建环境下运行下面的命令。脚本复制产品构建源码，在临时目录构建，再将 ZIP 和 SHA256 写入 `build/dist/`。

```powershell
.\tools\package-muse.ps1
```

如需分轨版，可传 `-StemBundle <SCNet 模型包路径>`。该目录需包含三个性能档模型及其权重、模型许可、ONNX Runtime、DirectML 和 Runtime 许可。默认打包混音版。

接收者按 [预览版使用说明](../../docs/muse-preview-readme.md) 安装所需 Runtime 并解压使用。ZIP 内含对应构建源码、版本记录、第三方许可、Wallpaper Package 规范和作者 skill。

## 应用结构

- **App** 使用 Win32 消息循环管理窗口、系统托盘和单实例生命周期。首次启动显示 Hub 与系统托盘，再次启动唤回 Hub。关闭 Hub 只隐藏窗口，从托盘选择“退出”才结束进程并释放采集与壁纸资源。
- **Hub** 在原生 Win32 窗口内嵌 WebView2，使用随应用分发的本地 HTML、CSS 和 JS。应用设置页管理全局采集模式。壁纸和挂件设置页按当前包的 Manifest 渲染控件，宿主校验并实时推送设置，按包 ID 持久化。窗口隐藏时保留当前页面和选项。
- **网页浏览** 后续可在 Hub 加在线目录。外部网页使用独立的 WebView2 浏览上下文或系统浏览器。切换和设置 Bridge 仅接受产品自带的 Hub 页面。 [WebView2 安全指南](https://learn.microsoft.com/microsoft-edge/webview2/concepts/security)
- **壁纸库** 首页在排序和搜索上方单独显示当前壁纸。浏览列表按名称排列全部壁纸，可按名称或 ID 搜索。点击顶部当前缩略图或浏览列表里的「使用中」卡片进入设置。点击其他缩略图打开详情，选择「应用壁纸」后切换桌面并返回首页。设置和详情左上角均可返回。Hub 各页使用同一套窗口内边距，宽窗口中的设置按分组排成两列。
- **Wallpaper Host** 运行于主显示器，管理 WebView2 Controller、Explorer 桌面挂载和版本化 Bridge。找不到桌面层或桌面 Controller 创建失败时转为普通窗口预览。每个包使用独立的虚拟 HTTPS origin 访问本地资源。Host 拦截外部导航、外部资源请求、新窗口、下载及权限申请。包入口通过 Bridge 接收设置、分析帧和已启用的媒体数据。 [WebView2 安全指南](https://learn.microsoft.com/microsoft-edge/webview2/concepts/security)
- **Audio Adapter** 从 `AudioSession` 或按需启动的 `muse::Stems` 消费 Analysis Frame，将当前频谱源的频谱和节奏映射到 Bridge。采集和分析按音频时钟推进，渲染消费最新快照。

### Engine 默认配置

宿主与算法控制台统一使用 SDK 的 [AnalysisConfig 默认值](../../include/spectrum/Analysis.h)。

| 参数 | 默认值 |
| --- | --- |
| 音源 | Windows 默认输出设备的系统混音，采样率与声道数取自 WASAPI mix format |
| 频带布局 | 256 个对数频带，40–12,000 Hz，上限受 Nyquist 约束 |
| 输入电平适应 | `adapt = true`，`gainDb = 0` |
| 变窗带宽偏移 | `bandwidthOffset = 1` |
| 显示曲线 | `peakWidth = 1.5`、`contrast = 1.2`、`valleyFloor = 0.02`、`toneWeight = 0.85` |
| 分析时序 | 2,048 样本 FFT，256 样本 hop，变窗最长 8,192 样本 |

壁纸设置的「响应强度」是渲染倍率。`Engine 分析` 分组的增益、电平适应、变窗响应、峰宽、幅度曲线、谷底阈值和原生谱体比例直接提交给 SDK，混音和分轨都使用这组设定。宿主的 Bridge 约每 16 ms 检查并发送新的分析快照。

桌面挂载首轮验收目标为 Windows 11 x64 主显示器。Explorer 桌面层丢失时，Host 查找新桌面层，必要时进入窗口预览。预览状态下每隔数秒尝试挂载，收到任务栏重建或系统唤醒消息时提前尝试。恢复沿用当前 Wallpaper Package 与有效设置。桌面图标交互、Win+D、真实 Explorer 重启、睡眠恢复和 DPI 变化见 [桌面挂载与恢复验收](https://github.com/Italink/muse/issues/13)。

早期 Release 样板在 Windows 11 25H2 x64 用 Spectrum Bars 的独立副本验证了切换、增益持久化和 WASAPI 频谱。当前预览版的验收记录见 [Windows 预览版规格与验收](https://github.com/Italink/muse/issues/15)。
