import base64
import hashlib
import io
import json
from pathlib import Path

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
import numpy as np
from scipy.io import wavfile
from scipy.signal import find_peaks


ROOT = Path(__file__).resolve().parents[3]
CACHE = ROOT / "build/research/rhythm-motion"
MUSIC = ROOT / "build/research/rhythm-music"
TRACKS = [
    ("ae-reference-bv1nuUnBmEXx-0-6s", "AE 参考视频 · 前 6 秒（含讲解声）", 6),
    ("admiralbob77_-_Choice_-_Drum-bass", "Admiral Bob · Choice（鼓与贝斯）", 12),
    ("Kevin_MacLeod_-_Vibe_Ace", "Kevin MacLeod · Vibe Ace（Jazz）", 12),
    ("Karissa_Hobbs_-_Lets_Go_Fishin", "Karissa Hobbs · Let's Go Fishin'（民谣人声）", 12),
]


def load(name):
    return np.genfromtxt(CACHE / (name + ".csv"), delimiter=",", names=True)


def bars(values, row):
    return np.column_stack([values[f"r{row}b{i}"] for i in range(64)])


def event_times(values):
    counts = np.column_stack([values[f"events{i}"] for i in range(12)])
    hits = values["time"][np.diff(counts, axis=0, prepend=counts[:1]).sum(1) > 0]
    merged = []
    for time in hits:
        if not merged or time - merged[-1] > 0.06:
            merged.append(float(time))
    return merged


results = {"date": "2026-11-11", "diagnostics": {}, "music": {}, "source_sha256": {}}
for path in [ROOT / "Demo/SpectrumMotionPrototype/MotionAnalyser.cpp",
             ROOT / "Demo/SpectrumMotionPrototype/MotionAnalyser.h"]:
    results["source_sha256"][str(path.relative_to(ROOT))] = hashlib.sha256(path.read_bytes()).hexdigest()

for name in ["silence", "sustain", "vibrato", "alternate", "alternate-quiet", "dense"]:
    values = load(name)
    times = values["time"]
    results["diagnostics"][name] = {
        "merged_event_times_60ms": event_times(values),
        "steady_events_1_2_to_5_0": sum(1.2 < t < 5 for t in event_times(values)),
        "steady_mean_height": [float(values[f"mean{i}"][(times > 2) & (times < 5)].mean()) for i in range(3)],
        "maximum_after_6_5s": [float(values[f"max{i}"][times > 6.5].max()) for i in range(3)],
        "all_values_finite": bool(all(np.isfinite(values[field]).all() for field in values.dtype.names)),
    }
    if name == "alternate":
        leakage = []
        for event, time in enumerate([0.8, 1.6, 2.4, 3.2, 4, 4.8]):
            frame = bars(values, 1)[np.argmin(abs(times - time - 0.06))]
            low, high = frame[:36].max(), frame[36:].max()
            leakage.append(float(high / max(low, 1e-8) if event % 2 == 0 else low / max(high, 1e-8)))
        results["diagnostics"][name]["opposite_frequency_half_peak_ratio"] = leakage
    if name == "dense":
        peaks = find_peaks(values["max1"], prominence=0.06, distance=8)[0]
        results["diagnostics"][name]["output_peak_times"] = times[peaks].tolist()
        results["diagnostics"][name]["minimum_release_ms"] = float(min(values[f"release{i}"].min() for i in range(12)))

assets = []
for name, label, preview_seconds in TRACKS:
    values = load(name)
    times = values["time"]
    active = (times > 1) & (times < 20)
    metrics = []
    for row in range(3):
        heights = values[f"mean{row}"][active]
        speed = np.diff(heights) / np.diff(times[active])
        metrics.append({
            "mean_height": float(heights.mean()),
            "p10_over_p90": float(np.quantile(heights, 0.1) / np.quantile(heights, 0.9)),
            "normalized_rise_speed_p95_per_second": float(np.quantile(speed, 0.95) / heights.mean()),
            "mean_clipped_fraction": float(values[f"clip{row}"].mean()),
        })
    results["music"][name] = {"label": label, "metrics": metrics,
        "recorded_seconds": float(times[-1]),
        "merged_event_count_60ms": len(event_times(values))}
    rate, pcm = wavfile.read(MUSIC / (name + ".wav"))
    duration = min(preview_seconds, len(pcm) / rate)
    selected = np.searchsorted(times, np.arange(0, duration, 1 / 40), side="right") - 1
    recorded = np.stack([bars(values, row)[selected.clip(0, len(times) - 1)] for row in range(3)], axis=1)
    recorded[selected < 0] = 0
    stream = io.BytesIO()
    wavfile.write(stream, rate, pcm[:int(rate * duration)])
    assets.append({"id": name, "name": label, "duration": duration,
        "note": "原视频 0–6 秒的公开音轨，保留音乐与讲解声。" if name.startswith("ae-reference-") else "音乐节选，可循环播放并拖动重听。",
        "audio": base64.b64encode(stream.getvalue()).decode(),
        "credit": (MUSIC / (name + ".txt")).read_text(encoding="utf-8"),
        "frames": recorded.round(4).tolist()})

