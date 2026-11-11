import hashlib
import json
from pathlib import Path
import subprocess

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
import numpy as np


ROOT = Path(__file__).resolve().parents[3]
CACHE = ROOT / "build/research/rhythm-motion"
OUT = Path(__file__).parent
FIGURES = ROOT / "docs/research/figures"


def capture(name):
    with (CACHE / name).open(encoding="utf-8") as stream:
        fields = stream.readline().strip().split(",")
        matrix = np.loadtxt(stream, delimiter=",")
    return {field: matrix[:, column] for column, field in enumerate(fields)}


def band_matrix(data, prefix):
    return np.column_stack([data[f"{prefix}{band}"] for band in range(64)])


values = capture("youtube-cT2nu16IB3g.csv")
previous = capture("youtube-cT2nu16IB3g-iteration6.csv")
local_stage = capture("youtube-cT2nu16IB3g-iteration7-local.csv")
covered_stage = capture("youtube-cT2nu16IB3g-iteration7-covered.csv")
prefix = capture("youtube-cT2nu16IB3g-iteration7-prefix.csv")
half = capture("youtube-cT2nu16IB3g-iteration7-half.csv")
quarter = capture("youtube-cT2nu16IB3g-iteration7-quarter.csv")
times = values["time"]
assert all(np.array_equal(data["time"], times) for data in [previous, local_stage, half, quarter])
assert np.array_equal(prefix["time"], times[:len(prefix["time"])])
assert all(np.isfinite(field).all() for field in values.values())
old_difference = max(float(np.abs(values[f"r{row}b{band}"] - previous[f"r{row}b{band}"]).max())
                     for row in range(14) for band in range(64))
stage_difference = max(float(np.abs(values[f"r{row}b{band}"] - local_stage[f"r{row}b{band}"]).max())
                       for row in range(17) for band in range(64))
prefix_difference = max(float(np.abs(field - values[name][:len(field)]).max()) for name, field in prefix.items())
assert old_difference == stage_difference == prefix_difference == 0
covered_difference = float(np.abs(band_matrix(values, "r20b") - band_matrix(covered_stage, "r19b")).max())
assert covered_difference == 0
control_difference = {name: float(np.abs(values[name] - previous[name]).max())
                      for name in ["commonAccent", "commonEvents", "unifiedImpulse", "unifiedMotion", "unifiedEvents"]}
assert all(value == 0 for value in control_difference.values())

amplitude = band_matrix(values, "input")
activity = band_matrix(values, "activity")
activity_bound = float(np.maximum(activity - amplitude, 0).max())
assert np.min(activity) >= 0 and activity_bound == 0
body = band_matrix(values, "r16b")
output_bound = max(float(np.maximum(band_matrix(values, f"r{row}b") - body, 0).max()) for row in [14, 15])
assert output_bound < 1e-8
gain_errors = {name: float(np.abs(band_matrix(half, name) - 2 * band_matrix(quarter, name)).max())
               for name in ["input", "activity", "toneFixed", "toneVariable", "toneCovered", "toneContinuous"]}
assert max(gain_errors.values()) < 2e-8
valid = quarter["rms"] > -60
activity_ratio_gain_error = float(np.abs(half["localActivityRatio"] - quarter["localActivityRatio"])[valid].max())
assert activity_ratio_gain_error < 2e-8

rows = [13, 14, 15, 16, 17, 18, 19, 20, 21]
active = (times > 2.8) & (values["rms"] > -60)
statistics = {
    str(row): {
        "mean_clipped_fraction": float(values[f"clip{row}"].mean()),
        "median_active_maximum": float(np.median(values[f"max{row}"][active])),
        "mean_active_height": float(values[f"mean{row}"][active].mean()),
    } for row in rows
}
local_vs_body = float(band_matrix(values, "r14b")[active].sum() / body[active].sum())
checks = {name: json.loads(subprocess.check_output([str(CACHE / f"{name}.exe")], text=True))
          for name in ["band-activity-check", "causal-tone-bank-check"]}
sources = [ROOT / "Demo/SpectrumMotionPrototype" / name for name in
           ["MotionAnalyser.cpp", "MotionAnalyser.h", "BandActivity.h", "CausalToneBank.h"]]
