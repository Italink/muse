# Qt Hub 青蓝参考风格

2026-11-26，任务 [#20](https://github.com/Italink/muse/issues/20)。本次保留 Qt Framework 6.12.1 / Qt WebEngine 6.140.0，依据用户最新参考重做 Hub，不回退 Win32 宿主，也不复制参考图中的登录、充值等无关功能。

## 变更与原因

- 迁移版原先叠加系统标题栏和额外工具栏，窗口按钮使用默认控件外观。新增 `HubChrome`，以单层 36 logical px 标题栏、青蓝 muse 标识、居中内容导航和五个图标按钮替代。
- 设置、主题、最小化、最大化/还原和关闭连接真实 App 行为。关闭仍然隐藏到托盘；拖动和缩放使用 Qt `startSystemMove` / `startSystemResize`，不新增直接 Win32 调用。
- Hub 改用白灰底、青蓝点缀、细边框和轻阴影卡片。左栏为当前壁纸、激活挂件、真实状态和音频入口，右栏为内容库、搜索与排序。深色主题对应同一布局。
- Native 导航与 Web 内容双向同步。小于 760 px 时内容上下排列；标题栏宽度不足 690 logical px 时隐藏居中导航，内容区仍可切换。
- 新用户默认浅色，保留已有主题和窗口几何。无保存几何时窗口为 1100 × 720 logical px。
- 补充显式 CJK sans-serif fallback。此前字体异常只是视觉假设：CDP `CSS.getPlatformFontsForNode` 对新旧版本均返回 Segoe UI / Microsoft YaHei UI，不能将此描述为已证实的字体渲染故障修复。

## 验证

所有证据位于 `E:/Github/SpectrumEngine/build/qt-chrome-fix`，此前 Qt 迁移证据仍保留在 `build/qt-migration`。

| 检查 | 实际结果 | 证据 |
| --- | --- | --- |
| 修复前 regression | 真实 App 标题栏、图标按钮、高度和显式字体声明四项失败 | `chrome-red.log` |
| 最终构建与 CTest | exit 0，16/16，45.87 秒 | `build-delivery-transcript.log`、`ctest-delivery.log` |
| Hub 交互 | 设置、Native/Web 导航、主题同步、最大化/还原、最小化、关闭隐藏通过 | `build/muse-qt-reference/Testing/Temporary/LastTest.log` |
| 响应式与截图 | 浅色、深色、设置、挂件、最大化和窄窗口；窄窗口无水平溢出 | `build/muse-qt-reference/apps/muse/chrome-check/` 与 `chrome-check-hidpi/` |
| Qt scale factor | 两种配置实际 DPR 为 1.5 和 2.25 | 同上 CTest 详细记录；不是完整混合 DPI 验收 |
| Desktop smoke | exit 0，`desktopMounted: true`，页面、设置、音频和挂件检查通过 | `runtime-delivery/results.json` |
| Stems smoke | exit 0，vocals / DirectML ready，30 次 inference/output，无错误 | 同上 |
| 独立 ZIP | 中文路径解压，246 个 Manifest 项 SHA256 匹配；源码 ZIP hash 及当前 UI 源文件逐字节一致 | `package-check/verification.json` |
| 独立运行 | PATH 仅解压目录及 Windows 目录，无 Qt 开发环境变量；真实 `--smoke --preview` exit 0，全部 checks 通过 | 同上及 `package-delivery-check.log` |

截图是测试抓取的真实 Qt App，不是设计渲染图。频谱缩略图加载完成后才截图，测试输入为 `tests/fixtures/tone.ogg`，文件输入无声运行。所有 Runtime 命令、原始 stdout/stderr、退出状态及 EXE SHA256 见对应 JSON；构建和打包完整命令见 Transcript。

## 产物

- 本地可执行目录（含现有 LowLatency Stems bundle）：`E:/Github/SpectrumEngine/build/muse-qt-reference/apps/muse/Release/`。不能只复制 EXE。
- 最终 EXE SHA256：`67e15d7a8edd7826bf034245fe71d7a1855125c1b7194935a7f0e6e1c6a7ac5f`。
- 分享 ZIP（mix，不含 Stems 模型）：`E:/Github/SpectrumEngine/build/dist/muse-windows-x64-mix-a63b810ecb5c-20261126-113410870.zip`，173,147,726 bytes。
- ZIP SHA256：`250d8f5e4d24b21f1374c40e0e2008f5a0e207052f14c40e5e7457263b202479`，旁附 `.sha256`。
- ZIP 内 EXE SHA256：`0018451123927b74523cf048044e9ccad078bf028800e5ea153f52847ce29a7e`。独立重建路径与 Stems profile 不同，故不与本地 EXE hash 混用。
- 浅色主界面：`E:/Github/SpectrumEngine/build/muse-qt-reference/apps/muse/chrome-check/home-light.png`。
- 深色主界面：同目录 `home-dark.png`；窄窗口：`home-light-narrow.png`。
- 本任务相对 baseline 的差异及 hash：`build/qt-chrome-fix/ui-only.diff`、`ui-change-manifest.json`。它们不覆盖整个未提交的 Qt 迁移。

## 恢复

修改前源文件及 EXE 保留在 `build/qt-chrome-fix/baseline/`，原始 hash 见 `baseline-sha256.json`。原 EXE SHA256 为 `28b592c232eb42c672e639ffa9a11e33cdc0d7798fb101cd68df35e838019d55`。

`restore_ui.py` 只恢复本次 UI 任务修改的源文件并删除本次新增文件，保留此前 Qt 迁移，不更改用户设置、不覆盖最终二进制。先校验所有文件；发现后续编辑时拒绝执行，避免覆盖用户工作。使用前先备份后续修改：

```powershell
python E:/Github/SpectrumEngine/build/qt-chrome-fix/restore_ui.py --target E:/Github/SpectrumEngine
python E:/Github/SpectrumEngine/build/qt-chrome-fix/restore_ui.py --target E:/Github/SpectrumEngine --apply
```

第一条仅 dry-run，第二条写入。脚本已在额外源文件副本验证恢复、重复执行及后续编辑保护，见 `build/qt-chrome-fix/restore-verification.json`。恢复后须另选构建目录重新构建，已交付版本仍留在原目录便于对照。

## 边界

- 未结束用户原有进程：PID 55592，路径 `build/muse-qt-stems/apps/muse/Release/muse.exe`。不同 Qt 构建共享默认单实例 IPC，必须先从旧程序托盘选择「退出」，再打开新 EXE；点 X 仅隐藏，仍会唤回旧 UI。
- 自动化覆盖按钮动作与几何状态；真实鼠标拖动/边缘缩放手感、Explorer 重启、睡眠恢复与跨显示器混合 DPI 尚未完成完整人工验收，不声称已验证。
- 当前仍有 Windows 专属 Desktop / Media / Capture Adapter；Qt UI 不等于这些系统能力已跨平台。保留 [#13](https://github.com/Italink/muse/issues/13) 的系统级验收范围。
