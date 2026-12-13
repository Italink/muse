# 循环闭环、超分顺序与排错手册

Stage 3 & Stage 4 的定量工程参考，覆盖闭环算法、超分先后顺序、自动化 QC 红线、常见循环瑕疵排错矩阵、播放器防卡顿以及批处理 CLI 用法。

## 1. 生成时长预算公式

扩散视频模型（尤其是首尾帧 FL2VA）普遍存在两头畸变：
- **起头 `0.3–0.5s`（约 `6–12` 帧）**：从静态首帧硬拉起步，加速度偏慢；
- **结尾 `0.4–0.8s`（约 `10–20` 帧）**：为贴合末帧锚点提前刹车甚至完全冻结（帧间 `adj_MAD < 0.5`）。

切出无畸变循环的最大可用长度服从：

$$L_{\text{干净循环}} \le T_{\text{原片}} - T_{\text{头起步}} - T_{\text{尾刹车}} - K_{\text{融合}}$$

按典型开销 `T_头 ≈ 0.5s`、`T_尾 ≈ 0.8s`、`K_融合 ≈ 1.0s`（`24` 帧 @ `24fps`）反推：

| 目标循环时长 $L$ | 推荐原片生成时长 $T_{\text{原片}}$ | 适用场景 |
| :--- | :---: | :--- |
| `3.5–4.5s`（仅 `1.0×` 播放） | `7–8s` | 紧凑单周期（如 `1` 个完整左右双步），不建议开 `2×` 倍速 |
| `6.5–8.5s`（支持 `1.5×` 倍速） | `10–12s` | 桌面壁纸常规档，中段可容 `2` 个完整双步周期 |
| `9.0–11.5s`（支持 `2.0×` 倍速） | `12–15s` | 高倍速下每轮仍有 `4.5–5.8s`，融合占比 `< 10%`，云/浪边缘不显重置 |

> 不要强求靠首尾帧完全相同来“白嫖”循环——硬锁首尾帧容易诱发尾段冻结。放宽原片时长、切掉首尾只取黄金中段闭环，稳定度远高于死磕首尾帧本身。

## 2. 闭环与视频超分的先后顺序决策

使用带 3D 时序窗口的视频超分器（如 Kandinsky VSR ×2）时，顺序不同直接影响耗时和首尾色偏：

| 路线 | 推荐顺序 | 优势与注意事项 |
| :--- | :--- | :--- |
| **路线 A-1（推荐省时）**：周期/流态单条原片 | `原生高清 (1.5 MP)` → `auto-morph` 闭环 → `pad ±12` → **整段超分** → `unpad ±12` | 只超分保留下来的循环帧，通常省 **30–45%** 超分时间；循环垫帧保证跨环色偏 `|ΔRGB| < 0.15` |
| **路线 A-2（已有超分片）**：周期/流态单条原片 | `已超分全长母片 (3K/4K)` → `auto-morph` 直接截中段闭环 | 切除首尾刹车区的同时一并切掉了超分器首尾窗色偏，30 秒内直接出成品 |
| **路线 B（非周期/短片）**：AI 续段桥接 B→A | `原生高清` 取锚帧 → 烟测桥接 → 高清桥接 → **双 VAE 仿射校色 + 拼接** → `pad ±12` → **整段超分** → `unpad ±12` | 严禁主段与桥接段各自单独超分后再硬拼，否则跨段纹理锐度与色温必然脱节 |

## 3. 周期搜索与完整周期陷阱

寻找闭环重叠区间 `[i .. i+K-1]` ↔ `[j .. j+K-1]`（循环长度 $L = j - i$）时，必须同时约束**连续 $K$ 帧窗口的外观与速度曲线（$C^0 + C^1$）**：

1. **双相运动必须锁完整周期（Full Limit Cycle）**：走路、摇摆、秋千类动作在单步（半周期）时高度重合，但左右肩倾角、头部微摆和衣发相位正好反相；必须取含左右双相的完整周期（主 ROI 连续速度相关性通常可达 `v_corr >= 0.98`，3.3K 下发丝/服饰位移 `< 2px`）。
2. **按题材选 ROI**：
   - **走路/人物摆动**：传入人物头肩+躯干 `--roi x0,y0,x1,y1`，用 2D FFT 相位相关提取垂直/水平速度曲线强制同相；
   - **海浪/云海/风吹发丝/树冠/火焰**：省略 `--roi`，按全幅外观 `MAD` + 帧间差分速度场联合寻优。

## 4. 多帧双向光流 Morph Blend 四条硬约束

对比三种闭环混合：
- **普通像素淡化**：无几何对齐 → 发丝、云缘、浪花出现重影；
- **1 帧光流硬焊**：无重影，但背景累计位移（常见 `2.5–3.5×` 正常帧间差）压在 `41ms` 内瞬间跳完 → 眼角能感到“抽一下”；
- **多帧双向光流 Morph Blend（`K = 20–24` 帧）**：既逐帧几何对齐消除重影，又把背景残余位移与色差摊薄 `20+` 倍至每帧 `< 1px`。

