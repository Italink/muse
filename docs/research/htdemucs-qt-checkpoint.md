# HT-Demucs Qt 四轨分离留档

日期：2026-11-15。用户确认当前分轨可视化效果可以接受，但持续 GPU 开销过高，要求保留这版并研究轻量方案。本版定位为高负载效果参照，不作为中低端机器的默认方案。

## 保存位置

- 独立 Git checkpoint：`codex/archive-htdemucs-qt-20261115`。
- checkpoint 的 parent：`2e41fdcab25e9451d6a9a8d59e766eff30df1db2`。
- 本机归档目录：`build/archive/htdemucs-qt-20261115/`。
- 归档包含分轨相关源码 overlay、当时的 Qt runtime、原模型权重、依赖版本、原始 Git diff 和 SHA256 manifest；压缩包位于该目录中的 `htdemucs-qt-checkpoint.zip`。

checkpoint 只收录本轮四轨功能、PCM reader、相关测试与研究记录；Web 可视化等其他工作不纳入。创建 checkpoint 使用独立临时 index，当前分支和原 index 保留。

源码恢复以 checkpoint 分支为准，目录内 `manifest.json` 记录实际 commit、逐文件 hash 和权重 hash。runtime 与模型副本留在 ignored 的 `build/` 中，未将大文件加入 Git。归档不复制完整 Python / PyTorch 安装及生成的编译缓存；GUI 分轨仍需要已配置的 CUDA Python 环境。

## 此版本的能力

- Qt 的“实时四轨分离”页读取同一个 AudioSession 的实际 PCM，支持系统输出、麦克风与按播放位置推进的文件输入。
- HT-Demucs 估计 `vocals / drums / bass / other`，另保留对应 mixture；每轨提供频谱、原始 RMS、Onset / Accent。
- worker 使用 3.9 s 历史 context、44.1 kHz stereo、1024-sample hop 和 FP32 `torch.compile`。单声道复制成 stereo，多声道输入暂不进入分轨。
- 算法延迟选项为约 23 / 93 / 186 ms，它们改变输出读取位置，没有改变模型本体的推理频率。
- Python worker 与 Qt 之间使用二进制 PCM 协议。引擎提供单消费者、有界 PCM reader；worker 有约 120 ms 输入队列，Qt 对发送缓冲和过期结果另有限制。
- 系统输入切换、PCM 缺口和配置重置会重新积累模型 context，避免跨流残留。准备状态、推理耗时、相对输入落后量及丢弃量可在页面查看。
- 文件输入支持独听分轨；系统输出与麦克风采用录制调试，避免试听声重新进入 Loopback / 输入。
- 可录制四轨加 mixture 的同起点 float WAV，并保存事件与源音频时间；断流和 epoch 切换拆成新的录音段。

最近的 UI 修复也包含在 checkpoint 中：四轨柱图区使用剩余可用高度；上方柱数、频段、显示增益、电平适应、峰宽、幅度曲线、谷底及变窗参数统一作用于各轨分析器，取消原有固定 32 柱与强制关闭 adapt 的设置。

## 已知成本与证据边界

前一轮[文件流式模拟](realtime-source-rhythm-trial.md)中，RTX 5090 D 上 3.9 s context 的 21 s 音频处理耗时为 12.73 s，RTF 约 0.606；模型 forward p50 / p99 约为 13.36 / 17.80 ms。该数据表示吞吐可追上输入，不代表低 GPU 利用率、低功耗或低端设备兼容。

当前 hop 对应约 `44100 / 1024 = 43.07` 次推理/秒。每次重新处理 3.9 s 历史，折合每秒反复送入约 168 s 的输入 context；这是输入窗口总量的推导，不是 MACs、GPU 利用率或能耗测量。网络并未改成可以复用隐状态的 causal 小模型，缩短输出延迟也不会消除历史重算。

用户在真实客户端使用中报告 GPU 占用接近满载。这一反馈是本次停止把该方案作为主方向的原因。既有离线 / unpaced RTF 结果不能覆盖真实桌面上的 GPU 调度、其他应用竞争及持续运行体验。

首次图编译和预热可能较长；普通双击启动还需准备 MSVC / Triton 环境。worker 内包含对无控制台 MSVC 输出编码的兼容处理。当前 checkpoint 不承诺任意 Python / PyTorch / Triton 版本组合均可使用。

留档时依据用户已看过的实现和既有记录，没有重新运行 benchmark。随后用户明确要求持续验证优化六小时；新实验另记于 [Native 六小时验证](native-stems-overnight.md)，不修改本 checkpoint 的历史实现。

## 启动与依赖

checkpoint 对应程序的启动参数：

```powershell
& .\build\windows-msvc-release\demo\qtdemo\QtDemo.exe --stems --bands 160 --stem-latency 23
```

归档 runtime 保留同一程序及 Qt DLL / plugins，可从归档目录启动；归档版 GPU 分轨默认仍复用 `build/research/realtime-source-rhythm/venv/` 和相应 cache，Python 路径可在归档版分轨页选择。工作区中的同名程序可能已更新为后续 Native 实现，以归档目录和 checkpoint 分支为历史参照。

本机已使用：Windows x64、RTX 5090 D、Python 3.14.7、PyTorch `2.11.0+cu130`、Demucs `4.1.0`、Triton Windows `3.6.0.post26`、NumPy 和 python-soxr。确切版本以归档 `environment.json` 为准。

模型为 `htdemucs` / `955717e8-8726e21a.th`，SHA256：

```text
8726e21a993978c7ba086d3872e7608d7d5bfca646ca4aca459ffda844faa8b4
```

## 关键文件

- [Qt 分轨面板](../../examples/algorithmconsole/stems/StemPanel.cpp)
- [旧 GPU worker 研究副本](https://github.com/Italink/muse/blob/34f108f0e70aae9a09e82a3da04addaf37b7927e/docs/research/experiments/legacy-htdemucs-worker.py)（checkpoint 内原路径仍为 `demo/qtdemo/stems/worker.py`）
- [Qt 参数联动](../../examples/algorithmconsole/ExampleWidget.cpp)
- [PCM reader 公共类型](../../include/spectrum/Pcm.h)
- [有界 PCM exchange](../../engine/muse/private/PcmExchangePrivate.h)
- [原始方案调研](realtime-source-rhythm-separation.md)
- [本机试跑及试听](realtime-source-rhythm-trial.md)

后续方案的取舍另记为研究笔记；本 checkpoint 的代码保持可供对照的状态。
