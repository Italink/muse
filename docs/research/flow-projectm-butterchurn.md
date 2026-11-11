# projectM / Butterchurn：谱体变化、几何变形与图像流动

核查日期：2026-11-12。研究对象是频谱本体的节奏流动，不使用当前曲目的频点、BPM 或画面时刻调参。本文只记录一手源码及其推导，不修改算法，也不把 Milkdrop preset 的机制归因为用户提供的 AE 视频。

## 1. 维护状态与证据范围

| 仓库 | 固定源码版本 | 核查到的活动 | 解释 |
|---|---|---|---|
| projectM | `eae22de40144ee8ded92f3c04b93a4c2f82adcc0` | HEAD 为 2026-10-13，优化 Milkdrop shader 的 sampler / texsize 声明扫描；2026-10-06 发布 v4.1.8；仓库未归档 | 有近期渲染实现维护，可作为活跃实现研究 |
| Butterchurn | `fbac2f6bab62fd9c6a50ebbeb29359c5eb05903e` | HEAD 为 2026-04-19，增加 Docker 视觉测试并升级 Node；2025-07-12 的 `63393e1` 修改 renderer / canvas 的 GPU 使用；仓库未归档 | 2026 年维护活动主要是测试与环境，不能据此声称近期改进了 DSP 或流动算法 |
| butterchurn-presets | `c10e2616762f262de898e5d4c1f162a3e01340c1` | 固定实际 preset 文件 | 用来核对具体方程，不根据 preset 数量推断算法质量 |

projectM 的 release 页面实际跳转至 **v4.1.8**，页面记录时间为 `2026-10-06T09:01:03Z`。Butterchurn 的 GitHub releases 页面显示没有 release；当前固定源码 `package.json` 的版本为 `3.0.0-beta.5`，这不是已发布 npm 版本的证明。[projectM commit][pm-head]、[release][pm-release]、[Butterchurn commit][bc-head]、[GPU 修改][bc-gpu]、[package.json][bc-package]、[releases][bc-releases]

两个仓库的 GitHub 页面嵌入数据均为 `isArchived:false`。本次 GitHub API 返回 `403 rate limit exceeded`，因此 **`pushed_at` 未核实**；不能把 git commit 日期、网页更新时间和最后 push 时间视为同一字段。活动证据缓存于 ignored 的 `build/research/flow-milkdrop/`，源码使用固定 commit 链接。

## 2. 最重要的区分：四种不同的“流动”

| 机制 | 真实发生了什么 | 是否保持频率位置含义 |
|---|---|---|
| 当前谱形的峰簇轮流生长、消退 | 不同频带的局部声音变化经过显示映射，形成连续的峰形演变 | 可以保持 |
| per-point 几何变形 | 当前频谱或波形样本经表达式生成可变 x / y 坐标 | 由表达式决定，未必保持 |
| 跨频点历史状态混合 | 历史值从邻近 sample 位置参与当前状态，产生沿索引方向的传播或形变 | 通常引入艺术性的 transport |
| feedback / warp | 上帧画面被缩放、扭曲、衰减，再叠加当前音频图形 | 旧画面移动不代表声音的频率改变 |

固定频率坐标并不必然没有流动感：各频段依次出现、变强和消退，本身就能改变可见峰簇。反过来，画面明显横移也不能证明 FFT 峰在迁移。下面两种引擎同时提供了这些不同职责，不能用一张动图笼统归因为“更好的 beat detection”。

## 3. 音频控制：相对响度与多时标，但没有自动的拍点真值

projectM `Loudness::UpdateBandAverage()` 同时保留当前 band sum、较快的非对称平均和较慢平均：

```text
fast = rateFast * fast + (1-rateFast) * current
slow = rateSlow * slow + (1-rateSlow) * current
relative = current / slow
relativeAtt = fast / slow
```

快平均上涨时原系数为 0.2，下降为 0.5；慢平均前 50 帧为 0.9，之后为 0.992。通过 `rate^(30*dt)` 调整时间步长；慢参考近零时输出中性值 1。[Loudness.cpp][pm-loudness]

