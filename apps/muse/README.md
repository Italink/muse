# muse Qt 应用

产品宿主使用 **Qt Framework 6.12.1**、Qt Widgets、Qt WebEngine 与 Qt WebChannel。Hub、壁纸与挂件保留 HTML/CSS/JS 内容；C++ Analysis Engine 和 Package v1 协议不变。任务为 [#19](https://github.com/Italink/muse/issues/19)，取舍见 [ADR 0006](../../docs/adr/0006-qt-desktop-host.md)。

## 构建

安装 Qt 6.12.1 MSVC 2022 x64 正式版，包含 Widgets、Network、WebChannel、Positioning、Declarative，以及 Qt WebEngine 6.140.0 Extension。不要使用本机 6.13 dev kit 或混用 Qt DLL。Extension 的具体仓库、构建编号和 ABI 注意事项见 [依赖记录](../../3rdparty/qt-release/README.md)。

在 Visual Studio Developer PowerShell x64 中运行，PATH 包含 CMake 和 Ninja：

```powershell
.\tools\build-muse.ps1 -QtRoot <Qt 6.12.1 MSVC x64 安装目录> -EnableTests
ctest --test-dir build/muse-qt --output-on-failure
& .\build\muse-qt\apps\muse\Release\muse.exe
```

也可先设置环境变量 `MUSE_QT_ROOT`（或 `QTDIR`）指向 Qt 6.12.1 安装目录，再省略 `-QtRoot`。

脚本校验 Qt 正式版本，下载并核对 nlohmann/json 与固定版本的 FFmpeg 9.1（支持传 `-Ffmpeg <ffmpeg.exe>` 覆盖或通过 `-DMUSE_BUNDLE_FFMPEG=OFF` 关闭），通过 `windeployqt` 部署 Qt、WebEngine 子进程、资源和 MSVC Runtime，并将 `ffmpeg.exe` 部署到 `muse.exe` 同级目录。不再需要 WebView2 SDK 或 Evergreen Runtime。运行和分发时保留完整部署目录，不能只复制 EXE。

可选分轨构建传入 `-StemBundle <模型包路径>`；包内应包含 `manifest.json`、模型与权重、`runtime/onnxruntime.dll`、`runtime/DirectML.dll` 及相关许可。混音不加载模型，选择声部后按需启动 Stems，支持低延迟、平衡、质量预设。

三个预设分别需要 `scnet-0.4875-fp16.onnx`、`scnet-0.975-fp16.onnx`、`scnet-1.95-fp16.onnx`，共用 `scnet-fp16.weights.bin`。构建与打包在开始前统一校验这些文件；仅含 0.5 s 图的旧精简包不能用于三档构建。运行时缺少所选图或权重会显示具体文件名，其他分离错误保留 Native 原因。

## 使用

- 首次启动显示 Hub 和托盘；关闭 Hub 仅隐藏，托盘「打开 muse」或再次启动可唤回；托盘「退出」释放采集、壁纸和挂件。
- Hub「桌面 → 开机自启」默认关闭。开启后仅在当前 Windows 用户的登录启动项中登记当前可执行文件，不需要管理员权限。登录时恢复壁纸和已启用的挂件，不弹 Hub；手动启动或点托盘仍打开同一实例。关闭后不再随登录启动。移动预览版目录后，请在新路径的 Hub 重新启用。
- Hub「桌面 → 全屏时自动暂停壁纸」默认开启。前台窗口在壁纸所在显示器全屏时冻结画面，退出全屏后跟上当前音乐；普通最大化不会触发。托盘可随时暂停或恢复壁纸，不影响外部音乐或可见挂件。手动暂停不会因退出全屏而解除；全屏期间手动恢复只覆盖本次全屏。
- Hub 顶部「设置」或托盘「muse 设置」可切换系统输出采集、混合采集（输出 + 输入）；错误状态在设置页展示。
- 点击当前壁纸进入设置；点击其他壁纸进入详情并应用。频谱、配色、布局、媒体信息与歌词按 Manifest 生成控件，实时推送并持久化。
- 在「浏览」切换到「挂件」，打开设置并启用。支持最多四个挂件、拖动、尺寸调整、双击工具栏、置顶和关闭；位置与启用状态在重启后恢复。
- 内置「挂件示例」为纯透明频谱，支持横向与环形、频带镜像和 39 项有效参数；环形为扇形柱段。两种布局分别记住尺寸，音频跟随当前壁纸的频谱源，不请求媒体与歌词。旧的有效参数继续使用，恢复默认可获得新预设。
- 顶部主题图标、托盘或 Hub 内 Alt+T 切换主题。标题栏与 Web 内容同步；新用户默认浅色，已有主题选择保留。
- Hub 使用单层紧凑标题栏，包含壁纸/挂件导航及设置、主题、最小化、最大化/还原、关闭图标；窄窗口隐藏居中导航，保留内容区切换。支持标题栏拖动、双击最大化和边缘缩放，均通过 Qt 的窗口能力实现。
- 内容区采用青蓝点缀与浅灰白卡片，左侧展示当前壁纸、挂件和音频入口，右侧展示内容库。深色主题使用相同的布局与色彩层级。
- 设置页仅保留自身的标题、返回和上下文操作，不叠加浏览页页头及音频设置入口；返回后恢复原浏览类别。
- 挂件菜单采用紧凑圆角图标浮层，置顶状态以青蓝选中态展示，悬停显示操作说明；托盘菜单采用同色系圆角面板与线性图标。两者同步浅色/深色主题，保留原有动作和托盘菜单键盘操作。
- 「正在播放」读取 Windows Media Session。曲目信息、封面与逐行同步歌词使用 Media Playback Position；系统混音频谱使用独立 Audio Stream 时钟。歌词按需查询 LRCLIB、QQ 音乐与网易云音乐。

设置继续位于 `%LOCALAPPDATA%/muse/settings.json`，保留原有字段和旧挂件坐标记录。用户包位于该目录下的 `wallpapers/` 和 `widgets/`。迁移前请退出旧版进程，Win32 与 Qt 宿主不共享单实例 IPC；不同 Qt 构建则共享默认单实例 IPC，旧进程未退出时启动新版只会唤回旧窗口。请使用托盘「退出」，关闭按钮只会隐藏 Hub。不同 DPI 之间的旧坐标转换仍需人工检查；窗口会被约束到可用屏幕区域。

## 实现结构

- `Main.cpp`：QApplication、命令行、QLockFile 与 QLocalServer 单实例。
- `App.cpp`：Hub、QSystemTrayIcon、包选择、设置、挂件和应用运行状态。
- `WebSurface.*`：每个视图独立的 off-the-record Profile、自定义本地 `muse://` origin、资源访问限制、WebChannel Bridge 与页面生命周期。拒绝外部资源、文件访问、子 frame 导航、新窗口、下载、权限和文件选择。
- `AudioRuntime.*`：C++ Engine、可选 Stems、分析设置与最新音频快照；不依赖 WebEngine。
- `StateStore.*`：保持 JSON 格式兼容，通过 QSaveFile 原子写入。
- `WidgetToolbar.*`：Qt 工具窗口和按钮，不再手写 Win32 控件或 GDI 绘制。
- `TrayMenu.*` / `PopupStyle.*`：Qt 托盘菜单及共享字体、线性图标和圆角面板样式，不依赖原生 Windows 菜单绘制。
- `HubChrome.*`：Qt 自绘标题栏与图标、原生窗口动作及导航同步，不再叠加系统标题栏和额外工具栏。
- `platform/windows/`：Explorer 桌面挂载与 Media Session；应用逻辑不接触 HWND、COM。其他平台暂只提供预览 Adapter，不能据此声称音频与桌面功能已经跨平台。

Bridge 使用 `window.muse.addEventListener('message', handler)` 和 `window.muse.postMessage(message)`。继续提供 `window.chrome.webview` 兼容别名，现有外部内容包不必立即改写。只有 Hub 接受设置及包管理命令，内容包仅接受自身就绪握手。

Engine 默认值仍来自 `spectrum::AnalysisConfig`；默认 256 个对数频带、40–12,000 Hz，分析依音频时钟推进，约每 16 ms 消费最新快照，不以 UI 帧率驱动分析。

## Agent 控制

运行中的 muse 内置本机 MCP Server，Agent 可直接校验/安装包、应用与重载壁纸、调整参数、管理挂件，并读取真实截图和页面错误。该入口与 Hub 共用状态，不另起一套业务进程。连接信息位于当前数据目录的 `mcp.json`，使用 owner-only Bearer token；仅监听 `127.0.0.1`。使用发行包的 `muse-control` skill，完整说明见 [muse Agent 控制](../../docs/muse-mcp.md)。

## 验证与预览

```powershell
& .\build\muse-qt\apps\muse\Release\muse.exe --smoke --preview `
  --audio-file .\tests\fixtures\tone.ogg `
  --data-dir .\build\manual-smoke `
  --report .\build\manual-smoke.json
```

`--smoke` 操作真实 Hub 页面并检查设置、Engine 参数、频谱、挂件、主题、工具栏、置顶和隐藏行为；`--smoke-stems` 增加真实声部分离检查。`--preview` 禁止挂载桌面，`--audio-file` 使用无声循环文件输入，`--data-dir` 隔离测试设置；`--quit-after <毫秒>` 用于有界观察。报告与截图是本次运行的实际输出。

Windows 桌面层暂时不可用时提供普通窗口预览，每五秒尝试恢复；已挂载时验证原生父窗口仍有效。Explorer 重启、睡眠、多屏与混合 DPI 的完整验收仍须逐项进行，参见 [#13](https://github.com/Italink/muse/issues/13)。

## 打包

```powershell
.\tools\package-muse.ps1 -QtRoot <Qt 6.12.1 MSVC x64 安装目录>
```

可传 `-StemBundle` 生成分轨版，或传 `-Ffmpeg <ffmpeg.exe>` 覆盖默认随包携带的 FFmpeg 9.1。ZIP 包含 Qt Runtime、WebEngine 子进程和资源、随包 `ffmpeg.exe`、本地内容、构建源码、主要许可（含 `licenses/FFmpeg/`）、实际 Qt SBOM 及对应 WebEngine 官方文档包中的第三方 Attributions。`build-info.json` 记录 Qt 版本、WebEngine DLL SHA256 与 `ffmpeg.exe` 版本/SHA256，下载旁的 `.sha256` 校验整个 ZIP。
