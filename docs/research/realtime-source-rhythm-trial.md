# HT-Demucs 实时四轨分离：本机试跑

日期：2026-11-15。接续[方案调研](realtime-source-rhythm-separation.md)，实际运行作者的 `mss_streaming + HT-Demucs`，保留四轨试听与节奏控制曲线。

## 结果

**四轨音频已生成。RTX 5090 D 上，3.9 s 历史 context 配合 `torch.compile`，预热后的流式模拟可以追上输入；默认 7.8 s context 在本轮对照中不能追上。** 本次没有接入 WASAPI，也没有测音频输入到画面显示的端到端延迟。

测试使用此前缓存的黄龄《琵琶行》104–125 s 片段：21 s、44.1 kHz、stereo。两组使用相同 checkpoint、FP32 与 `torch.set_float32_matmul_precision("high")`；3.9 s 配置仅缩短输入 context，没有重训模型。桌面仍正常运行，结果不是独占 GPU 的硬实时保证。

| 预热后流式模拟 | 默认 context 7.8 s | 缩短 context 3.9 s |
|---|---:|---:|
| 处理 21 s 音频的墙钟时间 | 25.44 s | **12.73 s** |
| 总吞吐 RTF | 1.211 | **0.606** |
| 模型 forward p50 | 24.52 ms | **13.36 ms** |
| 模型 forward p95 | 37.69 ms | **16.58 ms** |
| 模型 forward p99 | 41.88 ms | **17.80 ms** |
| 模型 forward 最大值 | 47.89 ms | 26.94 ms |
| forward 超过 23.22 ms hop 的次数 | 538 / 912 | **1 / 912** |

912 次 forward 包含片尾 flush。总吞吐时间包含窗口整理、三个 latency readout 和输出复制；forward 分位数及超时计数只统计模型调用，不是完整 callback 的 deadline 统计。两者都不含真实音频采集、播放与绘制。

同一轮 3.9 s 固定帧 benchmark 中，eager p50 为 32.40 ms，compiled p50 为 14.62 ms；50 次 compiled forward 均未超过 hop。完整 21 s 流式模拟仍有一次超时，因此这里只确认平均吞吐有余量，尚未验证 live queue 的长期稳定性。

## 试听与调试

- 推荐先听 [3.9 s context 的四轨结果](http://127.0.0.1:8796/trial-warm/review.html)，本地文件为 [review.html](../../build/research/realtime-source-rhythm/trial-warm/review.html)。
- 默认配置对照为 [7.8 s context](http://127.0.0.1:8796/trial-default-warm/review.html)。
- 每页提供原 mixture、vocals、drums、bass、other、四轨求和的重建混音，以及 `mixture - sum(stems)` 的 Residual。
- 可切换 23.22 / 92.88 / 185.76 ms 三档 algorithmic latency，与同一 context 的 offline overlap-add reference 对照。Offline reference 是模型估计，不是 ground truth。
- 音轨按源音频时间对齐，切轨和切 latency 时保留位置；试听不会体现推理结果实际到达前的等待。
- 每页所有音轨共用一个防 clipping gain，保留相对强弱；两页的 `encoding_gain` 分别记录在结果中。RMS 曲线使用 10 ms 更新和统一纵轴，不按各轨单独拉满。

应重点试听人声中的鼓/拨弦残留、bass 与 kick 的串扰，以及 23 ms 档是否出现更明显的分离伪影。该片段没有真实分轨 ground truth，本次没有把四条不同曲线或较低 Residual 当成分离准确率，也没有计算 SDR。

## 启动与验证

首次尝试需要补齐 Windows 的 MSVC 开发环境和 Triton；使用 `PYTHONUTF8=1` 避免工具链输出的编码错误。首次成功的默认模型 compile/warmup/benchmark 阶段耗时约 138 s，这不是每 hop 耗时。

早期 3.9 s 试跑还遇到一次约 5.38 s 的运行期图准备。后续将 benchmark 输入与实际路径的 inference tensor 创建方式统一，并在正式计时前用 0.5 s 的零输入预热完整 streaming 路径。最终短 context 试跑的该路径预热耗时 0.44 s；缓存复用后的编译、warmup 与固定帧 benchmark 阶段合计约 12.35 s。worker 应准备完成后再进入 ready 状态，不能把这些启动等待藏进事件时间回填。

实际检查包括：

1. 两组各 25 个唯一 WAV 均能解码，长度都是 926100 sample frames，保持 stereo / 44.1 kHz，数值有限，编码后没有 clipping。
2. 把 1 s 输入前缀与追加完整后续音频后的已可用输出比较，三档 latency 的最大绝对差约 `1.19e-7`。这是前缀一致性的抽查，不是对任意模型的因果性形式证明。
3. 3.9 s compiled 与 eager 在同一输入窗口上的相对 RMS 差约 `0.0003015`，最大绝对差约 `0.0003691`；该比较只检查编译数值差异。
4. 浏览器验证了音频加载、播放、时间轴跳转，以及快速连续切轨/切 latency 后保留位置。试听 server 支持 HTTP Range，避免音频时间轴不能跳转。

## 复现与文件

作者源码固定为 `dylansechet/mss_streaming@2f8ab68714dec929d5bb6a9456c230d7d4d5cb05`，保存在 ignored 的 `build/research/realtime-source-rhythm/upstream/`。使用原 `htdemucs` checkpoint `955717e8-8726e21a.th`，SHA256 为 `8726e21a993978c7ba086d3872e7608d7d5bfca646ca4aca459ffda844faa8b4`。

运行环境为 Windows、RTX 5090 D、Python 3.14.7、PyTorch `2.11.0+cu130`、Demucs `4.1.0`、Triton Windows `3.6.0.post26`。项目内 venv 复用已安装的 PyTorch，未修改全局 Python 包。

在仓库根目录、已初始化的 x64 Native Tools 环境中执行：

```bat
set PYTHONUTF8=1
set VSLANG=1033
build\research\realtime-source-rhythm\venv\Scripts\python.exe -X utf8 -u docs\research\experiments\mss-streaming-trial.py --compile --context 3.9 --output build\research\realtime-source-rhythm\trial-warm
```

去掉 `--context 3.9` 可复现默认 context，另选 output 目录保留对照。脚本默认使用现有缓存片段；其他 stereo / 44.1 kHz WAV 可用 `--input`、`--title`、`--offset` 指定。`--benchmark-only` 只执行固定帧 benchmark。

启动试听 server：

```bat
build\research\realtime-source-rhythm\venv\Scripts\python.exe docs\research\experiments\mss-review-server.py --directory build\research\realtime-source-rhythm --port 8796
```

- [试跑脚本](experiments/mss-streaming-trial.py)
- [支持 HTTP Range 的本地试听 server](experiments/mss-review-server.py)
- [精简实测数据](experiments/mss-streaming-trial-results.json)
- [完整短 context 日志与数据](../../build/research/realtime-source-rhythm/trial-warm/results.json)
- [完整默认 context 日志与数据](../../build/research/realtime-source-rhythm/trial-default-warm/results.json)

音频、模型权重、venv、编译缓存和 HTML 均留在 ignored 的 `build/` 中。正式引擎和公共 API 未改动。后续接入 live PCM 时，还需要验证持续采集、queue age、超时恢复、切流 reset 和分轨试听的反馈隔离。
