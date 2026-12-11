---
name: muse-widget
description: 实现已确认的 muse 桌面挂件设计，或按给定规格修改挂件。适用于可拖拽的悬浮播放器、歌词小窗或频谱卡片，交付带 Hub 参数、缩略图和本地预览的 Widget Package。
---

# 制作 muse 挂件

新创作或改版先用 [muse-design](../muse-design/SKILL.md) 与用户定方案；回到制作时沿用已确认的取舍，不重新访谈。

需要在运行中的 muse 安装、启用或调试时，使用同发行包的 [muse-control](../muse-control/SKILL.md)，通过内置 MCP 操作并验证；没有可调用宿主时继续离线包创作，明确未验证 Host。

1. 阅读 [Widget Package v1](../../../widgets/README.md)。从参考确定布局、音频响应、静音与交互状态。以 [纯频谱挂件示例](../../../widgets/now-playing/) 为底稿，按目标增加实际需要的元素。
2. 建立独立挂件目录，在 `widget.json` 声明唯一 `id`、入口、尺寸与 `settings`。声明或修改参数时，阅读并执行[参数布局原则](../../../docs/agents/parameter-layout.md)，用 `parent` / `visibleWhen` 将条件参数嵌套在控制项下。多布局尺寸联动按规范声明 `sizeProfiles`；纯频谱声明 `media: false`。沿用示例的生成 schema 时，修改 Manifest 后运行 `tools/sync-widget-schema.py`，确认离线默认值与 Host 一致。
3. 在 CSS 用 `app-region: drag` 标记拖动区域，有按钮或输入框时在交互区域用 `app-region: no-drag`。Host 模式先注册 Web Bridge 监听，再发送 `{type: 'ready', version: 1}`。频谱读取 `audio`，完整设置来自 `settings.values`。需要媒体时将 `media` 设为 true 或省略该字段；需要歌词时再声明 `showLyrics`，根据 `mediaPosition` 显示同步行，没有当前歌词行时收起歌词区域。
4. 让入口 HTML 能双击预览。浏览器预览可以用合成频谱和样例曲目，Hub 模式使用 Host 的真实数据。检查静音、缺少媒体数据、窗口尺寸变化及每项设置的效果。从预览截取 16:9 缩略图，保存到包内并在 Manifest 声明 `thumbnail`。
5. 交付可整体复制的目录，包括 Manifest、入口、用到的资源和缩略图。用户需要在 muse 中使用时，将整个目录放到 `%LOCALAPPDATA%/muse/widgets/`。muse 下次启动后可在 Hub 的「挂件」Tab 找到它。若本次在 Host 验证，检查缩略图、设置、拖动、启用和关闭，并在交付时说明实际覆盖的预览或 Host 场景。
