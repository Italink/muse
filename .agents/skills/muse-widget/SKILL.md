---
name: muse-widget
description: 根据参考制作或修改 muse 桌面挂件。适用于可拖拽的悬浮播放器、歌词小窗或频谱卡片，交付带 Hub 参数、缩略图和本地预览的 Widget Package。
---

# 制作 muse 挂件

1. 阅读 [Widget Package v1](../../../widgets/README.md)。从参考确定窗口尺寸、信息顺序、音频响应和可调项。以 [正在播放](../../../widgets/now-playing/) 为底稿，按需求保留媒体、歌词和频谱部分。
2. 建立一个独立的挂件目录。用 `widget.json` 声明唯一 `id`、显示名称、包内 HTML 入口、窗口尺寸和 `settings`。用 `group` 和 `visibleWhen` 组织相关设置，只声明页面实际使用的参数。用包内相对路径加载静态资源。
3. 在 CSS 用 `app-region: drag` 标记拖动区域，有按钮或输入框时在交互区域用 `app-region: no-drag`。Host 模式先注册 Web Bridge 监听，再发送 `{type: 'ready', version: 1}`。频谱读取 `audio`，完整设置来自 `settings.values`。需要歌词时声明 `showLyrics`，根据 `mediaPosition` 显示同步行。没有当前歌词行时收起歌词区域。
4. 让入口 HTML 能双击预览。浏览器预览可以用合成频谱和样例曲目，Hub 模式使用 Host 的真实数据。检查静音、缺少媒体数据、窗口尺寸变化及每项设置的效果。从预览截取 16:9 缩略图，保存到包内并在 Manifest 声明 `thumbnail`。
5. 交付可整体复制的目录，包括 Manifest、入口、用到的资源和缩略图。用户需要在 muse 中使用时，将整个目录放到 `%LOCALAPPDATA%/muse/widgets/`。muse 下次启动后可在 Hub 的「挂件」Tab 找到它。若本次在 Host 验证，检查缩略图、设置、拖动、启用和关闭，并在交付时说明实际覆盖的预览或 Host 场景。