accepted_bars = np.asarray(band_matrix(values, "r19b"), dtype="<f8")
accepted_digest = hashlib.sha256(accepted_bars.tobytes()).hexdigest()
result_path = OUT / "rhythm-iteration7-results.json"
if result_path.exists():
    recorded_digest = json.loads(result_path.read_text(encoding="utf-8")).get("accepted_native_bars_sha256")
    if recorded_digest and accepted_digest != recorded_digest:
        raise ValueError("Accepted native response changed; preserve the approved baseline as a separate variant")
baseline_path = CACHE / "accepted-native-iteration7.npz"
if baseline_path.exists():
    with np.load(baseline_path) as baseline:
        assert np.array_equal(baseline["time"], times) and np.array_equal(baseline["bars"], accepted_bars)
else:
    np.savez_compressed(baseline_path, time=times, bars=accepted_bars)
confirmed_bars = np.asarray(band_matrix(values, "r20b"), dtype="<f8")
confirmed_digest = hashlib.sha256(confirmed_bars.tobytes()).hexdigest()
if result_path.exists():
    recorded_confirmed = json.loads(result_path.read_text(encoding="utf-8")).get("confirmed_covered_bars_sha256")
    if recorded_confirmed and confirmed_digest != recorded_confirmed:
        raise ValueError("Confirmed overlap-covered response changed")
confirmed_path = CACHE / "confirmed-covered-iteration7.npz"
if confirmed_path.exists():
    with np.load(confirmed_path) as baseline:
        assert np.array_equal(baseline["time"], times) and np.array_equal(baseline["bars"], confirmed_bars)
else:
    np.savez_compressed(confirmed_path, time=times, bars=confirmed_bars)
