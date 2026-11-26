# 使用 Qt 承载 muse 应用宿主

2026-11-26，依据用户明确要求，使用最新正式版 Qt Framework 6.12.1 替代手写 Win32 / WebView2 产品宿主；此决策替代 [ADR 0005](0005-web-wallpaper-packages.md) 中的宿主技术选择，不改变 Wallpaper Package、Widget Package 和 Bridge v1 的领域含义。此前仅维护系统 WebView2 Runtime 可减少包体，但窗口、绘制、系统交互和业务逻辑集中在 Windows 宿主中，增加了扩展成本；本次接受随包部署 Qt 与 Chromium 的体积及更新责任，换取成熟的应用生命周期和窗口实现。

Hub、壁纸和挂件继续使用现有 Web 内容，由 Qt WebEngine / WebChannel 承载。`window.muse` 为 Runtime 无关的 Bridge，保留 `window.chrome.webview` 兼容旧包。`WebSurface` 封装页面、握手传输、资源映射、请求限制和销毁；`AudioRuntime` 封装 Engine 与可选 Stems；`StateStore` 保持现有 JSON 设置结构，并使用 Qt 原子写入。Windows 桌面挂载和 Media Session 实现位于 `platform/windows/`，不向应用逻辑暴露 `HWND` 或 COM。

Qt Framework 与 WebEngine 独立分发，匹配关系不能只看 DLL 文件版本。本次验证使用 Extension 仓库 `6120/61400/msvc2022_64` 的 `202611110526` 构建。迁移不等于已实现其他系统：当前 Engine 的系统采集与 Media Session 仍为 Windows 实现，其他平台的桌面、音频和媒体能力需另行实现和验收。
