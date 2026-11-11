import hashlib
import json
from pathlib import Path

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
import numpy as np
from PIL import Image


ROOT = Path(__file__).resolve().parents[3]
CACHE = ROOT / "build/research/motion-evidence-audit"
REFERENCE = ROOT / "build/research/ae-reference-bv1nuUnBmEXx"
OUTPUT = Path(__file__).with_name("spectrum-motion-audit-results.json")
FIGURE = ROOT / "docs/research/figures/spectrum-motion-audit.png"
LABELS = ["dB", "Magnitude", "Power", "Average", "Peak envelope", "Shaped", "Accent gain"]


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def capture_metrics(path):
    values = np.loadtxt(path, delimiter=",", skiprows=1).reshape(-1, 7, 121)
    bars = values[:, :, 5:]
    pairs = {}
    for first, second in [(0, 1), (1, 3), (1, 4), (4, 5), (5, 6)]:
        a, b = bars[:, first], bars[:, second]
        norm = np.linalg.norm(a, axis=1) * np.linalg.norm(b, axis=1)
        active = norm > 1e-6
        cosine = (a[active] * b[active]).sum(axis=1) / norm[active]
        pairs[f"rows_{first + 1}_{second + 1}"] = {
            "mean_absolute_height_difference": float(np.abs(a - b).mean()),
            "median_spatial_cosine": float(np.median(cosine)),
            "mean_height_time_correlation": float(np.corrcoef(a.mean(1), b.mean(1))[0, 1]),
        }
    peak_bands = [int((frequency - 20) / 1880 * 116) for frequency in [250, 590, 850, 1320, 1680]]
    peaks = np.array([bars[:, 5, band - 2:band + 3].max(1) for band in peak_bands]).T
    active = peaks.min(1) > 0.02
    return values, {
        "captured_frames": int(len(values)),
        "last_time": float(values[-1, 0, 0]),
        "time_step": float(np.median(np.diff(values[:, 0, 0]))),
        "pairs": pairs,
        "mean_target_clipped_fraction_per_row": values[:, :, 4].mean(0).tolist(),
        "row6_fixed_frequency_peak_time_correlation": np.corrcoef(peaks[active].T).tolist(),
    }


def image_peaks(milliseconds, threshold):
    path = REFERENCE / f"frame-{milliseconds}.bmp"
    pixels = np.asarray(Image.open(path).convert("RGB"), dtype=float)
    heights = []
    for left, right in [(135, 190), (240, 290)]:
        crop = pixels[80:222, left:right]
        maximum, minimum = crop.max(2), crop.min(2)
        mask = (maximum > threshold) & ((maximum - minimum) > 20)
        yy, _ = np.where(mask)
        heights.append(int(224 - (80 + yy.min())) if yy.size else 0)
    return heights


diagnostic, diagnostic_metrics = capture_metrics(CACHE / "clusters.csv")
mixed, mixed_metrics = capture_metrics(CACHE / "published-mix.csv")
frame_measurements = [
    {"time": ms / 1000, "peak_height_pixels": image_peaks(ms, 170)}
    for ms in range(250, 6000, 250)
]
results = {
    "date": "2026-11-11",
    "source_code_sha256": {
        str(path.relative_to(ROOT)): digest(path)
        for path in [ROOT / "Demo/SpectrumMotionPrototype/MotionAnalyser.cpp",
                     ROOT / "Demo/SpectrumMotionPrototype/MotionAnalyser.h",
                     ROOT / "Demo/SpectrumMotionPrototype/AudioSession.cpp"]
    },
    "published_mp4_sha256": digest(REFERENCE / "reference.mp4"),
    "controls": {"fft": 4096, "sample_rate": 48000, "bands": 116, "low_hz": 20,
                 "high_hz": 1900, "spacing": "linear", "peak_width": 3.2,
                 "contrast": 1.3, "floor": 0.02, "attack_ms": 6, "release_ms": 110,
                 "adapt": True, "gain_db": 0},
    "clusters": diagnostic_metrics,
    "published_mix": mixed_metrics,
    "image_measurement": {
        "windows_x": [[135, 190], [240, 290]], "window_y": [80, 222], "baseline_y": 224,
        "threshold": {"max_rgb_gt": 170, "rgb_range_gt": 20},
        "frames": frame_measurements,
        "threshold_sensitivity": {
            str(ms): {str(threshold): image_peaks(ms, threshold) for threshold in [140, 170, 200]}
            for ms in [1500, 4500]
        },
    },
    "limits": [
        "图片高度是发光及压缩后像素近似值，不是原始频带幅度；测量不能恢复 AE 算法。",
        "公开视频音轨包含讲解混音，不保证等于左上效果制作时使用的纯音乐。",
        "0.25 秒抽帧不能测量 attack/release 或证明反弹。",
        "输出相关性用于解释雷同，不能当作与目标的观感验收。",
    ],
}
OUTPUT.write_text(json.dumps(results, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")

fig, axes = plt.subplots(1, 3, figsize=(15, 4), layout="constrained")
for ax, values, title in [
    (axes[0], diagnostic, "Current output: shared-envelope diagnostic"),
    (axes[1], mixed, "Current output: published audio mix"),
]:
    index = np.argmin(np.abs(values[:, 0, 0] - 1.5))
    frequencies = 20 + (np.arange(116) + 0.5) * 1880 / 116
    for row, label in enumerate(LABELS):
        ax.plot(frequencies, values[index, row, 5:], label=f"{row+1} {label}", lw=1.1)
    ax.set(title=f"{title}\nt = {values[index, 0, 0]:.3f} s", xlabel="Frequency (Hz)", ylabel="Display height")
    ax.set_ylim(0, 1.04)
    ax.legend(fontsize=7, loc="upper right")
    ax.grid(alpha=0.2)
times = [frame["time"] for frame in frame_measurements]
heights = np.array([frame["peak_height_pixels"] for frame in frame_measurements])
axes[2].plot(times, heights[:, 0], "o-", label="Left peak: x 135-190", ms=3)
axes[2].plot(times, heights[:, 1], "o-", label="Middle peak: x 240-290", ms=3)
axes[2].set(title="Reference image measurements\nGlow/compression included; 0.25 s sampling",
            xlabel="Video time (s)", ylabel="Approximate peak height (pixels)")
axes[2].legend(fontsize=8)
axes[2].grid(alpha=0.2)
fig.savefig(FIGURE, dpi=150)
plt.close(fig)
print(json.dumps({"clusters": diagnostic_metrics["pairs"], "published_mix": mixed_metrics["pairs"],
                  "image_checks": results["image_measurement"]["threshold_sensitivity"]}, indent=2))
