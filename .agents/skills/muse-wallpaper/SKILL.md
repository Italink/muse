---
name: muse-wallpaper
description: 实现已确认的 muse 壁纸设计，或按给定规格修改音频可视化壁纸。交付可分享的 Wallpaper Package，声明 Hub 参数并验证频谱响应。
---

# 制作 muse 壁纸

新创作或改版先用 [muse-design](../muse-design/SKILL.md) 与用户定方案；回到制作时沿用已确认的取舍，不重新访谈。若要生成底图、把图做成循环动景或只保留成片的局部运动，使用 [muse-wallpaper-loop](../muse-wallpaper-loop/SKILL.md) 制作并验证素材，再继续打包。

需要在运行中的 muse 安装、应用或调试时，使用同发行包的 [muse-control](../muse-control/SKILL.md)，通过内置 MCP 操作并验证；无需重新编译或重启宿主。没有可调用宿主时继续离线包创作，并明确未验证 Host。

1. 从参考提取构图、配色和运动规律。把视觉元素映射到频谱、重音或节拍，确定静音时的画面和需要在 Hub 暴露的参数。
2. 阅读仓库根目录的 [Wallpaper Package v1](../../../wallpapers/README.md)，从 [参考包](../../../wallpapers/spectrum-bars/) 复制骨架到独立目录。分配唯一 `id`，在 `wallpaper.json` 声明入口、默认值和可调范围，资源使用包内相对路径。声明或修改参数时，阅读并执行[参数布局原则](../../../docs/agents/parameter-layout.md)，用 `parent` / `visibleWhen` 将条件参数嵌套在控制项下。
3. 用 HTML/CSS 实现布局，Canvas 2D 适合柱线和纹理较少的效果，WebGL2 适合 Shader 和多层 GPU 效果。数据从 Bridge 读取，绘制使用 `requestAnimationFrame`，按实际时间做平滑并处理尺寸和 DPR 变化。
4. 优先提供可双击的浏览器预览，用参考包的合成频谱或同一 Bridge 形状的测试数据。使用依赖 HTTP origin 的功能时补充静态服务预览步骤。检查静音表现、音频变化、每项设置、窗口缩放及断网资源加载。若可启动 muse Host，再通过 Hub 导入并验证关闭窗口后壁纸仍运行。
5. 从预览截取具有代表性的一帧，保存到包内，并通过 Manifest 的 `thumbnail` 声明封面。交付能整体复制的目录、预览方式和验证结果。若需要外部素材，在包内记录来源及分发许可。说明实际验证使用的 Host 或预览模式。
