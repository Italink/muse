# muse Windows 预览版

## 启动

在 Windows 11 x64 上把 ZIP 解压到普通文件夹，保留 `muse.exe` 旁的 `hub/`、`wallpapers/` 和 `widgets/`，双击 `muse.exe`。Spectrum Bars 使用默认输出设备的声音，播放音乐即可看到频谱。

首次启动前，系统需要以下 Runtime。按机器情况安装缺少的组件。

- [Microsoft Edge WebView2 Evergreen Runtime](https://developer.microsoft.com/microsoft-edge/webview2/#download)
- [Microsoft Visual C++ x64 Redistributable](https://aka.ms/vc14/vc_redist.x64.exe)

## 使用 Hub

点首页顶部的当前壁纸缩略图进入设置。点其他壁纸进入详情，再选择「应用壁纸」。关闭 Hub 会将窗口隐藏，点击系统托盘图标可以重新打开。要结束壁纸和音频采集，从托盘菜单选「退出」。

点击 Hub 标题栏的齿轮，或从托盘菜单打开「muse 设置」。在「音频采集」中可切换到「混合采集（输出 + 输入）」，同时采集 Windows 默认输出和默认输入。采集模式在应用重启后恢复。

在「浏览」切换到「挂件」，点击「正在播放」的缩略图进入设置。可调整窗口大小、封面、同步歌词、频谱画法和颜色，再点「启用挂件」。拖动悬浮卡片可改变位置。最多开四个挂件，重启后会恢复。 [挂件包说明](widgets/README.md)

桌面层暂时不可用时，muse 提供窗口预览并等待桌面恢复。关闭预览窗口可将它隐藏。

混音版使用系统混音。带 `stems/` 的版本可在壁纸设置中选择声部与分轨性能。若混音版沿用了分轨设置，在「音频」里把频谱源切回「混合」。

## 添加或制作壁纸

把带 `wallpaper.json` 的完整壁纸目录复制到 `%LOCALAPPDATA%\muse\wallpapers\`，从托盘退出并重新启动 muse。壁纸及其设置按 Manifest ID 区分。

双击 `wallpapers/spectrum-bars/index.html` 可以在浏览器中预览参考包。用文本编辑器即可改出自己的版本，完整格式见 [Wallpaper Package v1](wallpapers/README.md)。用 Agent 创作时，可以让它先读 [muse-wallpaper skill](.agents/skills/muse-wallpaper/SKILL.md)，再提供想要的效果参考。

## 添加或制作挂件

将带 `widget.json` 的完整目录复制到 `%LOCALAPPDATA%\muse\widgets\`。重启后在 Hub 的「挂件」Tab 打开设置并启用。想根据参考制作挂件，可以让 Agent 使用 [muse-widget skill](.agents/skills/muse-widget/SKILL.md)。

## 版本与源码

`build-info.json` 记录源码修订、构建类型和 WebView2 SDK 版本。预览版的构建源码与 FFTW 等依赖源码位于 `muse-source.zip`，第三方声明位于 `licenses/`。解压源码后参照其中的 `apps/muse/README.md` 构建。下载处的 `.zip.sha256` 可用于核对 ZIP。
