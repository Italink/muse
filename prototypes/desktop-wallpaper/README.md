# Win32 + WebView2 桌面挂载验证

原型在主屏寻找独立于桌面图标的 Explorer `WorkerW`，在该窗口下创建 Win32 子窗口，随后启动 WebView2。窗口预览模式单独验证同一页面和 Runtime。页面推进 30 个 animation frames 后向 C++ 发回回执，随后每秒从动画循环发一次心跳。原型在 12 秒后自动关闭，传入 `--extended` 可延长至 45 秒。

## 复现

在 Visual Studio 2022 Developer PowerShell x64 中从仓库根目录执行。机器需有 Windows SDK 和 WebView2 Evergreen Runtime。

```powershell
$probe = New-Item -ItemType Directory -Path build/desktop-probe -Force
$sdkVersion = '1.0.3650.58'
$package = "microsoft.web.webview2.$sdkVersion.nupkg"
curl.exe -fLsS "https://api.nuget.org/v3-flatcontainer/microsoft.web.webview2/$sdkVersion/$package" -o "$($probe.FullName)/webview2.zip"
if ($LASTEXITCODE) { throw 'WebView2 SDK download failed' }
Expand-Archive -LiteralPath "$($probe.FullName)/webview2.zip" -DestinationPath "$($probe.FullName)/sdk" -Force
$source = (Resolve-Path prototypes/desktop-wallpaper/Main.cpp).Path
Push-Location $probe.FullName
try {
    cl.exe /nologo /std:c++17 /EHsc /W4 /DUNICODE /D_UNICODE /Isdk/build/native/include $source /Fe:DesktopProbe.exe /link sdk/build/native/x64/WebView2LoaderStatic.lib user32.lib gdi32.lib ole32.lib advapi32.lib
    if ($LASTEXITCODE) { throw 'Desktop probe build failed' }
    & .\DesktopProbe.exe --preview
    & .\DesktopProbe.exe
    & .\DesktopProbe.exe --missing-layer
    & .\DesktopProbe.exe --host-loss
} finally {
    Pop-Location
}
```

## 实测

Windows 11 25H2（26200.9711）当前 Explorer 交互会话，MSVC x64，WebView2 SDK 1.0.3650.58。

| 模式 | WebView2 环境和 Controller | 页面回执 | 结束时窗口状态 | 退出码 |
| --- | --- | --- | --- | --- |
| 窗口预览 | 两次回调均为 `S_OK` | `animationReady=1` | `parentMatches=1 visible=1` | 0 |
| WorkerW | 两次回调均为 `S_OK` | `animationReady=1` | `parentMatches=1 visible=1` | 0 |

第二轮使用 `Shell.Application.ToggleDesktop()` 触发并还原 Windows 的“显示桌面”操作。三个屏幕采样点在操作前均被遮挡，首次切换后连续三次心跳均命中原型页面背景色。随后有一次采样未命中，下一次恢复。11 次心跳序号连续，父窗口关联始终匹配，原型退出码为 0。屏幕采样验证了实际合成可见性，图标点击仍需单独验证。

`--missing-layer` 跳过 WorkerW 发现。实测自动启动窗口预览，WebView2 环境和 Controller 初始化成功，收到动画回执和 11 次心跳，退出码为 0。后续还需验证实际 Win+D 按键、图标点击、Explorer 重启、睡眠恢复、DPI 变化、Windows 10 和低配置性能。原型使用 Explorer 私有消息，行为可能随 Windows 版本变化。

原型在桌面模式下每 250 ms 检查父窗口。检测到宿主丢失后，关闭旧 Controller，重新寻找桌面层，并按当前主屏尺寸创建新窗口。找不到桌面层或再次挂载失败时回退到窗口预览。实际重启 Explorer 时，检测和重试窗口是否合适仍需验证。

`--host-loss` 在收到第二次心跳后走同一重建路径。实测旧窗口被销毁，原先的 WorkerW 下创建了不同句柄的新窗口，WebView2 Environment 和 Controller 均重新初始化，收到新页面的动画回执和 11 次连续心跳，退出码为 0。故障注入期间 Explorer 继续运行，原来的 WorkerW 仍存在。
