# Stage 1 & 2 实操手册：底图定型与视频烟测

面向批量制作 muse 循环壁纸的前半段生产工艺。核心原则：**低清快试、同比例锁动作、过关再投入高清与超分算力**。

## Stage 1：底图与关键帧生产工艺

### 1.1 先定分层边界，再写提示词

进入生图前，对照设计简报把画面拆成三层：
- **底图/视频承载层**：环境空间、主体轮廓、大尺度慢动态（人物姿态、发丝/衣摆、海浪、云海、极光、树影、水面倒影）。
- **程序实时绘制层**：频谱、同步歌词、曲目封面、异步闪烁星空与前景粒子。底图只为它们预留干净、均匀的明暗呼吸区，使叠层清晰可读。
- **空间锚点**：保留 2–3 个清晰透视参照（栏杆、地平线、窗框、衣领/建筑轮廓），同时服务于宽窄屏 `cover` 裁切安全区与视频运动稳定。

### 1.2 起手帧形态

| 场景类型 | 起手方式 | 原因 |
| :--- | :--- | :--- |
| 周期/流态运动（走路、海浪、云海、风吹发丝、树冠、火焰） | **单张“动作进行中”关键帧** | 动作已在半途，配合中段相位锁定闭环最自然，规避尾段刹车停滞 |
| 明确起止或独立动作事件（低头觉醒、行人穿街、特定转场） | **首尾锚定关键帧**（首尾绑定同一基准帧，或用主段解码帧 B→A 续接） | 确保事件完整演完后平滑回到基准态，与待机循环无缝拼接 |

### 1.3 抽卡定型与高清底图

1. **快试定型与暗部质检**：
   - 先用单图打通人物五官、皮肤质感与暗部纯净度，再批量换 `4` 个 Seed 对照选出最佳构图与神态。
   - 按 `16:9` 主画幅与窄屏裁切核对主体位置与留白区；若暗部留白发灰或起色斑，改用确定性 ODE 采样（如 `euler` / `dpmpp_2m`）或非蒸馏高步数模型并补足步数与分辨率 Shift，确保暗部纯净后再定稿。
2. **原生高清底图定稿**：
   - 选定方向后直接导出原生高清底图（`2560 × 1440` 或 `3840 × 2160`），局部细节（如眼神透视、眼袋、眼白洁净度）经局部重绘修稳并获用户确认后，再进入 Stage 2。

---

## Stage 2：视频低清抽卡与 LU2D 锁动作升高清

### 2.1 时长预算

按 [循环闭环与排错手册](loop-closing-engineering.md) 确定原片时长（MiniMax-H3 帧数取合法长度 `17k + 5`，如 `192f / 8.0s`、`243f / 10.13s`）：
- 常规 `1.0×` 播放或紧凑节奏：原片 `8s`（`192f`）；
- 含完整表演段落或支持 `1.5×` 倍速：原片 `10.13s`（`243f`）；
- 支持 `2.0×` 倍速且含大面积云/浪/极光背景：原片 `12–15s`。

### 2.2 MiniMax-H3 低清抽卡烟测

- **固定模型配置**：使用 **Hybrid** 底模（`minimax_h3_hybrid_fl2va_ref2va_b25-49-int8.safetensors`）、文本编码器 `qwen3vl_32b_minimax_h3_int8_convrot.safetensors`、视频 VAE `minimax_h3_video_vae_int8_convrot.safetensors` 与 `ModelAttentionBackend(attention="comfy kitchen attention")`。
- **精确同比例低清分辨率**：MiniMax-H3 宽高均须为 `32` 的倍数；低清抽卡直接取目标高清的精确 `1/2`——目标高清为 **`1344 × 768`（`AR = 1.75`）** 时，低清固定用 **`672 × 384`（`AR = 1.75`）**，同提示词只换 **Seed** 批量出 `3–4` 组对照。（若低清与高清宽高比不一致，后续 `LU2D` 潜空间拉伸会与未拉伸的首尾 `AddGuide` 冲突，导致视频首尾约 `0.5s` 出现上下拉伸跳变。）
- 每轮抽卡按序核对 5 项动态质检：

