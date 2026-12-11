# muse 接下来值得做什么

核查日期：2026-12-03。对象是 Windows 上给普通用户运行的 **muse Qt 宿主**，不是功能更全的 Algorithm Console。依据当前工作树（基线 `17211bf`）、项目 Issues 和下文链接的一手资料。以下的优先级是产品判断，不是来自用户调研的需求排名；竞品文档只用来验证某种交互已有先例。

**发布前先解决「挂件没画出来，检查却全绿」；新功能先做「把朋友发来的作品用起来」，再做「放心让它常驻」。** 最值得押注的特色，则是让一张壁纸中的不同元素听不同的声部。相比之下，再增一排频谱参数或先建在线商城，都不能替代这些事。

## 发布门槛：挂件能画出来，或给人一个可用的替代

本次用已有 Qt 6.12.1 预览构建，不重新编译，以独立数据目录、同一段 [tone.ogg](../../tests/fixtures/tone.ogg) 运行 `--smoke --preview --audio-file … --data-dir … --report …`。未挂桌面，不修改正在使用的配置。二进制为 `build/muse-qt-mcp/apps/muse/Release/muse.exe`，SHA256 `0D7EB3BF2E01F43F3BC2A32C1232398AE3A1BFBB6C57B9830D36D541EE59D635`。

| 本机对照（仅该进程） | 观察 |
| --- | --- |
| 默认图形路径 | 25.497 秒，退出 1，壁纸音频与设置检查通过，停在挂件检查的 step 3；stderr 出现 D3D11 device removed `0x887A0006`。[报告](../../build/research/muse-audit-4feb0585/report.json) · [stderr](../../build/research/muse-audit-4feb0585/stderr.txt) |
| `QTWEBENGINE_CHROMIUM_FLAGS=--use-gl=angle --use-angle=warp` | 报告停在 step 0，报告内退出码为 1，进程最终状态为 -2147483645；这组参数没有解决问题。[报告](../../build/research/muse-audit-software-9f2a19c2/report.json) · [stderr](../../build/research/muse-audit-software-9f2a19c2/stderr.txt) |
| `QTWEBENGINE_CHROMIUM_FLAGS=--disable-gpu` | 2.074 秒，退出 0，六项检查通过；然而同期[挂件截图](../../build/research/muse-audit-nogpu-2f5b28c0/widget.png)只显示 **Error: WebGL 2 is unavailable**，没有频谱。[报告](../../build/research/muse-audit-nogpu-2f5b28c0/report.json) · [stderr](../../build/research/muse-audit-nogpu-2f5b28c0/stderr.txt) |

