# Widget Package v1

桌面挂件是独立于 Hub 的可拖拽悬浮窗口。Hub 首页的「挂件」Tab 展示已安装的包，点击卡片可调整设置、启用或关闭挂件。顶部「当前挂件」也可直接进入设置。每个包启用一个实例，最多同时启用四个。muse 按包 ID 保存屏幕位置和设置，挂件关闭后再次启用时会回到记住的位置。

双击任意挂件，Host 会沿挂件边缘显示置顶、设置和关闭按钮。再次双击可收起。设置按钮打开该挂件在 Hub 中的参数页。挂件默认置顶，muse 按包保存置顶状态。这些操作由 Host 提供，每个 Widget Package 自动获得同一套工具栏。

## 制作与预览

复制 [挂件示例](now-playing/) 目录，设置独立 `id`。双击 `index.html` 可看合成频谱预览。将完整目录复制到 `%LOCALAPPDATA%/muse/widgets/`，重启 muse 后在 Hub 的「挂件」Tab 选择。

用 Agent 创作时，在 muse 项目中指定 [muse-widget skill](../.agents/skills/muse-widget/SKILL.md)，说明想要的挂件效果和可调参数。

`widget.json` 使用 UTF-8。`schemaVersion` 和 `bridgeVersion` 均为整数 `1`，`id` 采用小写反向域名，`name` 是显示名，`entry` 是包内相对 HTML 路径。`size.width` 为 180–640 的整数，`size.height` 为 64–360 的整数，按 96 DPI 下的逻辑像素声明。可选 `version` 与 Wallpaper Package 一致。

用 `thumbnail` 声明包内 PNG、JPEG 或 WebP 缩略图，建议用 640 × 360、至多 256 KiB 的预览截图。Hub 在「挂件」Tab 和顶部当前挂件区显示同一张图。省略或读图失败时使用默认封面。

在可拖拽的区域使用 CSS `app-region: drag`。窗口层级和位置由 Host 管理。页面与资源放在包内，使用本地 HTML、CSS、JavaScript。

可选 `settings` 数组采用 [Wallpaper Package 的参数声明](../wallpapers/README.md#manifest)，由 Hub 生成控件。「恢复默认」按 Manifest 还原参数。挂件关闭期间也可编辑设置，再次启用时应用最近保存的值。

Host 识别数值设置 `windowWidth` 和 `windowHeight`。声明后可以修改原生窗口尺寸，范围与 `size` 一致。内置「挂件示例」的默认尺寸为 332 × 96，保留布局、曲目信息、歌词、频谱和外观五组共 34 项可调参数。显示名改动不改变 `io.muse.now-playing`、目录或设置 key，原有位置、置顶状态和参数继续按原 ID 保存。

## Web Bridge

注册 `window.muse` 的 `message` 监听后发送 `{type: 'ready', version: 1}`。Host 使用同一个 C++ Engine 和 Media Session 读取给挂件和壁纸提供数据。

- `audio` v1 的 `bands`、`streamId` 和 `source` 继承 [Wallpaper Web Bridge](../wallpapers/README.md) 契约，随当前频谱源更新。
- `settings` v1 在就绪、编辑或恢复默认后提供完整 `values`。
- `media` v1 提供 `title`、`artist`、`album` 和封面 `cover`。封面可用时为 `data:` URL。
- 声明并启用布尔设置 `showLyrics` 后，Host 为挂件提供 LRC `lyrics`、查询完成状态 `lyricsResolved` 和 `mediaPosition` v1。歌词与壁纸共享已有查询，按 Media Playback Position 选取当前行。样例在有对应行时展示歌词，并提供行数、字号和提前量。
- `theme` 的 `light` 布尔值与 Hub 主题同步。
