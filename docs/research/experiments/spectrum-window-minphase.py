import json
import argparse
from pathlib import Path
import numpy as np

rate = 44100
rows = []
for frequency in (50, 80, 220, 1000):
    band = int(np.log(frequency / 40) / np.log(300) * 256)
    low = 40 * 300 ** (band / 256)
    high = 40 * 300 ** ((band + 1) / 256)
    length = int(np.clip(rate / (high - low + rate / 8192), 512, 8192))
    window = np.hanning(length)
    count = 1 << 18
    magnitude = np.abs(np.fft.rfft(window, count))
    cepstrum = np.fft.irfft(np.log(np.maximum(magnitude, magnitude.max() * 1e-10)), count)
    lifter = np.zeros(count)
    lifter[0] = cepstrum[0]
    lifter[1:count // 2] = 2 * cepstrum[1:count // 2]
    lifter[count // 2] = cepstrum[count // 2]
    kernel = np.fft.irfft(np.exp(np.fft.rfft(lifter)), count)[:length]
    kernel *= window.sum() / kernel.sum()
    actual = np.abs(np.fft.rfft(kernel, count))
    indices = np.arange(length)
    center = lambda x: float((indices * x * x).sum() / (x * x).sum() / rate * 1000)
    rows.append({
        "frequencyHz": frequency,
        "windowLength": length,
        "originalEnergyCentroidMs": center(window),
        "minPhaseEnergyCentroidMs": center(kernel),
        "centroidImprovementMs": center(window) - center(kernel),
        "maxMagnitudeErrorRelativeToDc": float(np.max(np.abs(actual - magnitude)) / magnitude[0]),
        "note": "Homomorphic full-magnitude prototype; energy centroid, not end-to-end or visual response measurement"
    })
result = {"rate": rate, "bands": 256, "fftLength": count, "logMagnitudeFloorRelative": 1e-10, "rows": rows}
parser = argparse.ArgumentParser()
parser.add_argument("--output", default="build/visual-latency/window-minphase.json")
args = parser.parse_args()
path = Path(args.output)
path.parent.mkdir(parents=True, exist_ok=True)
path.write_text(json.dumps(result, indent=2), encoding="utf-8")
print(json.dumps(result, indent=2))