表内报告和截图是本机 `build/` 产物，不随源码分发。这不是所有显卡都有问题的证据，也不是建议用户禁用 GPU。[现有集成 Smoke](../../apps/muse/App.cpp#L953-L965) 在这一步看频带数组长度和主题，而非输出像素；[独立 GPU 测试](../../apps/muse/tests/WidgetGpuProbe.js) 已有像素断言。原 [#28](https://github.com/Italink/muse/issues/28) 明确要求无硬件时报告，不把软件效果冒充硬件绘制。

**建议：** 保留默认 WebGL2 辉光；初始化失败或上下文丢失时，由 Hub 显示原因，并可一键切到明确标注的「兼容频谱（无辉光）」；新兼容样式不伪造 GPU 成功。验收用同一段音频和静音对照，证明实际挂件窗口内的频谱区域随信号变化，再将“完整效果／兼容模式／不可用”分别计入集成测试。先解决这条确定的失败路径，再谈覆盖更多硬件。

## 第一优先：让分享的作品能直接用

现在作者能双击 HTML 预览，Agent 也能安装、更新、重载和截图。断点在接收者：不使用 Agent 的人要找对 `%LOCALAPPDATA%` 下的子目录，复制完整作品，退出托盘再启动。名为「Hub 导入」的 [#14](https://github.com/Italink/muse/issues/14) 验收的正是**复制后发现**，不是 Hub 内的文件选择器。[普通用户操作](../muse-preview-readme.md#手动复制目录) · [MCP 安装与刷新](../../apps/muse/App.cpp#L265-L278)

**最小交付：** Hub 提供「导入本地作品」；先支持选择完整文件夹，展示名称、类型、缩略图和 ID 冲突，再由用户决定安装或替换；不用重启，安装也不自动改掉当前桌面。第二步再接分享 ZIP 的拖放和导出。复用已有的暂存、校验、备份和失败恢复逻辑，不让内容页面获得写文件能力。现有 MCP 安装对解码文件总量限制为 6 MiB；后续接较大视频包时，本地导入应单独定上限，不是放宽 MCP 网络请求。[包写入实现](../../apps/muse/PackageWriter.cpp#L48-L102) · [控制边界 ADR](../adr/0007-in-process-agent-mcp.md) · [Lively 作者对可分享 ZIP 的说明](https://github.com/lively-community/lively/blob/554bd7311b26953756ae9d11e5fe40c9d87f30bc/README.md)

**第一个可用的例子就在仓库里。** [雨夜唱片店](../../wallpapers/rain-glass/README.md)把频谱做成橱窗灯条，还会陈列当前唱片。该目录本次清点为 26 个文件、3,807,222 字节；常规构建与打包清单显式列出的是 `spectrum-bars` 和挂件 `now-playing`，没有列入它。建议把它随包提供或作为官方精选的首个可导入作品，不必先做商店，也不必先做新作品。[部署清单](../../apps/muse/CMakeLists.txt#L63-L66) · [打包源码清单](../../tools/package-muse.ps1#L28-L35)

验收：让第一次使用 muse 的人从一个共享文件夹或第二阶段的 ZIP 开始，不看路径说明、不启用 Agent，完成「预览 → 应用 → 调参」；再提供同 ID 的有效更新和一个无效包，当前作品不能因失败而丢失。

## 第二优先：让常驻可控，而不只是让示例跑得快

参考壁纸**已有** 30/60 FPS、像素倍率和静音时停止实际重绘。宿主则以约 16 ms 的定时器取最新状态；壁纸已挂载便满足其可见条件，托盘目前提供打开、设置、主题和退出。该路径看不到按全屏应用或电源状态暂停的策略。这是控制范围的缺口，**不是已经测出耗电异常**。[参考包的性能策略](../../wallpapers/README.md#低依赖创作与预览) · [宿主启动](../../apps/muse/App.cpp#L125-L134) · [分发循环](../../apps/muse/App.cpp#L996-L1022) · [托盘](../../apps/muse/App.cpp#L340-L353)；对照：[Lively 的全屏及电池策略](https://github.com/lively-community/lively/wiki/Performance)。

**最小交付：** 托盘「暂停／恢复」及「全屏时自动暂停」；暂停时说明原因，回到桌面后继续原壁纸。再考虑锁屏、电池和低动态模式。区分壁纸与仍可见的挂件：暂停壁纸不应把用户钉住的频谱挂件也冻住；没有消费者才停止不必要的 Stems 推理。验收要比较同一机器同一作品在播放、全屏暂停、恢复三段的实际绘制帧、CPU/GPU 和推理计数，不以“没发 Bridge 消息”代替“页面停止绘制”。[现有诊断字段](../../apps/muse/AudioRuntime.cpp#L159-L171) · [仍缺低配置实测的 #14](https://github.com/Italink/muse/issues/14)

## 第三优先：让人知道「为什么没跟着音乐动」

用户把音乐输出到 USB 耳机、会议声留在扬声器时，需要选择**听哪台设备**。SDK 已有端点枚举、指定输出、麦克风和混合输入；普通 Hub 只给「系统输出／混合采集」两项，宿主启动时未带设备 ID。Hub 已有采集错误提示，但首页无错误时就显示「音频输入就绪」；这不能让人区分“连上了但没信号”和“设备选错”。[SDK 接口](../../include/spectrum/Session.h#L27-L56) · [宿主音源](../../apps/muse/AudioRuntime.cpp#L17-L30) · [Hub 选项](../../apps/muse/hub/index.html#L99-L111) · [状态呈现](../../apps/muse/hub/hub.js#L468-L480)

**最小交付：** 保留「跟随系统默认」，增加按名称选择输出、混合模式下选择输入，加一个可见的实时电平和「未检测到声音／设备已断开／正在准备分轨」状态。验收用两路实际端点：只有所选端点播放时电平才应升起；拔出后提示等待，重插后恢复；全程不更改 Windows 的默认设备。暂不做按播放器进程采集，也不把选择歌名来源偷换成选择声音来源：Media Session 与 Audio Stream 本来就可能来自不同应用。[媒体会话边界 ADR](../adr/0004-media-session-independent-of-audio-stream.md)

## 最有辨识度的实验：一张作品同时听两个声部

**例子：鼓点让灯闪，人声让玻璃上的雾亮起来。** 引擎已经支持按 Stem 和 Analysis Feature 订阅，而且独立的 [Wallpaper 实验](../../examples/wallpaper/README.md#声部与画面) 做过四路分别驱动画面。正式 Qt 宿主却只为当前选择的声部建立一个 reader，把同一份音频快照发给壁纸和挂件。这不是“缺少分轨”，而是**创作者的包不能同时取得两路独立控制量**。[SDK reader](../../include/spectrum/Stems.h#L94-L107) · [选中单路](../../apps/muse/AudioRuntime.cpp#L63-L109) · [分发同帧](../../apps/muse/App.cpp#L1013-L1021) · [生产 Bridge 契约](../../wallpapers/README.md#web-bridge-v1)

**先做一张演示包，不先做节点编辑器。** 让包可选声明「鼓的音头 + 人声电平」，一套推理按需提供两路特征；无模型或预热时走明确的静态／混音退化，不把混音标作人声。验收先用独立控制序列证明两处画面不会绑反，再用真实分轨版观察音乐表现和推理负载。若用户看不出两路比一份混音更有表达力，就不扩展到任意路数或可视化编辑器。[已有实验的路由与验证方法](../../examples/wallpaper/README.md#验证)

## 可以排在后面

| 候选 | 何时值得做 | 边界与证据 |
| --- | --- | --- |
| 命名桌面组合 | 用户已调出两套想反复切换的桌面时，先提供本地「保存当前组合／切换」 | 不是再做“记住设置”：当前已保存选中壁纸、包参数、启用挂件和位置。新增的是能在「工作」「听歌」间切换；先不做定时和云同步。[状态持久化](../../apps/muse/App.cpp#L621-L665) · [Rainmeter Layouts](https://docs.rainmeter.net/manual/user-interface/manage/#LayoutsTab) |
| 多屏壁纸 | 先验证主屏恢复，再让用户指定**哪一块屏**显示；真实需求确认后再做每屏独立或跨屏 | 监听显示器增减、校正挂件位置并不等于支持多屏壁纸布局；当前壁纸使用 `SM_CXSCREEN/SM_CYSCREEN` 即主屏分辨率。按两块不同 DPI 的屏、拔插、睡眠与 Explorer 重启来验收。[挂载实现](../../apps/muse/platform/windows/DesktopHost.cpp#L51-L59) · [Microsoft 对这两个指标的定义](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getsystemmetrics) · [主屏预览范围 #15](https://github.com/Italink/muse/issues/15) · [现宿主的验收缺口](../../apps/muse/README.md#验证与预览) |

**暂缓在线市场、云同步和另一轮逐项加参数。** 先看普通人能否导入作品、找对声音、愿意让它在游戏或办公时留着；再看作者能否用两路 Stem 做出单路频谱做不到的效果。原路线也把在线市场列为当时范围外，主屏恢复与低配置验证优先于多屏编排。[原始路线 #12](https://github.com/Italink/muse/issues/12) · [恢复验收 #13](https://github.com/Italink/muse/issues/13)