Butterchurn `AudioLevels` 也计算 `imm/longAvg` 与 `avg/longAvg`，用 `rate^(30/FPS)` 补偿帧率，并将有效 FPS 限制为 15–144。[audioLevels.js][bc-levels] 这提供快速值、带惯性的值和相对背景的强度，而不是必须经过离散 beat event 的路径。两个库的 band 定义并不完全相同，不能只看 `bass/mid/treb` 名字就认作同一物理分频。

Butterchurn 自带 blank preset 的实际方程是：

```text
zoom = 1.01 + 0.02 * treb_att
warp = 0.15 + 0.25 * bass_att
```

它明确将不同声部的连续控制映射到不同视觉维度；不是全部柱子只共乘一个高度包络。[blankPreset.js][bc-blank] 这里 zoom/warp 作用于画面，不能直接当作柱谱本体算法。

## 4. 频率 EQ 会改变哪些峰显眼

两个固定版本的 FFT 均有以下 magnitude weighting：

```text
E[i] = -0.02 * log((M-i)/M)
displaySpectrum[i] = E[i] * abs(FFT[i])
```

`M` 为输出频点数；低索引的 E 较小，较高索引的 E 增大。projectM 在 `PCM.hpp` 中启用 equalize；Butterchurn `AudioProcessor` 创建 FFT 时也传入 `true`。[projectM FFT][pm-fft]、[PCM 配置][pm-pcm-config]、[Butterchurn FFT][bc-fft]、[创建 FFT][bc-processor]

这不是 PSD 标定、A-weighting 或 onset 检测，它会直接改变谱峰主次和相对存在感。**固定 EQ 本身没有时间状态，不能单独产生流动**，但它能使声音中原本被低频掩盖的变化变得可见。可作为独立消融条件，不应为对齐本曲画面而反推一条 EQ 曲线。

两者的原始分析也不是当前原型的相同条件：当前 projectM 使用 480 个 waveform samples 作为 FFT 有效输入、512 个输出值，即 1024 点变换里包含 zero-padding；Butterchurn 使用 1024 个输入样本并经自有 FFT 输出 512 值。后者通过 Web Audio 读取 byte time-domain 数据，且关闭内置频谱 smoothing。[AudioConstants / PCM.hpp][pm-pcm-config]、[audioProcessor.js][bc-processor] 不能把 FFT 输出长度当作真实窗跨度，也不能只复制波形样式就认为输入表示已经一致。

## 5. 谱线本体：沿频率成形，与时间平滑分开

### 5.1 projectM 内置 SpectrumLine 没有自动横移谱峰

`SpectrumLine::GenerateVertices()` 生成 256 点，合并相邻两个谱值后取 `0.1*log(sum)`，沿基线方向布点，再沿基线的垂直方向投影高度。[SpectrumLine.cpp][pm-spectrum]

该函数未实现 peak tracking、频率方向速度或历史峰输运。单凭 projectM 的 SpectrumLine 名称，找不到“所有峰都会自动流动”的秘密模块。

### 5.2 CustomWaveform 的 smoothing 主要在当前 sample 轴

projectM `CustomWaveform::Draw()` 和 Butterchurn `generateWaveform()` 均可选择 spectrum 或 time-domain 输入，并对当前样本序列先前向、再反向平滑：

```text
r = sqrt(smoothing * 0.98)
forward[j] = (1-r) * input[j] + r * forward[j-1]
backward[j] = (1-r) * forward[j] + r * backward[j+1]
```

在 spectrum 模式中，这沿频率/sample 索引发生，作用是连成有肩部的峰簇并减少单向偏斜；反向遍历仍在当前音频帧里，不读取未来音频。它与 attack/release 完全不同。[projectM CustomWaveform][pm-custom]、[Butterchurn customWaveform][bc-custom]

之后的 `SmoothWave` / `smoothWaveAndColor` 还会在相邻顶点间插点，权重为 `[-0.15, 1.15, 1.15, -0.15]/2`。这改变当前曲线几何，不是跨时间的 spring；插值中的负权重也不能直接当作新的真实谱峰。[projectM SmoothWave][pm-smooth]、[Butterchurn waveUtils][bc-smooth]

### 5.3 per-point 表达式可同时改 x 和 y

每个点获得 `sample`、`value1`、`value2` 以及 per-frame 变量，随后执行表达式再生成 x/y 顶点；输入并未强制规定为“固定 x，只能改高度”。[projectM per-point][pm-custom]、[Butterchurn per-point][bc-custom]