实现必须同时满足四条约束（已内置在 `scripts/close_loop_raft.py`）：
1. **高分辨率双向 RAFT + 3 步 Picard 反向迭代 + Bicubic 采样**：3K/4K 素材用约 `1440px` 宽计算双向稠密光流再放回原画幅；反向采样必须用 `bicubic` 保留高频发丝与织物锐度。
2. **$C^2$ 五次 Smootherstep 权重曲线**：$u_k = \frac{k+1}{K+1}$，$t_k = 6u_k^5 - 15u_k^4 + 10u_k^3$，进出融合区一阶、二阶导数均为零。
3. **Endpoint-Convergent Occlusion Floor**：遮挡权重随两端收敛到 `1.0`：
   $$\text{floor}(t) = 0.05 + 0.95 (2t - 1)^2, \quad \text{occ}(t) = \text{floor}(t) + (1 - \text{floor}(t)) e^{-\text{err}/6}$$
   避免出画边界的大光流误差在 $t \to 0 / 1$ 压倒时间权重，消除末帧边缘跳黑/跳色。
4. **Zero-Wrap-Seam 帧序排布**：输出排成 `[src[i+K .. j-1]]` + `[morph(src[j+k], src[i+k], t_k)]`。融合末帧 `out[L-1]` 收敛到 `src[i+K-1]`，回绕到的 `out[0]` 正是 `src[i+K]`，把文件回绕点藏在原片天然相邻两帧上。

## 5. AI 续段桥接（B→A）四条防线

1. **按主段整数周期算准桥接帧数**：先用 `probe` 测主段周期，计算缺失相位并叠加整数倍周期作为桥接时长，防止模型被迫加减速导致前后步速/流速割裂。
2. **双 VAE 逐通道仿射校色**：在首尾锚点分别拟合各通道 `(gain, bias)` 并沿桥接段线性插值，消除二次进出视频 VAE 引入的亮度/色温偏移。
3. **已有速率差时的节拍量化重采样（Beat-Quantized Retiming）**：提取全环周期转折点，用周期 $C^2$ 三次样条映射到等距节拍网格，再以 RAFT 亚帧光流重采样统一主运动节奏（需留意前景与背景原有速比不同时可能轻微放大背景速差）。
4. **时序超分前循环 Wrap Padding（`±12` 帧）**：用 `pad` 与 `unpad` 让 `f0` 和 `f_end` 都在超分器 3D 时序窗内部以真实循环邻帧完成超分。

## 6. 量化 QC 门槛与故障排错矩阵

### 自动化 QC 门槛

| 检查项 | 合格线 | 检查方式 |
| :--- | :--- | :--- |
| 头尾冻结段 | 无连续 `adj_MAD < 0.5` | `probe` 自动识别并切除 |
| 主体速度相关性 `v_corr`（周期类） | `>= 0.95`（理想 `>= 0.98`） | `probe` / `auto-morph` 输出 |
| 融合段帧间平滑 `morph_max` | `<= raw_p95 * 1.15` | `qc_report.json` |
| 24fps 抽帧比 `on-twos` | `< 1.15`（理想 `1.00–1.06`） | `qc_report.json` |
| 首尾跨环色偏 `\|ΔRGB\|` | `< 0.5`（循环超分版 `< 0.15`） | `qc_report.json` |
| 1:1 融合中点与边缘图 | 零重影、零糊边、出画边缘无暗块 | 肉眼检查 `mid_1to1_*.png` 与 `wrap_6frame_strip.png` |

### 常见循环瑕疵排查表（Symptom → Root Cause → Fix）

| 肉眼症状 | 根因 | 直接修法 |
| :--- | :--- | :--- |
| **首尾回绕时整体“顿一下”** | ① 原片末尾冻结/开头慢启动未切净；② 视频缺少关键帧或含 B 帧重排；③ 高清下单 `<video loop>` 回绕触发解码器 flush | 先用 `probe` 切除刹车区；导出加 `g=fps, bf=0, faststart`；若目标 Host 在 3K/4K 下仍顿，改用双 `<video>` RAM Blob 预卷接力 |
| **接缝处有明显淡化重影** | 使用了无光流对齐的线性像素 Crossfade | 停用像素淡化，改用 `close_loop_raft.py auto-morph` 多帧双向光流融合 |
| **无重影但接缝会“抽一下”** | ① 只用了 1 帧光流硬焊，背景云/浪/栏杆累计位移在 41ms 内瞬间跳完；② 切在了半周期反相点 | 扩成 `20–24` 帧 $C^2$ 光流融合，并用 `--roi` 锁定完整双相周期（`v_corr >= 0.95`） |
| **画面最左/最右边缘闪暗块** | 遮挡权重在出画边界误差过大，末帧未收敛到目标帧 | 确认使用内置 Endpoint-Convergent Occlusion Floor 的 `close_loop_raft.py` |
| **循环回绕瞬间整体色温/亮度闪一下** | 时序超分首尾窗口色差，或 AI 桥接双 VAE 偏色 | AI 桥接补双 VAE 仿射校色；超分前先 `pad --pad 12`，超分后 `unpad --pad 12` |
| **AI 桥接段人物步速/流速与主段不同** | 桥接时长未按主段整数周期计算 | 按整数周期重出桥接段，或对已超分母带做周期 $C^2$ 样条节拍量化重采样 |
| **1× 很顺，但 `2×` 倍速下云缘/浪边能看出重置** | 循环周期偏短（如 `3.8s` 在 `2×` 下仅 `1.9s`，融合占比过高） | 回到 Stage 2 把原片拉长到 `12–15s`（或原生提高运动速度），确保闭环时长 `>= 6–8s` |

