# 使用 WebView2 运行独立壁纸包

宿主技术选择已由 [ADR 0006](0006-qt-desktop-host.md) 替代；下文保留原始取舍记录。

首版面向 Windows，选用 C++17、CMake、Win32 和 WebView2 Evergreen。Win32 提供消息循环、托盘和原生窗口外壳。WebView2 承载本地 Hub 和壁纸，复用一个 Runtime。Hub 用 HTML、CSS、JS 实现壁纸列表和设置表单，并预留在线壁纸目录。外部网页使用独立浏览上下文。C++ Engine 继续通过 WASAPI 采集系统混音并提供分析特征，Host 通过版本化 Web Bridge 投递数据，使壁纸作者只需交付一个静态资源目录。

Hub 的交互控件全部由 Web 实现，Win32 外壳可直接接入 WebView2 和桌面窗口 API，产品分发因此只需维护一套 UI Runtime。Qt 算法控制台继续通过 `SPECTRUM_BUILD_DEMOS` 独立构建。Electron 仍需随应用分发 Chromium 并增加 C++ 接入层。仅接受 Shader 的方案对字幕、排版和多图层交互的表达受限。WebView2 方案需要验证桌面挂载、DPI 和恢复行为。 [WebView2 分发](https://learn.microsoft.com/microsoft-edge/webview2/concepts/distribution) · [WebView2 本地内容](https://learn.microsoft.com/microsoft-edge/webview2/concepts/working-with-local-content) · [Win32 通知区域](https://learn.microsoft.com/windows/win32/shell/notification-area)