result = {
    "source": "https://www.youtube.com/watch?v=cT2nu16IB3g", "baseline_commit": "6855ab5",
    "previous_rows_0_to_13_max_difference": old_difference,
    "local_stage_rows_0_to_16_max_difference_after_tone_bank": stage_difference,
    "covered_row_20_vs_previous_covered_row_19_max_difference": covered_difference,
    "accepted_native_row": 19,
    "accepted_native_bars_sha256": accepted_digest,
    "accepted_native_reference_file": str(baseline_path.relative_to(ROOT)),
    "confirmed_primary_row": 20,
    "confirmed_covered_bars_sha256": confirmed_digest,
    "confirmed_covered_reference_file": str(confirmed_path.relative_to(ROOT)),
    "previous_control_max_difference": control_difference,
    "causal_prefix": {"seconds": 8, "frames": len(prefix["time"]), "all_fields_max_difference": prefix_difference},
    "property_checks": checks,
    "activity_above_input_max": activity_bound, "local_output_above_continuous_body_max": output_bound,
    "gain_pair": [.5, .25], "raw_amplitude_gain_errors": gain_errors,
    "relative_activity_gain_check": {"domain": "Quarter-gain RMS above -60 dBFS", "frames": int(valid.sum()), "max_error": activity_ratio_gain_error},
    "variable_window_ms": {"minimum": float(values["shortestToneWindowMs"][0]), "maximum": float(values["longestToneWindowMs"][0])},
    "covered_variable_window_ms": {"minimum": float(values["shortestCoveredWindowMs"][0]), "maximum": float(values["longestToneWindowMs"][0])},
    "statistics": statistics, "local_activity_to_body_height_sum_ratio": local_vs_body,
    "source_sha256": {str(path.relative_to(ROOT)): hashlib.sha256(path.read_bytes()).hexdigest() for path in sources},
    "limits": [
        "逐带残差只增加位置选择性；没有证明更多变化就是更好的音乐重音，也没有增加横向搬运。",
        "局部活动与连续谱体仍较接近，必须结合相同原始幅度对照，不能将变高解释成流动改进。",
        "固定窗与变窗 Goertzel 共享音调谱定义；旧 FFT 的带内功率积分属于不同聚合，跨分析器比较不是单变量实验。",
        "音调 RMS 标定检查只针对选定中心频率单音；离中心、多音与宽带信号不与带内总能量等值。",
        "变窗原生响应关闭主分支的额外 attack/release；15% 旧底层仍保留，不能称作完全无记忆的输出。",
        "已认可的短窗快照版本单独保留；最短两 hop 的覆盖版为独立候选，不能混称为同一输出。",
        "两级谐振器匹配覆盖窗在中心频率附近的 group delay，不同时匹配窗形、频率带宽或所有瞬态响应。",
        "新增模式不增加 BPM 或曲目特定频点、时间点；窗口跨度不能当作统一的端到端延迟。",
        "图中按时刻归一化的空间分布仅供诊断，不进入 C++ 算法或网页显示。",
    ],
}
(OUT / "rhythm-iteration7-results.json").write_text(json.dumps(result, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")

mask = (times >= 3) & (times <= 8)
frequencies = [55, 110, 220, 440, 880, 1760, 3520, 7040]
tick_positions = 64 * np.log(np.array(frequencies) / 40) / np.log(12000 / 40)
fig, axes = plt.subplots(3, 2, figsize=(13, 8), layout="constrained", sharex=True, sharey=True)
for position, (row, label) in enumerate([(13, "Shared elastic motion"), (15, "Per-band activity, 103 ms release"), (19, "Variable observation, native response")]):
    matrix = band_matrix(values, f"r{row}b")[mask]
    axes[position, 0].imshow(matrix.T, origin="lower", aspect="auto", extent=(times[mask][0], times[mask][-1], 0, 64), vmin=0, vmax=1, cmap="magma")
    distribution = matrix / np.maximum(matrix.sum(1, keepdims=True), 1e-8)
    axes[position, 1].imshow(distribution.T, origin="lower", aspect="auto", extent=(times[mask][0], times[mask][-1], 0, 64), vmin=0, vmax=.15, cmap="magma")
    axes[position, 0].set(title=f"{label}: actual height [0, 1]", ylabel="Band frequency (Hz)")
    axes[position, 1].set(title="Spatial fraction: diagnostic only [0, 0.15]")
for axis in axes.flat:
    axis.set_yticks(tick_positions, labels=frequencies)
for axis in axes[-1]:
    axis.set_xlabel("Video time (s)")
fig.savefig(FIGURES / "rhythm-iteration7-local-flow.png", dpi=140)
plt.close(fig)

fig, axes = plt.subplots(2, 1, figsize=(12, 6), layout="constrained", sharex=True)
for row, label in [(17, "Fixed window + 6/160 ms"), (18, "Variable window + 6/160 ms"), (19, "Variable window, native main branch")]:
    axes[0].plot(times[mask], values[f"max{row}"][mask], label=label, lw=1)
for row, label in [(13, "Shared elastic motion"), (14, "Per-band, 160 ms"), (15, "Per-band, 103 ms"), (16, "Continuous amplitude control")]:
    axes[1].plot(times[mask], values[f"max{row}"][mask], label=label, lw=1)
axes[0].set(title="Tone representation: isolate observation rule, then remove extra smoothing", ylabel="Maximum display height")
axes[1].set(title="Local activity: same input and spatial kernel", xlabel="Video time (s)", ylabel="Maximum display height")
for axis in axes:
    axis.legend(fontsize=8)
    axis.grid(alpha=.2)
fig.savefig(FIGURES / "rhythm-iteration7-timescales.png", dpi=140)
plt.close(fig)

fig, axes = plt.subplots(3, 2, figsize=(13, 8), layout="constrained", sharex=True)
for position, (row, label) in enumerate([(19, "Accepted native window snapshot"), (20, "Overlapping observation windows"), (21, "Continuous two-pole resonators")]):
    matrix = band_matrix(values, f"r{row}b")[mask]
    axes[position, 0].plot(times[mask], values[f"max{row}"][mask], lw=1)
    axes[position, 0].set(title=label, ylim=(0, 1.05), ylabel="Maximum height")
    axes[position, 0].grid(alpha=.2)
    axes[position, 1].imshow(matrix.T, origin="lower", aspect="auto", extent=(times[mask][0], times[mask][-1], 0, 64), vmin=0, vmax=1, cmap="magma")
    axes[position, 1].set(title="Actual height over time: same fixed scale [0, 1]", ylabel="Band frequency (Hz)")
    axes[position, 1].set_yticks(tick_positions, labels=frequencies)
for axis in axes[-1]:
    axis.set_xlabel("Video time (s)")
fig.savefig(FIGURES / "rhythm-iteration7-native-evolution.png", dpi=140)
plt.close(fig)
print(json.dumps({key: result[key] for key in ["previous_rows_0_to_13_max_difference", "causal_prefix", "property_checks", "raw_amplitude_gain_errors", "variable_window_ms", "statistics", "local_activity_to_body_height_sum_ratio"]}))
