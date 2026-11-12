# 正式引擎交付验证

日期：2026-11-12；环境为本机 Windows x64、MSVC 2022、Release、源码构建 Qt 6.13.0-alpha1。结果用于说明本轮实际覆盖，不将窗跨度当作端到端延迟。

## 效果保留与行为

| 检查 | 结果 |
| --- | --- |
| 独立原型 oracle 的 345 个 hop，对照默认正式分析器 | 逐频带最大差 0 |
| 同一参考音乐完整 5009 帧、64 个频带 | 时间和柱高最大差均为 0 |
| 任意 PCM 分块、反相 stereo、reset、静音收敛及无效输入 | CTest 通过 |
| WAV/MF、内置 mono Vorbis fixture、截断文件、暂停/恢复、片段、循环与快速取消 | CTest 通过 |
| Qt 启动退出、真实 Ogg 文件无声预览、输出捕获及空文件选择状态 | 快照与状态检查通过 |
| 6 个 active 输出的显式选择、默认解析、无效 ID 后恢复 | 真实公共会话检查通过 |
| 最长窗压力配置的捕获取消 | 最终检查 stop 约 5.04 ms |
| 不依赖 Qt 的单独库构建、安装及独立 CMake consumer | 通过 |
| ZIP 解压到含空格路径、清除 Qt PATH、中文音频路径，Windows/offscreen 运行 | 通过 |
| 发布包 manifest 逐文件 SHA256、对应源码及音乐排除 | 通过 |

普通测试命令：`ctest --test-dir build/windows-msvc-release --output-on-failure`。普通测试不依赖用户音乐或可用声卡。Qt offscreen 插件存在时启用窗口启动检查；真实设备检查通过 `SpectrumEngineCheck` 显式运行。

完整参考回归使用原有 Media Foundation 解码到 float PCM，再逐 hop 提交给正式公共分析器，和确认的原型快照比较；PCM 和结果只保留在 ignored 缓存，不提交用户素材。

## 性能与持续运行

以下基准通过正式 PCM 接口处理 30 秒确定性立体声音频，只运行确认方案的必要依赖。RTF 为耗时 / 音频时长，越低越快；测试输入的合成时间不计入分析耗时。

| 采样率 | 30 秒分析耗时 | RTF | hop P95 | hop 最大值 |
| --- | --- | --- | --- | --- |
| 44100 Hz | 1.441 s | 0.0480 | 0.284 ms | 0.493 ms |
| 48000 Hz | 1.662 s | 0.0554 | 0.307 ms | 0.457 ms |

本机结果约为实时速度的 18–21 倍；它不是其他 CPU、八声道或极端参数下的实时承诺。

最终公共会话持续捕获 300 秒，累计 CPU 时间约 19.53 秒。进程 private memory 从约 3.02 MiB 开始，采样峰值约 3.38 MiB，停止后约 2.87 MiB；本次未观察到持续增长。期间有设备 packet discontinuity，分析历史按契约重建，捕获继续推进且未返回运行错误。系统播放声出现时采集得到非零谱体，最大柱高约 0.335。

持续检查发现并修复静音时钟问题：原来按固定 10 ms 补零，在实际约 2.015 秒内只推进 1.312 秒。现在按单调时钟的真实间隔补齐静音，约 2.014 秒墙钟对应 2.016 秒分析时间；`SpectrumEngineCheck --clock` 保留复查入口。该修正只作用于无 packet 的捕获入口，不改变相同 PCM 的确认输出。

## 审查与交付

| 阶段 | Standards | Spec |
| --- | --- | --- |
| 公共分析器 | 无阻塞发现 | 极低频参数溢出已增加失败回归并修复 |
| 会话与 Qt | 空文件选择保留旧捕获及快照漏 UI 错误已修复 | drain 积压时不可取消已增加逐 packet 检查 |
| SDK 与发布支持 | 无阻塞发现 | 无阻塞发现 |

SDK 安装提供公共头文件、静态库和可传递依赖的 CMake target。发布包包含 Qt Windows/offscreen 插件、app-local MSVC runtime、依赖授权和项目对应源码，保留 manifest 与 SHA256。使用 [package.ps1](../../tools/package.ps1) 重建；本机路径、测试日志和快照保存在 `build/workflow/production-engine/`，发布产物在 `build/dist/`。

真实硬件拔插、修改 Windows 默认输出设置及端到端音画延迟未在本轮执行；自动重连逻辑已接入，本机覆盖显式切换、默认设备解析和错误恢复。本轮不创建外部 Release，不 push 或 merge。
