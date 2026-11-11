import hashlib
import json
import subprocess
from pathlib import Path

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
import numpy as np


ROOT = Path(__file__).resolve().parents[3]
CACHE = ROOT / "build/research/rhythm-motion"
OUT = Path(__file__).parent
FIGURES = ROOT / "docs/research/figures"
rows = [6, 8, 9, 10, 11]
labels = {6: "Short 2048", 8: "Long 8192", 9: "Hybrid", 10: "Hybrid narrow", 11: "Hybrid peak"}
values = np.genfromtxt(CACHE / "youtube-cT2nu16IB3g.csv", delimiter=",", names=True)
old = np.genfromtxt(CACHE / "youtube-cT2nu16IB3g-iteration5.csv", delimiter=",", names=True)
times = values["time"]
assert np.array_equal(times, old["time"])
bars = {row: np.column_stack([values[f"r{row}b{i}"] for i in range(64)]) for row in rows}
assert all(np.isfinite(matrix).all() for matrix in bars.values())
old_delta = max(float(np.max(np.abs(values[f"r{row}b{i}"] - old[f"r{row}b{i}"])))
                for row in range(8) for i in range(64))
controls = ["commonAccent", "commonImpulse", "commonSnap", "continuousLevel", "commonEvents"]
control_delta = {field: float(np.max(np.abs(values[field] - old[field]))) for field in controls}

events = np.flatnonzero(values["commonImpulse"] > 0)
event_metrics = []
for position, start in enumerate(events):
    end_time = min(times[start] + .18, times[events[position + 1]] if position + 1 < len(events) else times[-1])
    indices = np.flatnonzero((times >= times[start]) & (times < end_time))
    record = {"time": float(times[start]), "variants": {}}
    for row in rows:
        heights = values[f"max{row}"][indices]
        peak = int(np.argmax(heights))
        clipped = bool(np.any(values[f"clip{row}"][indices] > 0))
        rise = float(heights[peak] - heights[0])
        interior = 1 < peak < len(indices) - 2
        record["variants"][str(row)] = {
            "peak_delay_ms": float((times[indices[peak]] - times[start]) * 1000),
            "peak_height": float(heights[peak]), "rise_from_event": rise,
            "clipped": clipped, "interior_peak": interior,
            "eligible": bool(times[start] > 3 and interior and not clipped and rise > .025),
        }
    event_metrics.append(record)
paired = [event for event in event_metrics if all(event["variants"][str(row)]["eligible"] for row in [6, 8, 9])]
paired_statistics = {
    str(row): {
        "median_peak_delay_ms": float(np.median([event["variants"][str(row)]["peak_delay_ms"] for event in paired])),
        "median_peak_height": float(np.median([event["variants"][str(row)]["peak_height"] for event in paired])),
    } for row in [6, 8, 9]
} if paired else {}
active = times > 2.8
display_statistics = {
    str(row): {
        "mean_clipped_fraction": float(values[f"clip{row}"].mean()),
        "median_active_maximum": float(np.median(values[f"max{row}"][active])),
        "active_trust_median": float(np.median(values["detailTrust"][active])),
    } for row in rows
}

half = np.genfromtxt(CACHE / "youtube-cT2nu16IB3g-half-gain.csv", delimiter=",", names=True)
quarter = np.genfromtxt(CACHE / "youtube-cT2nu16IB3g-quarter-gain.csv", delimiter=",", names=True)
prefix = np.genfromtxt(CACHE / "youtube-cT2nu16IB3g-prefix.csv", delimiter=",", names=True)
assert np.array_equal(prefix["time"], times[:len(prefix)])
assert np.array_equal(half["time"], times) and np.array_equal(quarter["time"], times)
audible = quarter["rms"] > -60
scale_checks = {
    "gain_pair": [.5, .25], "domain": "Quarter-gain analysis RMS > -60 dBFS; excludes the absolute gate and near-zero floor.",
    "audible_frame_count": int(audible.sum()),
    "novelty_max_difference_in_domain": float(np.abs(half["spectralNovelty"] - quarter["spectralNovelty"])[audible].max()),
    "gated_strength_max_difference_in_domain": float(np.abs(half["spectralStrength"] - quarter["spectralStrength"])[audible].max()),
    "novelty_max_difference_all_frames": float(np.abs(half["spectralNovelty"] - quarter["spectralNovelty"]).max()),
    "gated_strength_max_difference_all_frames": float(np.abs(half["spectralStrength"] - quarter["spectralStrength"]).max()),
}
prefix_difference = max(float(np.abs(prefix[field] - values[field][:len(prefix)]).max()) for field in prefix.dtype.names)
window_baseline = np.genfromtxt(CACHE / "youtube-cT2nu16IB3g-iteration6-windows.csv", delimiter=",", names=True)
windows_delta = max(float(np.abs(values[f"r{row}b{i}"] - window_baseline[f"r{row}b{i}"]).max())
                    for row in range(12) for i in range(64))
new_events = times[values["unifiedImpulse"] > 0]
old_events = times[values["commonImpulse"] > 0]
new_unmatched = [float(t) for t in new_events if np.min(np.abs(old_events - t)) > .05]
old_unmatched = [float(t) for t in old_events if np.min(np.abs(new_events - t)) > .05]
for row in [7, 12, 13]:
    display_statistics[str(row)] = {
        "mean_clipped_fraction": float(values[f"clip{row}"].mean()),
        "median_active_maximum": float(np.median(values[f"max{row}"][active])),
    }
