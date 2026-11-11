import hashlib
import json
from pathlib import Path

import imageio_ffmpeg
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
import numpy as np
from scipy.io import wavfile


ROOT = Path(__file__).resolve().parents[3]
CACHE = ROOT / "build/research/rhythm-motion"
VIDEO = ROOT / "build/research/youtube-cT2nu16IB3g"
values = np.genfromtxt(CACHE / "youtube-cT2nu16IB3g.csv", delimiter=",", names=True)
old = np.genfromtxt(CACHE / "youtube-cT2nu16IB3g-iteration4.csv", delimiter=",", names=True)
times = values["time"]
assert np.array_equal(times, old["time"])
delta = max(float(np.abs(values[f"r{row}b{band}"] - old[f"r{row}b{band}"]).max())
            for row in range(5) for band in range(64))
first = np.flatnonzero(values["commonImpulse"] > 0)[0]
first_window = np.flatnonzero((times >= times[first]) & (times < times[first] + .22))
metrics = {}
for row, label in [(4, "velocity_slow_shape"), (5, "snap_slow_shape"),
                   (7, "snap_fast_shape"), (6, "continuous_raw_fast_shape")]:
    peak = first_window[np.argmax(values[f"max{row}"][first_window])]
    height = values[f"max{row}"][times > 2.8]
    metrics[label] = {
        "first_peak_delay_ms": float((times[peak] - times[first]) * 1000),
        "first_peak_height": float(values[f"max{row}"][peak]),
        "median_peak": float(np.median(height)),
        "p10_over_p90": float(np.quantile(height, .1) / np.quantile(height, .9)),
        "mean_clipped_fraction": float(values[f"clip{row}"].mean()),
    }

rate, pcm = wavfile.read(VIDEO / "reference.wav")
hop = round(rate * .005)
audio_rms = np.array([np.sqrt(np.mean(pcm[i:i+hop].astype(float)**2)) for i in range(0, len(pcm)-hop, hop)])
audio_onsets = {str(threshold): float(np.flatnonzero(audio_rms > threshold)[0] * hop / rate)
                for threshold in [.0005, .003, .01]}
channel_checks = {}
for time in [3.0, 3.5, 4.8]:
    samples = pcm[int(time * rate) - 8192:int(time * rate)].astype(float)
    spectrum = np.fft.rfft(samples * np.hanning(len(samples))[:, None], axis=0)
    stereo_power = np.mean(np.abs(spectrum) ** 2, axis=1)
    mono_power = np.abs(np.mean(spectrum, axis=1)) ** 2
    index = round(55 * 8192 / rate)
    channel_checks[str(time)] = float(mono_power[index] / stereo_power[index])
video_onsets = {}
frames = imageio_ffmpeg.read_frames(str(VIDEO / "reference.mp4"), pix_fmt="rgb24")
metadata = next(frames)
for index, raw in enumerate(frames):
    time = index / metadata["fps"]
    if time > 4:
        break
    pixels = np.frombuffer(raw, np.uint8).reshape(metadata["size"][1], metadata["size"][0], 3)
    crop = pixels[120:340, 10:1260].astype(int)
    maximum, minimum = crop.max(2), crop.min(2)
    for threshold in [140, 180, 220]:
        key = str(threshold)
        if key not in video_onsets and np.any((maximum > threshold) & ((maximum - minimum) > 60)):
            video_onsets[key] = time
frames.close()

result = {
    "source": "https://www.youtube.com/watch?v=cT2nu16IB3g",
    "baseline_commit": "2e554c6", "previous_rows_0_to_4_max_difference": delta,
    "first_event_seconds": float(times[first]), "metrics": metrics,
    "input_audio_onset_by_5ms_rms": audio_onsets,
    "reference_visible_onset_by_rgb_threshold": video_onsets,
    "video_fps": metadata["fps"],
    "mono_to_stereo_power_ratio_near_55hz": channel_checks,
    "current_fft_bin_spacing_hz": rate / 2048,
    "limits": [
        "首个重音的达峰时间不是整首音乐的统一延迟。连续幅度分支与归一化分支的峰值时刻不能直接当作检测延迟比较。",
        "画面与音量门限的首次变化只记录素材特征；30fps、发光、AAC编码和源片剪辑均有限制，不能据此推断AE内部前视算法。",
        "仅使用当前指定视频，未逐帧拟合参照柱高，未改变原视频的音画偏移。"
    ],
    "analyser_sha256": hashlib.sha256((ROOT / "Demo/SpectrumMotionPrototype/MotionAnalyser.cpp").read_bytes()).hexdigest(),
}
Path(__file__).with_name("rhythm-iteration5-results.json").write_text(
    json.dumps(result, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")

fig, axes = plt.subplots(2, 1, figsize=(12, 6), layout="constrained")
mask = (times > 2.65) & (times < 3.25)
for row, label in [(4, "Velocity + slow shape"), (5, "Snap + slow shape"), (7, "Snap + fast shape")]:
    axes[0].plot(times[mask], values[f"max{row}"][mask], label=label)
axes[0].axvline(times[first], color="gray", ls="--", lw=.8)
axes[0].set(title="First accent: isolate motion attack and shape attack", ylabel="Maximum display height")
axes[0].legend(fontsize=8)
axes[0].grid(alpha=.2)
mask = (times > 3) & (times < 8)
for row, label in [(4, "Previous velocity impulse"), (7, "Snap + fast shape"), (6, "Continuous loudness x raw shape")]:
    axes[1].plot(times[mask], values[f"max{row}"][mask], label=label, lw=1.1)
axes[1].set(xlabel="Video time (s)", ylabel="Maximum display height", title="Same music: event motion versus continuous amplitude modulation")
axes[1].legend(fontsize=8)
axes[1].grid(alpha=.2)
fig.savefig(ROOT / "docs/research/figures/rhythm-iteration5-motion.png", dpi=140)
plt.close(fig)
print(json.dumps(result, ensure_ascii=True))
