"""Reproduce selected legacy DSP formulas on synthetic data, without audio I/O."""

import json
from pathlib import Path

import matplotlib
import numpy as np

matplotlib.use("Agg")
import matplotlib.pyplot as plt
from matplotlib.font_manager import FontProperties


BASELINE_COMMIT = "9975f0e01be71943b0a8095c4b4e4262af4d0b39"
SAMPLE_RATE = 48000
FRAME_SIZE = 4096
TONE_BIN = 85
TONE_AMPLITUDE = 0.05
OUTPUT_DIR = Path(__file__).resolve().parent


def hann(size):
    return np.hanning(size).astype(np.float32).astype(np.float64)


def halfcomplex(spectrum, size):
    packed = np.empty(size, dtype=np.float64)
    packed[: size // 2 + 1] = spectrum.real
    packed[size // 2 + 1 :] = spectrum.imag[1 : size // 2][::-1]
    return packed


def legacy_magnitudes(spectrum, size):
    packed = halfcomplex(spectrum, size)
    indices = np.arange(size // 2)
    return np.hypot(packed[indices], packed[size // 2 - 1 - indices])


def first_frame_level(magnitude):
    with np.errstate(divide="ignore"):
        return np.clip(0.15 * np.log(magnitude), 0.0, 1.0)


def release_curve(interval_ms):
    values = [1.0]
    speed = 0.01
    while values[-1] > 0.0:
        values.append(max(0.0, values[-1] - speed))
        speed += 0.009
    return np.arange(len(values)) * interval_ms, np.array(values)


def main():
    phase_rows = []
    spectra = {}
    samples = np.arange(FRAME_SIZE)
    for phase_deg in (0, 45, 90):
        signal = TONE_AMPLITUDE * np.cos(
            2 * np.pi * TONE_BIN * samples / FRAME_SIZE + np.deg2rad(phase_deg)
        )
        spectrum = np.fft.rfft(signal * hann(FRAME_SIZE))
        legacy = legacy_magnitudes(spectrum, FRAME_SIZE)
        correct = np.abs(spectrum[: FRAME_SIZE // 2])
        phase_rows.append(
            {
                "phase_deg": phase_deg,
                "correct_tone_magnitude": float(correct[TONE_BIN]),
                "legacy_tone_magnitude": float(legacy[TONE_BIN]),
                "legacy_strongest_magnitude": float(legacy.max()),
                "legacy_display_level_at_tone": float(first_frame_level(legacy[TONE_BIN])),
                "reference_display_level_at_tone": float(first_frame_level(correct[TONE_BIN])),
            }
        )
        spectra[phase_deg] = (legacy, correct)

    mirror_bin = FRAME_SIZE // 2 - 1 - TONE_BIN
    sizes = (1024, 2048, 4096, 8192)
    window_rows = []
    for size in sizes:
        indices = np.arange(size)
        for amplitude in (0.01, 0.1, 0.5):
            signal = amplitude * np.cos(2 * np.pi * 23 * indices / size)
            spectrum = np.fft.rfft(signal * hann(size))
            legacy = legacy_magnitudes(spectrum, size)
            window_rows.append(
                {
                    "frame_size": size,
                    "input_peak_amplitude": amplitude,
                    "legacy_display_level": float(first_frame_level(legacy[23])),
                    "normalized_reference_amplitude": float(2 * abs(spectrum[23]) / hann(size).sum()),
                }
            )

    releases = []
    for interval in (10, 30, 60):
        times, values = release_curve(interval)
        releases.append(
            {
                "interval_ms": interval,
                "steps_to_zero": len(values) - 1,
                "time_to_zero_ms": int(times[-1]),
                "times_ms": times.tolist(),
                "levels": values.tolist(),
            }
        )

    cosine_legacy, cosine_correct = spectra[0]
    result = {
        "baseline_commit": BASELINE_COMMIT,
        "method": "NumPy rFFT, documented FFTW R2HC packing, and selected legacy formulas; not the running application",
        "limitations": [
            "Synthetic mono floating-point data, without WASAPI or PCM quantization",
            "Display level is before provider smoothing, from a zero initial amplitude",
            "Window-size comparison uses a bin-centred tone at each size to isolate gain; physical frequency varies",
            "Release assumes constant intervals and excludes provider smoothing and capture/render latency",
            "No perceptual quality, onset, beat accuracy, or end-to-end latency was measured",
        ],
        "sample_rate_hz": SAMPLE_RATE,
        "frame_size": FRAME_SIZE,
        "window_span_ms": 1000 * FRAME_SIZE / SAMPLE_RATE,
        "tone_bin": TONE_BIN,
        "input_peak_amplitude": TONE_AMPLITUDE,
        "tone_frequency_hz": TONE_BIN * SAMPLE_RATE / FRAME_SIZE,
        "legacy_lookup_coordinate_hz": TONE_BIN * SAMPLE_RATE / (FRAME_SIZE // 2 - 1),
        "legacy_mirror_bin": mirror_bin,
        "legacy_mirror_actual_frequency_hz": mirror_bin * SAMPLE_RATE / FRAME_SIZE,
        "mirror_to_tone_magnitude_ratio": float(cosine_legacy[mirror_bin] / cosine_legacy[TONE_BIN]),
        "phase_experiment": phase_rows,
        "window_gain_experiment": window_rows,
        "release_experiment": releases,
    }
    (OUTPUT_DIR / "spectrum-baseline-results.json").write_text(
        json.dumps(result, ensure_ascii=False, indent=2) + "\n", encoding="utf-8"
    )

    font_path = Path("C:/Windows/Fonts/msyh.ttc")
    if font_path.exists():
        font_name = FontProperties(fname=str(font_path)).get_name()
        plt.rcParams["font.family"] = [font_name, "DejaVu Sans"]
    plt.rcParams["axes.unicode_minus"] = False
    fig, axes = plt.subplots(2, 2, figsize=(13, 8), constrained_layout=True)
    frequencies = np.arange(FRAME_SIZE // 2) * SAMPLE_RATE / FRAME_SIZE
    reference_peak = cosine_correct.max()
    to_db = lambda values: 20 * np.log10(np.maximum(values / reference_peak, 1e-6))
    axes[0, 0].plot(frequencies, to_db(cosine_correct), label="Correct complex magnitude", color="#2166ac")
    axes[0, 0].plot(frequencies, to_db(cosine_legacy), label="Legacy R2HC read", color="#b2182b", alpha=0.8)
    axes[0, 0].set(title="错误读取会产生镜像峰", xlabel="Actual frequency (Hz)", ylabel="Relative magnitude (dB)", ylim=(-100, 5))
    axes[0, 0].legend()

    positions = np.arange(len(phase_rows))
    axes[0, 1].bar(positions - 0.18, [row["reference_display_level_at_tone"] for row in phase_rows], 0.36, label="Correct read, same display formula", color="#2166ac")
    axes[0, 1].bar(positions + 0.18, [row["legacy_display_level_at_tone"] for row in phase_rows], 0.36, label="Legacy R2HC read", color="#b2182b")
    axes[0, 1].set(title="同幅单音仅改变相位", xlabel="Phase (degrees)", ylabel="Initial display level", xticks=positions, xticklabels=[row["phase_deg"] for row in phase_rows], ylim=(0, 0.8))
    axes[0, 1].legend(fontsize=8)

    for amplitude in (0.01, 0.1, 0.5):
        selected = [row for row in window_rows if row["input_peak_amplitude"] == amplitude]
        axes[1, 0].plot([row["frame_size"] for row in selected], [row["legacy_display_level"] for row in selected], marker="o", label=f"Input peak {amplitude}")
    axes[1, 0].set(title="缺少窗增益归一化：改变 N 就改变高度", xlabel="Frame size N", ylabel="Initial display level", ylim=(0, 1.05))
    axes[1, 0].legend()

    for release in releases:
        axes[1, 1].plot(release["times_ms"], release["levels"], marker=".", label=f"{release['interval_ms']} ms per update")
    axes[1, 1].set(title="按调用次数衰减：响应时长依赖调度", xlabel="Elapsed time (ms)", ylabel="Analyzer level", ylim=(0, 1.05))
    axes[1, 1].legend()
    for axis in axes.flat:
        axis.grid(alpha=0.2)
    fig.suptitle("SpectrumEngine：旧 DSP 公式的合成信号复现（非实机音画测试）", fontsize=14)
    fig.savefig(OUTPUT_DIR / "spectrum-baseline.png", dpi=160)
    plt.close(fig)

    print(json.dumps({key: value for key, value in result.items() if key not in ("window_gain_experiment", "release_experiment", "limitations")}, indent=2))
    print("Release intervals and time to zero:", [(row["interval_ms"], row["time_to_zero_ms"]) for row in releases])


if __name__ == "__main__":
    main()
