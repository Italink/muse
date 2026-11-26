# muse Qt 宿主迁移验证

日期：2026-11-26（Asia/Shanghai）。任务：[GitHub #19](https://github.com/Italink/muse/issues/19)。基线 revision：`a63b810ecb5c488dbac42785698d32b6be175983`，迁移保留在当前工作区，尚未提交。

## 结果与范围

产品宿主已使用 Qt Framework **6.12.1** 与 Qt WebEngine **6.140.0**；版本由官方发布公告和二进制仓库核实，CMake 分别精确固定两个版本。原本机 Qt 6.13 dev kit 未被替换。Hub、托盘、挂件工具栏、窗口和单实例改用 Qt；WebChannel 提供 `window.muse`，保留 `chrome.webview` 旧包兼容别名。Windows 桌面挂载与 Media Session 位于 `apps/muse/platform/windows/`。Engine 与分离模型未修改。

本次不是 QML 全量重写：已有 HTML/CSS/JS 内容继续运行在 WebEngine。也不表示其他操作系统已经受支持；系统音频采集与媒体能力仍有 Windows 实现依赖。设计取舍见 [ADR 0006](../adr/0006-qt-desktop-host.md)。

## 实际验证

| 项目 | 观察结果 | 本地证据 |
| --- | --- | --- |
| 原版 smoke | 440 Hz stereo PCM 经系统输出输入，退出 0 | `build/qt-migration/baseline-smoke.json` |
| Model / WebSurface | 设置原子写入、旧坐标迁移、包校验、握手排队、旧别名、本地资源、外部/跨包/file/路径穿越拒绝通过 | `apps/muse/tests/`、CTest 日志 |
| 混音构建 CTest | 12/12 通过 | `build/qt-migration/ctest-all.log` |
| 分轨构建 CTest | 14/14 通过，37.55 s | `build/qt-migration/ctest-stems-final.log` |
| 实际页面 smoke | gain=1.5、Engine peakWidth=1.75、256 bands、有效 Canvas、挂件音频/主题、工具栏、置顶、Hub 关闭隐藏通过 | `build/qt-migration/verification/results.json` |
| Windows 桌面 | 原生父窗口有效，实际挂载成功；不是仅修改状态文字 | 同上 `mix-desktop`，`desktopMounted=true` |
| 旧包兼容与恢复 | 旧 Bridge 包切换到 `io.muse.smoke-copy`，重启仍恢复选择、主题、参数、挂件和位置 | 同上 `legacy-selection` / `legacy-restart` |
| 真实 Stems | DirectML ready，无错误，31 次 inference / output，页面接收到 vocals 流 | 同上 `stems-preview` |
| 单实例与 DLL | 二次启动退出 0，原进程仍运行；采样到的 16 个 Qt DLL 全部来自应用目录 | 同上 `single-instance` |
| ZIP 独立运行 | 中文路径解压；PATH 仅含包目录与 Windows；清除 Qt 开发环境变量；实际 smoke 退出 0 | `build/qt-migration/package-check/verification.json` |
| ZIP 校验 | ZIP SHA256、源码 ZIP SHA256、246 个文件的 SHA256 全部一致 | 同上及包内 `manifest-sha256.json` |
| 恢复验证 | 58 个原始文件在额外副本中逐文件校验，恢复版真实 smoke 退出 0 | `build/qt-migration/restore-check.log`、`restore-smoke.json` |

页面截图保存在各 smoke 记录旁的 `hub.png`、`wallpaper.png`、`widget.png`；已实际打开核对。首次截图发现 Qt 顶部工具条分配过高，已限定高度并重新验证。

## 交付

- 混音开发运行目录：`build/muse-qt/apps/muse/Release/`。
- 分轨开发运行目录：`build/muse-qt-stems/apps/muse/Release/`；本次沿用已有 LowLatency 模型包。
- 独立 ZIP：`build/dist/muse-windows-x64-mix-a63b810ecb5c-20261126-110024253.zip`，173,124,008 bytes。
- 构建、smoke、部署、下载元数据、命令/输入/原始输出/退出状态均保存在 `build/qt-migration/`；该目录为本机证据，不随 Git 提交。
- 完整源代码差异：`build/qt-migration/migration.patch`；最终源码清单：`build/qt-migration/final-source-manifest.json`。

| 版本 | SHA256 |
| --- | --- |
| 原版 EXE | `af4f409ee7d51aaf95f5320f3a1516495f8ba7cbefcd01fa5747698f6f9e9572` |
| 交付 ZIP 内 EXE | `81d87dac01eb93a2a752504e53cc35d359dde73881d181f627bdbdd5be45ae5c` |
| 交付 ZIP | `eab2807221eb2bfec421605d5dc4e40b395b3f3bf12ec49c331e0035642658c1` |

## 故障与修复记录

1. aqtinstall 3.3.0 不识别新的仓库布局，随后改按官方 Updates.xml 获取二进制，核对官方 SHA1，并保存 SHA256。主站镜像下载超时后使用镜像下载，仍以官方校验值验真。
2. 旧 WebEngine 6.12.0 构建与 Qt 6.12.1 存在 `QAccessibleInterface` 导入符号不匹配，首次运行报 `0xc0000139`。更换为兼容的 6.140.0 Extension，并精确固定 CMake 版本后通过。
3. 部署工具自动选入未使用的定位插件，产生 Qt6SerialPort 依赖；产品部署显式排除 `position` / `qmltooling` 插件类型，保留实际 WebEngine 所需的库。
4. `chrome://credits` 不提供可用导出页，未把失败内容当作第三方声明。最终使用同一 Extension 构建的官方 documentation ZIP，保留全部 125 个第三方/许可页面及来源校验值。
5. 官方声明页的长文件名导致 Windows 解压路径超长；仅缩短文件名和对应本地链接，保留许可/版权正文，并保存原始文件名及 SHA256。最终中文路径解压检查通过。

## 恢复方法

原始源码和运行文件位于 `build/qt-migration/baseline/`，校验清单位于 `original-manifest.json`。执行：

```powershell
& E:/Github/SpectrumEngine/build/qt-migration/Restore-Original.ps1 -Destination E:/Github/SpectrumEngine/build/qt-migration/my-original-copy
```

脚本要求新的目标目录，逐文件核对原始及复制结果的 SHA256；不删除新增文件、不覆盖当前工作树、不改用户设置。原版可从恢复副本的 `runtime/muse.exe` 运行。已在单独 `restore-check/` 副本实际执行；最终 Qt 产物保留供检查。

## 尚未验证

- 真实鼠标拖拽、双击工具栏及尺寸交互仍需人工验收：本次 CUA 窗口列表未暴露测试 Qt 窗口；程序化位置移动、保存、重启回读和工具栏调用不冒充实际输入测试。
- Explorer 重启、睡眠恢复、多屏与混合 DPI，参见 [#13](https://github.com/Italink/muse/issues/13)。旧 Win32 坐标与 Qt logical coordinates 在不同 DPI 下仍需检查。
- 本次 Stems 实测仅覆盖 LowLatency / DirectML，未覆盖所有预设、设备、长时间稳定性和物理端到端延迟。
- 实际 Windows 媒体元信息已显示；歌词来源与逐行同步未完成完整播放器矩阵验收。
- ZIP 是本机预览交付，尚未签名、公网发布，也未宣称完成所有平台支持或正式发布合规审计。
