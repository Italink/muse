# muse Windows 预览版

## 启动

在 Windows 11 x64 上把 ZIP 解压到普通文件夹，保留 `muse.exe` 旁的 `hub/`、`wallpapers/` 和 `widgets/`，双击 `muse.exe`。「壁纸示例」使用默认输出设备的声音，播放音乐即可看到频谱。

Qt 6.12.1、Qt WebEngine、FFmpeg 9.1 与 MSVC Runtime 已随包部署，无需安装 WebView2 或额外配置 FFmpeg。请保留 EXE 旁的全部 DLL、`QtWebEngineProcess.exe`、`ffmpeg.exe`、`platforms/`、`resources/` 与 `translations/`，不要只复制 EXE。

## 使用 Hub

点首页顶部的当前壁纸缩略图进入设置。点其他壁纸进入详情，再选择「应用壁纸」。关闭 Hub 会将窗口隐藏，点击系统托盘图标可以重新打开。要结束壁纸和音频采集，从托盘菜单选「退出」。

点击 Hub 顶部的「设置」，或从托盘菜单打开「muse 设置」。在「音频采集」中可切换到「混合采集（输出 + 输入）」，同时采集 Windows 默认输出和默认输入。采集模式在应用重启后恢复。

在「浏览」切换到「挂件」，点击「挂件示例」的缩略图进入设置。示例只有透明频谱，支持横向、环形、频带镜像以及柱/线/面积/点四种画法，窗口尺寸、半径、配色和光效均可调整。两种布局分别记住尺寸。点「启用挂件」后拖动频谱可改变位置，双击打开 Host 工具栏。最多开四个挂件，重启后会恢复。[挂件包说明](widgets/README.md)

桌面层暂时不可用时，muse 提供窗口预览并等待桌面恢复。关闭预览窗口可将它隐藏。

混音版使用系统混音。带 `stems/` 的版本可在壁纸设置中选择声部与分轨性能。若混音版沿用了分轨设置，在「音频」里把频谱源切回「混合」。

## 设计壁纸或挂件

在解压目录向 Agent 说“给 muse 设计一张壁纸”或“做个桌面挂件”即可，不必点名 skill。[muse-design](.agents/skills/muse-design/SKILL.md) 会先与你分轮讨论关键细节，方案确认后再进入制作。只讨论设计不需要启动 muse。

如果想“先生成一张图，再让其中一部分持续动起来”，[muse-wallpaper-loop](.agents/skills/muse-wallpaper-loop/SKILL.md) 负责底图、循环接点与局部视频合成；也可以只让它写静帧和视频提示词。

## 添加或制作壁纸

### 让 Agent 直接调用 muse

使用随包提供的 [.agents/skills/muse-control/SKILL.md](.agents/skills/muse-control/SKILL.md)。muse 运行时会开启仅本机可连接、带 token 认证的 MCP Server，Agent 可创建与安装壁纸包、应用、修改参数、重载、截图并读取运行错误，无需 muse 源码或 C++ 开发环境。连接信息位于 `%LOCALAPPDATA%/muse/mcp.json`，不要分享其中 token。安装后无需重启；应用与重载须等待页面就绪。详见 [Agent 控制说明](docs/muse-mcp.md)。

### 手动复制目录

把带 `wallpaper.json` 的完整壁纸目录复制到 `%LOCALAPPDATA%\muse\wallpapers\`，从托盘退出并重新启动 muse。壁纸及其设置按 Manifest ID 区分。

双击 `wallpapers/spectrum-bars/index.html` 可以在浏览器中预览参考包。用文本编辑器即可改出自己的版本，完整格式见 [Wallpaper Package v1](wallpapers/README.md)。方案确认后，由 [muse-wallpaper](.agents/skills/muse-wallpaper/SKILL.md) 负责实现和打包。

## 添加或制作挂件

将带 `widget.json` 的完整目录复制到 `%LOCALAPPDATA%\muse\widgets\`。重启后在 Hub 的「挂件」Tab 打开设置并启用。方案确认后，由 [muse-widget](.agents/skills/muse-widget/SKILL.md) 负责实现和打包。

## 版本与源码

`build-info.json` 记录源码修订、构建类型、Qt 版本、WebEngine DLL SHA256 与随包 `ffmpeg.exe` 版本/SHA256。预览版的构建源码与 FFTW 等依赖源码位于 `muse-source.zip`，第三方声明位于 `licenses/`（含 `licenses/FFmpeg/`）。解压源码后参照其中的 `apps/muse/README.md` 构建。下载处的 `.zip.sha256` 可用于核对 ZIP。
