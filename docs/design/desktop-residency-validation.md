# 全屏暂停与登录启动：验证记录

2026-12-03，Windows 11 x64（26200.9711），Qt 6.12.1，Release 混音构建。按 [#34](https://github.com/Italink/muse/issues/34) → [#35](https://github.com/Italink/muse/issues/35) 顺序实现。审查基线为 `17211bf`，实现与审查修正截至 `e442960`。测试实例采用独立数据目录；注册测试在临时 HKCU 子树进行，不写入当前用户真正的启动项。

## 已验证

| 场景 | 观察与限制 |
| --- | --- |
| 壁纸暂停 | 在真实 WebEngine 壁纸窗口用持续绘制的 Canvas 记录帧。一次 613 ms 的暂停中实际绘制 0 次，保留帧截图不变；同期可见挂件根据非零音频数据绘制 34 次。恢复后的第一份非零音频帧不早于挂件正接收的帧，并非补发历史队列。音频来自无声循环的测试文件。 |
| 全屏优先级 | 原生测试窗口在最大化、全屏、恢复间切换，验证自动暂停／恢复、手动暂停优先、同一次全屏手动恢复后不再暂停、下次全屏重新生效。另以保留 maximize 位并移除边框的原生窗口重放浏览器切换，先观察到漏判，再修复并通过。测试注入的是被观察的前台窗口，真实使用时用 Windows 前台窗口；未强抢用户焦点或启动实际游戏。多显示器分支仅在有第二台显示器时执行。 |
| Hub 与托盘 | 两种 DPI 的真实托盘菜单可操作。Hub 开关变更后写入用户配置；关闭全屏自动暂停时，手动暂停仍可用。 |
| 登录启动项 | Hub 首次不开启；开启后，临时 HKCU 子树中写入带引号的程序路径及登录启动参数。显式指定的数据目录随启动命令保留。发现 Windows 已禁用已登记的启动项时，Hub 提示原因，不覆盖系统选择；关闭开关只移除 muse 自己的登记。 |
| 登录启动入口与单实例 | 以最终 EXE、独立数据目录和 `--login-start --preview` 运行；通过原生窗口检查以及 MCP 就绪状态确认上次的壁纸和挂件已恢复，未显示 Hub 或观察到该实例获取前台焦点。重复登录启动不唤出 Hub，手动运行唤出原实例。此处未挂载桌面，也没有执行真实注销。 |

## 复测与证据

最终版本完整 CTest：32/32 通过，耗时 82.00 秒，退出码 0。该次全量回归的暂停观测为 624 ms、壁纸绘制 0 次、挂件音频绘制 35 次。

从仓库根目录，在 Visual Studio Developer PowerShell x64 中执行：

```powershell
./tools/build-muse.ps1 -QtRoot E:/Qt/6.12.1/msvc2022_64 -BuildDirectory build/muse-residency -EnableTests
ctest --test-dir build/muse-residency -V -R '^(muse\.wallpaper\.playback|muse\.app\.(login|menus\..*))$'
ctest --test-dir build/muse-residency --output-on-failure
```

- 本机 [浏览器全屏修复前](../../build/residency-qa/browser-red.log)／[修复后](../../build/residency-qa/browser-green.log)、[登录命令验证](../../build/residency-qa/resume-final.log) 和[交付版本完整 CTest](../../build/residency-qa/ctest-delivery-console.log) 保存在忽略的构建目录，不随源码分发。较早的一次完整运行中 `muse.widget.scene` 的透明中心像素断言失败过，保留[当时日志](../../build/residency-qa/ctest-console.log)，未放宽该断言。
- 本机最终 EXE SHA256：`93C15E6E28AA418311642C40F19C21BA3C95308BEAF84B71647568A67EC93951`。输入 `tests/fixtures/tone.ogg` SHA256：`7EDB6D35DA4D2BC0D9226582B6A6B2C9B24A27E56AC1025C888C8C9E1DB3FEFF`。
- 用 `git diff 17211bf...e442960` 查看此次代码差异。撤销功能前，先在 Hub 关闭开机自启并退出 muse。需要回退源码时，在干净工作树按逆序 revert `e442960`、`5bb3d1d`、`0c6a732`、`5417471`，不覆盖其他未提交工作。

## 尚待真实桌面验收

一个保守边界：若工作区恰好等于整屏，且 muse 第一次看到的窗口已经无边框并带最大化标志，系统给出的形状可能与普通最大化完全相同。此时不擅自判为全屏，仍可用托盘手动暂停。

1. 在有两台显示器的机器播放实际音乐，仅另一屏全屏时壁纸应继续绘制；壁纸所在屏全屏时自动暂停。暂停期间切歌或拖动，恢复后核对第一句歌词和播放器的当前位置，音乐不中断。
2. 在可以安全注销的 Windows 测试账户，保留一个已启用挂件，开启「开机自启」后注销并重新登录。观察实际桌面壁纸、挂件和托盘，确认 Hub 未抢焦点，再手动打开 muse 并核对只有一个实例。
3. 关闭开机自启，再注销并登录；确认没有 muse 进程或托盘图标，手动启动仍正常。以上两次登录未在当前工作会话中执行，不以登记项或模拟启动替代。