这个接口能表达谱线弯曲、旋转和音频驱动的形变，但只是表达能力。没有具体 preset 方程，就不能声称引擎默认给普通频谱增加了峰的空间运动。

## 6. 真实 preset：跨频点状态怎样进入形变

固定的 `martin - chain breaker` preset 有一个 `spectrum=1` 的 custom wave。它以 `gmegabuf(n)` 保存逐频点历史，计算声道幅度与频率补偿后，先跟随新值，再进行邻点混合。关键语句可写为：[固定 preset 文件，waves[0].point_eqs_eel][chain]

```text
z[n] = z[n] * dec + input[n] * (1-dec)
d = clamp(q2/4, 0.1, 1)
z[n] = z[n] * d + z[n+(q2<0.8)] * (1-d)
```

第二步显式让邻近频点历史参与当前频点，可产生沿索引方向的变化传播；q2 来自 `bass_att/mid_att/treb_att` 的平均。这是空间状态演化，超出了每柱独立 release 或同谱形乘共同包络。

但这条 custom wave 将 alpha 设为 0：它在这里充当数据处理载体。真正显示的是启用的 256 个 shape 实例，利用频谱两个位置的差分、历史音量归一化和逐实例位置方程构成变形几何链。preset 的 per-frame 代码还使用 `pow(dec,30/fps)` 对其中一部分状态作帧率补偿；不能据此声称所有邻点混合都已严格按秒标定。[frame_eqs_eel / shapes[1].frame_eqs_eel][chain]

因此它证明“频谱驱动的跨点状态和几何变形”在真实 preset 中存在，**不证明这就是用户视频中普通柱谱的处理方式**。直接移植会改变频率坐标含义，而且原地更新次序也会影响传播。若研究这个方向，应保留固定频率谱体，并把 transport 单独显示为艺术候选。

## 7. feedback / warp：最强流感可能来自旧画面

projectM 每帧先将上一帧 framebuffer 设为 `mainTexture`，运行 per-pixel mesh / warp shader，再画当前自定义 shape、wave 和默认 waveform，最终交换 framebuffer。[MilkdropPreset::RenderFrame][pm-render]

Butterchurn 相同地交换 `targetTexture/prevTexture`，对 prevTexture 执行 warp，再叠加当前 waveform。[renderer.js][bc-render] 默认 warp shader 的核心是：

```text
ret = texture(sampler_main, uv).rgb * decay
```

UV 又可随 time、warp、zoom、rotation、每点方程而改变。[warp shader][bc-warp] 对默认分支，可抽象为：

```text
image(t,x) = decay * image(t-dt, W_t(x)) + currentAudioDrawing(t,x)
```

这是用于解释职责的简化式；实际含 blend、composite、blur 等处理。即使当前频谱稳定，历史图像仍可能被搬运，形成方向、尾迹与持续流感。它提供视觉设计思路，但若用户需要频谱本体准确表达当前声音，就不能拿这种背景/历史运动代替真正的谱形变化。

## 8. 对当前原型最有用的结论

1. **先检查共同幅度之外是否还有足够局部谱形变化。** 若 `h_b(t)=a(t)*q_b` 且 q 固定、a 为正，argmax 和高度加权 centroid 均不随 a 改变；这直接由共同因子抵消得出，不是某个库的结论。当前 q 也会变化，故不能据此断言整条实际输出完全固定。
2. **区分峰变形与峰搬运。** 当前固定频率上的各声部分别生长消退，是合法的频谱演变；给历史值加邻点 transport，则引入另一个设计目标。先核对输入谱形与最终显示的时空轨迹，再决定是否需要传播。
3. **单独验证空间成形和局部时间响应。** 两库的前后向 sample smoothing、曲线插点、相对响度控制分别承担不同职责。不能将它们统称为 smoothing 后一次性堆上去。
4. **不要将 EQ 的存在感变化当作 onset 改善。** 固定物理频带、幅度参考和控制包络，只比较 weighting，才能解释哪些原本微弱的声部重新可见。
5. **若另做艺术传播实验，单独标识并保留频率基线。** 用单位为秒和频率距离的参数、明确边界与输入支撑，避免针对曲目人工指定流向和时间点；不把留痕、位移或装饰波当作音频自身的频率移动。