assert old_delta == 0 and windows_delta == 0 and prefix_difference == 0
assert all(difference == 0 for difference in control_delta.values())
assert scale_checks["novelty_max_difference_in_domain"] == 0
assert scale_checks["gated_strength_max_difference_in_domain"] == 0
assert all(np.isfinite(values[field]).all() for field in values.dtype.names)
property_checks = json.loads(subprocess.check_output([str(CACHE / "novelty-check.exe")], text=True))
result = {
    "analytic_property_checks": property_checks,
    "source": "https://www.youtube.com/watch?v=cT2nu16IB3g", "baseline_commit": "2d80060",
    "previous_rows_0_to_7_max_difference": old_delta, "control_max_difference": control_delta,
    "common_event_count": int(values["commonEvents"][-1]),
    "first_event": event_metrics[0], "all_event_windows": event_metrics,
    "paired_cohort": {"count": len(paired), "times": [event["time"] for event in paired], "statistics": paired_statistics,
                      "selection": "Same events for rows 6/8/9; after 3 s; peak interior to 180 ms window before next event; no clipping; rise > .025."},
    "display_statistics": display_statistics,
    "window_candidates_0_to_11_max_difference_after_novelty_addition": windows_delta,
    "scale_checks": scale_checks,
    "causal_prefix": {"duration_seconds": 8, "frames": len(prefix), "all_csv_fields_max_difference": prefix_difference},
    "novelty_events": {"count": len(new_events), "new_without_old_within_50ms": new_unmatched,
                       "old_without_new_within_50ms": old_unmatched},
    "bin_spacing_hz": {"2048": 44100 / 2048, "8192": 44100 / 8192},
    "analyser_sha256": hashlib.sha256((ROOT / "Demo/SpectrumMotionPrototype/MotionAnalyser.cpp").read_bytes()).hexdigest(),
    "limits": [
        "事件窗口内的最大柱高达峰时间不是检测延迟；旧峰残留、谱形变化与控制包络都会影响它。筛选后的同事件统计仍不代表整曲主观节奏感。",
        "band peak 是 ENBW 标定的音调峰描述，不是带内总能量；离 bin 中心、噪声和宽带信号不能据此等值。",
        "长窗 trust 依赖 RMS 与旧重音，不能保证等响度换音高立即切回短窗；新 novelty 只加入独立短窗候选。",
        "谱形 L2 归一化只用于新变化检测；它不表达响度。显示侧另行对照原幅度。新分支不是原版 SuperFlux。",
        "绝对静音门限、极小能量下限和输入 clipping 均会破坏严格的增益一致性。未将排除这些区域的检验泛化到所有输入。",
        "新增事件数量不能当作重音识别率；vibrato、混合声部、100ms refractory 和弱起音仍有限制。",
        "没有根据当前歌曲的频点、BPM、时间点或画面柱高设置参数，没有改动频率范围、音画偏移或使用未来特征。",
    ],
}
(OUT / "rhythm-iteration6-results.json").write_text(json.dumps(result, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")

fig, axes = plt.subplots(2, 2, figsize=(13, 7), layout="constrained")
for axis, start, end, title in [(axes[0, 0], 2.7, 3.1, "First accent (clipping present)"),
                               (axes[0, 1], 5.80, 6.12, "Later accent: same event, no full-height peak")]:
    mask = (times >= start) & (times <= end)
    for row in [6, 8, 9]:
        axis.plot(times[mask], values[f"max{row}"][mask], label=labels[row])
    for event in events[(times[events] >= start) & (times[events] <= end)]:
        axis.axvline(times[event], color="gray", lw=.7, ls="--")
    axis.set(title=title, xlabel="Video time (s)", ylabel="Maximum display height")
    axis.legend(fontsize=8)
mask = (times >= 3) & (times <= 5.7)
for field, name in [("spectralNovelty", "Normalized spectral change"), ("spectralStrength", "Adaptive score after input gate")]:
    axes[1, 0].plot(times[mask], values[field][mask], label=name)
axes[1, 0].vlines(old_events[(old_events >= 3) & (old_events <= 5.7)], 0, .15, color="gray", label="Energy events")
axes[1, 0].vlines(new_events[(new_events >= 3) & (new_events <= 5.7)], .17, .32, color="tab:red", label="Energy + shape events")
axes[1, 0].set(xlabel="Video time (s)", ylabel="Novelty / score", title="Same general detector, no pitch or beat-specific settings")
axes[1, 0].legend(fontsize=7)
for row, name in [(7, "Energy + relative shape"), (12, "Energy + novelty, same shape"), (13, "Energy + novelty, raw amplitude")]:
    axes[1, 1].plot(times[mask], values[f"max{row}"][mask], label=name, lw=1)
axes[1, 1].set(xlabel="Video time (s)", ylabel="Maximum display height", title="Same attack/release and spring; separate detection and amplitude")
axes[1, 1].legend(fontsize=7)
for axis in axes.flat:
    axis.grid(alpha=.2)
fig.savefig(FIGURES / "rhythm-iteration6-resolution.png", dpi=140)
plt.close(fig)

print(json.dumps({"old_delta": old_delta, "control_delta": control_delta,
                  "paired_cohort": result["paired_cohort"], "scale_checks": scale_checks,
                  "causal_prefix": result["causal_prefix"], "event_count": len(new_events),
                  "display_statistics": display_statistics}, ensure_ascii=True))