results["limits"] = [
    "归一化速度与峰谷比例只衡量动作差别，不是主观节奏感评分或音乐 onset 准确率。",
    "持续音硬切断会产生宽带瞬态，本版仍会触发局部响应；平稳与 vibrato 阶段未重复触发。",
    "合成加速鼓击验证事件间隙；真实音乐没有人工标注的重音真值。",
    "音频可以提前解码；特征与运动均由当前和过去的 hop 推进，没有读取未来特征。",
]
Path(__file__).with_name("rhythm-motion-results.json").write_text(
    json.dumps(results, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")

fig, axes = plt.subplots(2, 1, figsize=(12, 6), layout="constrained")
for axis, name, title, begin, end in [
    (axes[0], "admiralbob77_-_Choice_-_Drum-bass", "Choice: actual musical input", 4, 12),
    (axes[1], "dense", "Accelerating tone bursts: 0.5 s to 0.125 s spacing", 2, 5.8),
]:
    values = load(name)
    mask = (values["time"] > begin) & (values["time"] < end)
    for row, label in enumerate(["Spectrum following", "Local impulse", "Local elastic"]):
        axis.plot(values["time"][mask], values[f"max{row}"][mask], label=label, lw=1.3)
    axis.set(title=title, xlabel="Audio time (s)", ylabel="Maximum displayed height", ylim=(0, 1.05))
    axis.grid(alpha=0.2)
    axis.legend(loc="upper right", fontsize=8)
fig.savefig(ROOT / "docs/research/figures/rhythm-motion-curves.png", dpi=150)
plt.close(fig)

template = r'''<!doctype html><html lang="zh-CN"><meta charset="utf-8">
<title>频谱节奏动作 · 同曲动态对比</title>
<style>body{background:#0d1219;color:#e6edf6;font:15px "Microsoft YaHei UI",sans-serif;margin:30px auto;max-width:1100px;padding:0 20px}h1{font-size:24px}p,small{color:#9fb0c4;line-height:1.8}select{background:#1c2937;color:inherit;padding:10px;border:1px solid #334456;border-radius:6px;width:100%}audio{width:100%;margin:18px 0}canvas{display:block;width:100%;border-radius:8px;background:#131c27}pre{white-space:pre-wrap;font-size:12px;color:#8b9caf}details{margin-top:20px}</style>
<h1>频谱节奏动作 · 同曲动态对比</h1>
<p>先播放，听重音是否起得干脆、间隙是否收得下来。三行共用音频与显示尺度；第二、三行共用局部事件，分别比较短促动作和弹性回落。可切换素材、循环播放、拖动重听。</p>
<select id="track" aria-label="选择音频素材"></select><p id="material-note"></p><audio id="audio" controls loop></audio>
<canvas id="plot" width="1100" height="620" aria-label="三行频谱动态对比"></canvas>
<p id="state"></p><small>实验录制来自 Qt 原型的同一分析代码，逐块计算；回放展示记录的柱高。Qt 中可选择系统声音或自己的文件继续试用。</small>
<details><summary>素材来源</summary><pre id="credit"></pre></details>
<script>
const tracks=__ASSETS__,select=document.querySelector('#track'),audio=document.querySelector('#audio'),canvas=document.querySelector('#plot'),ctx=canvas.getContext('2d');
const labels=['频谱跟随','局部重音 · 短促冲击','局部重音 · 弹性回落'];
const notes=['持续能量直接跟随','局部起跳，密集事件更快回落','同一局部事件，带速度的弹性响应'];
for(let i=0;i<tracks.length;i++){const option=document.createElement('option');option.value=i;option.textContent=tracks[i].name;select.append(option);}
function choose(){audio.pause();audio.src='data:audio/wav;base64,'+tracks[+select.value].audio;document.querySelector('#credit').textContent=tracks[+select.value].credit;document.querySelector('#material-note').textContent=tracks[+select.value].note;}
select.onchange=choose;choose();
function draw(){const data=tracks[+select.value],frame=data.frames[Math.min(data.frames.length-1,Math.floor(audio.currentTime*40))];ctx.clearRect(0,0,1100,620);
for(let row=0;row<3;row++){const top=15+row*200,bottom=top+165,left=235,width=840;ctx.fillStyle='#e6edf6';ctx.font='bold 17px Microsoft YaHei UI';ctx.fillText(labels[row],18,top+26);ctx.font='12px Microsoft YaHei UI';ctx.fillStyle='#8b9caf';ctx.fillText(notes[row],18,top+53);
for(const level of [0,.5,1]){ctx.strokeStyle='#253242';ctx.beginPath();ctx.moveTo(left,bottom-level*150);ctx.lineTo(left+width,bottom-level*150);ctx.stroke();}
ctx.fillStyle='#71ddc6';for(let i=0;i<64;i++){const height=frame[row][i]*150;ctx.fillRect(left+i*width/64+2,bottom-height,width/64-4,height);}}
document.querySelector('#state').textContent=data.name+' · '+audio.currentTime.toFixed(2)+' / '+data.duration.toFixed(2)+' s';requestAnimationFrame(draw);}
draw();
</script></html>'''
report = CACHE / "rhythm-comparison.html"
report.write_text(template.replace("__ASSETS__", json.dumps(assets, ensure_ascii=False, separators=(",", ":"))), encoding="utf-8")
print("Saved results, motion curves, and", report.relative_to(ROOT))
