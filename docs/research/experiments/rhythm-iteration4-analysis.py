import hashlib
import json
from pathlib import Path

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
import numpy as np


ROOT = Path(__file__).resolve().parents[3]
CACHE = ROOT / "build/research/rhythm-motion"
old = np.genfromtxt(CACHE / "youtube-cT2nu16IB3g-baseline.csv", delimiter=",", names=True)
values = np.genfromtxt(CACHE / "youtube-cT2nu16IB3g.csv", delimiter=",", names=True)
if len(old) != len(values) or not np.array_equal(old["time"], values["time"]):
    raise ValueError("Baseline timeline differs")
delta = max(float(np.abs(old[f"r{row}b{band}"] - values[f"r{row}b{band}"]).max())
            for row in range(3) for band in range(64))
active = values["time"] > 2.8
metrics = {}
for row, name in [(2, "previous_local"), (3, "common_follow"), (4, "common_impulse")]:
    height = values[f"max{row}"][active]
    metrics[name] = {"median_peak": float(np.median(height)),
                     "peak_p10_over_p90": float(np.quantile(height, .1) / np.quantile(height, .9)),
                     "mean_clipped_fraction": float(values[f"clip{row}"].mean())}
result = {"source": "https://www.youtube.com/watch?v=cT2nu16IB3g",
          "baseline_commit": "afffbf2", "previous_rows_max_absolute_difference": delta,
          "recorded_seconds": float(values["time"][-1]), "active_start_seconds": 2.8,
          "common_event_count": int(values["commonEvents"][-1]), "metrics": metrics,
          "all_output_finite": all(bool(np.isfinite(values[name]).all()) for name in values.dtype.names),
          "analyser_sha256": hashlib.sha256((ROOT / "Demo/SpectrumMotionPrototype/MotionAnalyser.cpp").read_bytes()).hexdigest()}
Path(__file__).with_name("rhythm-iteration4-results.json").write_text(
    json.dumps(result, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")

times = values["time"]
mask = (times > 2.5) & (times < 10)
fig, axes = plt.subplots(2, 1, figsize=(12, 6), layout="constrained")
for row, label in [(2, "Previous local spring"), (3, "Common target following"), (4, "Common velocity impulse")]:
    axes[0].plot(times[mask], values[f"max{row}"][mask], label=label, linewidth=1.2)
axes[0].set(ylabel="Maximum display height", title="Current YouTube input: same frequency layout, different motion drivers")
axes[0].legend(fontsize=8)
axes[0].grid(alpha=.2)
axes[1].plot(times[mask], values["commonAccent"][mask], label="Common event envelope", lw=1)
axes[1].plot(times[mask], values["commonKick"][mask], label="Signed spring displacement", lw=1)
axes[1].set(xlabel="Video time (s)", ylabel="Control amplitude")
axes[1].legend(fontsize=8)
axes[1].grid(alpha=.2)
fig.savefig(ROOT / "docs/research/figures/rhythm-iteration4-motion.png", dpi=140)
plt.close(fig)
print(json.dumps(result, ensure_ascii=True))