## 7. 编码导出与高分辨率播放防卡顿

- **静音导出**：壁纸视频一律移除音轨。优先测试 WebM/VP9（8-bit：`ffmpeg -i in.mp4 -an -c:v libvpx-vp9 -crf 24 -b:v 0 -g 24 -row-mt 1 -pix_fmt yuv420p out.webm`；10-bit Profile 2：`ffmpeg -i in.mp4 -an -c:v libvpx-vp9 -profile:v 2 -pix_fmt yuv420p10le -crf 9 -b:v 0 -g 24 -row-mt 1 out.webm`），若目标 Host 硬解更偏爱 H.264 则导出 `libx264 -crf 14 -g 24 -bf 0 -movflags +faststart -pix_fmt yuv420p`。
- **关键帧间隔（GOP）与随机定位友好性**：默认推荐 `-g 24`（`24fps` 下每 `1s` 一个关键帧），追求更小体积时可放宽至 `-g 48`（`2s`），**避免整片单 GOP（如 `-g 240+` 或不限制 `keyint`）**。以 3.3K 10-bit VP9 实测，`-g 24` 相比单 GOP 仅增加约 `13%` 体积，却能将最坏随机 seek、离线片段起始预卷及 `<video>` 回退路径的重解长度压低 `10×` 以上，同时不影响 WebCodecs 顺序解码的 `O(1)` 吞吐。
- **3K/4K 单 `<video loop>` 回绕微顿兜底**：将视频 `fetch` 进内存 `Blob URL`，叠放两层 `<video>`（`active` / `standby`），在 `duration - currentTime <= 0.065 * playbackRate` 时预启动 `standby`（同步 `playbackRate`），待 `requestVideoFrameCallback` 收到第 0 帧后立即切层。
- **倍速实播验收**：若壁纸 Manifest 暴露 `videoSpeed`，在 `1.0×` 与预设最高倍速下各连续播放至少 3 轮，肉眼确认无卡顿且大面积背景流不显频繁重置。

## 8. 批处理脚本 `scripts/close_loop_raft.py`

需含 `PyAV (av)`、`torch`、`torchvision`（含 `raft_large`）、`numpy`、`Pillow` 的 Python 环境（建议 CUDA GPU）。

```powershell
# 1) 探测原片：刹车区、周期转折点与前 8 个最优闭环候选
python .agents/skills/muse-wallpaper-loop/scripts/close_loop_raft.py probe `
  --input "raw_video.mp4" --roi 0.10,0.28,0.36,0.72 --min-sec 3.0 --max-sec 10.0

# 2) 一键相位锁 + 24 帧 RAFT Bicubic 闭环（默认静音 + 输出 1:1 质检图与 qc_report.json）
python .agents/skills/muse-wallpaper-loop/scripts/close_loop_raft.py auto-morph `
  --input "raw_video.mp4" --output "loop_master.mp4" `
  --roi 0.10,0.28,0.36,0.72 --min-sec 3.0 --max-sec 10.0 `
  --morph-frames 24 --diag-dir "qc_checks"

# 3) 海浪/云海/风吹发丝等全幅流态（省略 --roi 即按全幅外观+速度场自动寻优）
python .agents/skills/muse-wallpaper-loop/scripts/close_loop_raft.py auto-morph `
  --input "ocean_12s.mp4" --output "ocean_loop.webm" --min-sec 6.0 --max-sec 9.5 --morph-frames 24

# 4) 时序超分前后的 ±12 帧循环 Wrap Padding / Unpad
python .agents/skills/muse-wallpaper-loop/scripts/close_loop_raft.py pad `
  --input "loop_1664.mp4" --output "loop_1664_padded.mp4" --pad 12
python .agents/skills/muse-wallpaper-loop/scripts/close_loop_raft.py unpad `
  --input "upscaled_padded_3328.mp4" --output "loop_3328_final.mp4" --pad 12
```