| 检查项 | 坏片表现 | 调整方向 |
| :--- | :--- | :--- |
| **1. 头尾刹车/冻结** | 开头迟滞起步，末尾 `0.3–0.8s` 僵住 | 周期流态用单首帧起手并在提示词明确“持续自然推进”，留足中段匀速区供 Stage 3 截取 |
| **2. 光影骤变/结构崩塌** | 中段突然变色、五官/图案扭曲或画面闪切 | 精简相互冲突的运动描述，拆分分段节奏与时间窗，必要时强化参考图约束 |
| **3. 目标动层死静态** | 仅部分发丝或局部在动，其余区域僵硬 | 在提示词明确各层动作幅度（如左右两侧刘海各自风动、头部伴随呼吸微摆、马尾轻晃） |
| **4. 方向与节奏偏差** | 运动过急、机械僵硬或眼神/转身时机错位 | 写清起止秒数、动作先后顺序与自然身体联动（呼吸、肩颈、眼神同步） |
| **5. 明显抽帧（On-Twos）** | 画面一顿一顿像 12fps | 用 `close_loop_raft.py probe` 实测 `on-twos`，确保 `< 1.15` |

### 2.3 LU2D 锁 Seed 与动作升原生高清（`1344 × 768`）

低清抽卡过关后，通过 **Latent Upscale 2D（`LU2D`）** 放大低清视频潜空间并锁同 Seed 低去噪精修，将已确认的动作与风动节奏完整迁移到 `1344 × 768` 高清母片（直接改大 `W × H` 重抽会改变初始噪声张量布局，导致动作跑偏）：

1. **视频潜空间放大**：`LoadVideo`（过关的 `672 × 384` 低清片）→ `GetVideoComponents` → `VAEEncode`（同一 MiniMax-H3 Video VAE）→ `MinimaxH3LatentUpscalerNode2D`：
   - `model_name`: `minimax_h3_latent_upscaler_2d_conv_v1\minimax_h3_latent_upscaler_2d_conv_v1_bf16.safetensors`
   - `mode`: `"target dimensions"`，`mode.width = 1344`，`mode.height = 768`，`sharpness = 2`（皮肤毛孔/发丝写实题材优先 `2`），`align = 32`
   - `temporal_chunking`: `"chunked"`，`temporal_chunking.chunk_frames = 32`，`force_unload = true`，`precision = "fp16"`
2. **重拼 AV Latent 与纯 I2V 条件**：与主循环统一使用 **`MiniMaxH3ImageToVideo`**（首尾喂高清原底图或高锐度超采样回缩锚帧，不在 `LU2D` 阶段挂载低质感/平滑画风的次级参考图 `ref_image_1`，以免拉糊皮肤质感），将其空 AV Latent 经 `LTXVSeparateAVLatent` 拆出 `audio_latent`，再用 `LTXVConcatAVLatent` 把放大后的 `video_latent` 与 `audio_latent` 拼回，接至 `SamplerCustomAdvanced.latent_image`。
3. **锁 Seed 低去噪精修**：保持与低清抽卡一致的 `Prompt` 与 `RandomNoise(noise_seed)`，使用 `KSamplerSelect("res_multistep")` + `BasicScheduler(scheduler="simple", steps=20, denoise=0.45–0.50)`（MiniMax-H3 原生 `shift = 12.0` 下兼顾锁动作与重建真实皮肤毛孔细节）。
4. **高保真导出与核验**：`VAEDecode` 后经 `CreateVideo(codec="none") → SaveVideo(format="auto", codec="prores")`（或 H.264 `encoding="re-encode", crf=10`）导出母片，避免默认压缩率抹平低动态头尾段毛孔；立即运行 `close_loop_raft.py probe` 核对中段可用区间与 `on-twos`，并抽检首尾 `0.5s` 确认零比例跳变与毛孔质感一致，再进入 Stage 3。