这些来源支持进一步研究“局部谱形的时空演变”，没有提供一个可不加区分地替代当前算法的通用流动开关，也没有证据将这些处理归到 AE Audio Spectrum 内部。

[pm-head]: https://github.com/projectM-visualizer/projectm/commit/eae22de40144ee8ded92f3c04b93a4c2f82adcc0
[pm-release]: https://github.com/projectM-visualizer/projectm/releases/tag/v4.1.8
[bc-head]: https://github.com/jberg/butterchurn/commit/fbac2f6bab62fd9c6a50ebbeb29359c5eb05903e
[bc-gpu]: https://github.com/jberg/butterchurn/commit/63393e19cef3b227a0f0a0f1c06854b209917a6a
[bc-package]: https://github.com/jberg/butterchurn/blob/fbac2f6bab62fd9c6a50ebbeb29359c5eb05903e/package.json#L1-L8
[bc-releases]: https://github.com/jberg/butterchurn/releases
[pm-loudness]: https://github.com/projectM-visualizer/projectm/blob/eae22de40144ee8ded92f3c04b93a4c2f82adcc0/src/libprojectM/Audio/Loudness.cpp#L29-L60
[bc-levels]: https://github.com/jberg/butterchurn/blob/fbac2f6bab62fd9c6a50ebbeb29359c5eb05903e/src/audio/audioLevels.js#L79-L127
[bc-blank]: https://github.com/jberg/butterchurn/blob/fbac2f6bab62fd9c6a50ebbeb29359c5eb05903e/src/blankPreset.js#L71-L80
[pm-fft]: https://github.com/projectM-visualizer/projectm/blob/eae22de40144ee8ded92f3c04b93a4c2f82adcc0/src/libprojectM/Audio/MilkdropFFT.cpp#L76-L93
[pm-pcm-config]: https://github.com/projectM-visualizer/projectm/blob/eae22de40144ee8ded92f3c04b93a4c2f82adcc0/src/libprojectM/Audio/PCM.hpp#L100-L107
[bc-fft]: https://github.com/jberg/butterchurn/blob/fbac2f6bab62fd9c6a50ebbeb29359c5eb05903e/src/audio/fft.js#L15-L22
[bc-processor]: https://github.com/jberg/butterchurn/blob/fbac2f6bab62fd9c6a50ebbeb29359c5eb05903e/src/audio/audioProcessor.js#L4-L28
[pm-spectrum]: https://github.com/projectM-visualizer/projectm/blob/eae22de40144ee8ded92f3c04b93a4c2f82adcc0/src/libprojectM/MilkdropPreset/Waveforms/SpectrumLine.cpp#L14-L28
[pm-custom]: https://github.com/projectM-visualizer/projectm/blob/eae22de40144ee8ded92f3c04b93a4c2f82adcc0/src/libprojectM/MilkdropPreset/CustomWaveform.cpp#L95-L171
[pm-smooth]: https://github.com/projectM-visualizer/projectm/blob/eae22de40144ee8ded92f3c04b93a4c2f82adcc0/src/libprojectM/MilkdropPreset/CustomWaveform.cpp#L275-L318
[bc-custom]: https://github.com/jberg/butterchurn/blob/fbac2f6bab62fd9c6a50ebbeb29359c5eb05903e/src/rendering/waves/customWaveform.js#L152-L232
[bc-smooth]: https://github.com/jberg/butterchurn/blob/fbac2f6bab62fd9c6a50ebbeb29359c5eb05903e/src/rendering/waves/waveUtils.js#L58-L130
[chain]: https://github.com/jberg/butterchurn-presets/blob/c10e2616762f262de898e5d4c1f162a3e01340c1/presets/converted/martin%20-%20chain%20breaker.json
[pm-render]: https://github.com/projectM-visualizer/projectm/blob/eae22de40144ee8ded92f3c04b93a4c2f82adcc0/src/libprojectM/MilkdropPreset/MilkdropPreset.cpp#L88-L163
[bc-render]: https://github.com/jberg/butterchurn/blob/fbac2f6bab62fd9c6a50ebbeb29359c5eb05903e/src/rendering/renderer.js#L903-L1068
[bc-warp]: https://github.com/jberg/butterchurn/blob/fbac2f6bab62fd9c6a50ebbeb29359c5eb05903e/src/rendering/shaders/warp.js#L154-L159
