"""Compare source-aligned control probes from completed cadence WAV exports."""

from __future__ import annotations

import argparse
import json
import math
import os
from pathlib import Path
from typing import Any

os.environ.setdefault("OPENBLAS_NUM_THREADS", "1")

import numpy as np
import soundfile as sf


HOP = 1024
WINDOW = 2048
RATE = 44100
SOURCES = ("drums", "bass", "other", "vocals")


def features(audio: np.ndarray) -> tuple[np.ndarray, np.ndarray, list[int]]:
    count = len(audio) // HOP
    audio = audio[:count * HOP].astype(np.float64)
    rms = np.sqrt(np.mean(audio.reshape(count, HOP, 2) ** 2, axis=(1, 2)))
    padded = np.pad(audio, ((WINDOW - HOP, 0), (0, 0)))
    windows = np.lib.stride_tricks.sliding_window_view(padded, WINDOW, axis=0)[::HOP]
    complex_spectrum = np.fft.rfft(windows * np.hanning(WINDOW), axis=-1)
    magnitude = np.sqrt(np.mean(np.abs(complex_spectrum) ** 2, axis=1))
    compressed = np.log1p(magnitude)
    novelty = np.mean(np.maximum(compressed - np.vstack((compressed[:1], compressed[:-1])), 0), axis=1)
    events: list[int] = []
    last = -3
    for index, value in enumerate(novelty):
        history = novelty[max(0, index - 43):index]
        median = float(np.median(history)) if len(history) else 0.0
        deviation = float(np.median(np.abs(history - median))) if len(history) else 0.0
        if value > median + 3 * deviation + 1e-4 and rms[index] > 1e-4 and index - last >= 3:
            events.append(index)
            last = index
    return rms, novelty, events


def curve_difference(value: np.ndarray, reference: np.ndarray) -> dict[str, Any]:
    value, reference = value.astype(np.float64), reference.astype(np.float64)
    norm = max(float(np.sqrt(np.mean(reference ** 2))), 1e-20)
    value_centered, reference_centered = value - value.mean(), reference - reference.mean()
    denominator = float(np.linalg.norm(value_centered) * np.linalg.norm(reference_centered))
    return {"relativeRmsError": float(np.sqrt(np.mean((value - reference) ** 2)) / norm),
            "correlation": float(np.dot(value_centered, reference_centered) / denominator) if denominator > 1e-20 else None}


def match_events(events: list[int], reference: list[int], tolerance: int) -> dict[str, Any]:
    available = set(range(len(reference)))
    deltas = []
    for event in events:
        choices = [index for index in available if abs(reference[index] - event) <= tolerance]
        if choices:
            selected = min(choices, key=lambda index: abs(reference[index] - event))
            available.remove(selected)
            deltas.append((event - reference[selected]) * HOP / RATE * 1000)
    matched = len(deltas)
    precision = matched / len(events) if events else (1.0 if not reference else 0.0)
    recall = matched / len(reference) if reference else (1.0 if not events else 0.0)
    return {"candidateEvents": len(events), "referenceEvents": len(reference), "matched": matched,
            "precisionToK1": precision, "recallToK1": recall,
            "f1ToK1": 2 * precision * recall / (precision + recall) if precision + recall else 0.0,
            "matchedSourceDeltaMs": float(np.median(deltas)) if deltas else None}


def event_age(events: list[int], timeline: list[dict[str, Any]]) -> dict[str, float | None]:
    ages = []
    row = 0
    for event in events:
        sample = (event + 1) * HOP - 1
        while row < len(timeline) and timeline[row]["outputEndFrame"] <= sample:
            row += 1
        if row < len(timeline) and timeline[row]["outputStartFrame"] <= sample:
            ages.append((timeline[row]["completionTimeSeconds"] - (sample + 1) / RATE) * 1000)
    return {"p50": float(np.percentile(ages, 50)) if ages else None,
            "p95": float(np.percentile(ages, 95)) if ages else None}


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--runs", type=Path, nargs="+", required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--startup-exclusion", type=float, default=3.9)
    parser.add_argument("--match-ms", type=float, default=50)
    args = parser.parse_args()
    start = math.ceil(args.startup_exclusion * RATE / HOP)
    tolerance = math.floor(args.match_ms * RATE / HOP / 1000)
    report: dict[str, Any] = {
        "note": "Source-aligned control probes relative to K=1 estimates, not source ground truth or the product onset detector. Playback of WAVs hides actual availability delay.",
        "hopFrames": HOP, "hopMs": HOP / RATE * 1000, "windowFrames": WINDOW,
        "window": "Hann, causal trailing 2048 samples", "sampleRate": RATE,
        "startupExclusionSeconds": args.startup_exclusion,
        "onsetProbe": "mean positive log1p magnitude change; previous 43 frames median+3*MAD+1e-4; RMS gate1e-4; refractory3 frames; no future peak confirmation",
        "matchToleranceFrames": tolerance, "matchToleranceMs": tolerance * HOP / RATE * 1000,
        "runs": {},
    }
    for run in args.runs:
        metadata = json.loads((run / "results.json").read_text(encoding="utf-8"))
        factors = sorted(int(factor) for factor in metadata["profiles"])
        run_data: dict[str, Any] = {"label": run.name, "metrics": {}, "curves": {}}
        for source in SOURCES:
            prepared: dict[int, Any] = {}
            for factor in factors:
                audio, rate = sf.read(run / f"k{factor}" / f"{source}.wav", always_2d=True, dtype="float32")
                if rate != RATE or audio.shape[1] != 2:
                    parser.error("Expected stereo 44.1 kHz WAVs")
                prepared[factor] = features(audio)
            end = min(len(value[0]) for value in prepared.values())
            reference_rms, reference_novelty, reference_events = prepared[1]
            reference_events = [event for event in reference_events if start <= event < end]
            run_data["metrics"][source], run_data["curves"][source] = {}, {}
            for factor in factors:
                rms, novelty, events = prepared[factor]
                events = [event for event in events if start <= event < end]
                timeline = [json.loads(line) for line in (run / f"k{factor}" / "timeline.jsonl").read_text(encoding="utf-8").splitlines()]
                metrics = {"rms": curve_difference(rms[start:end], reference_rms[start:end]),
                           "spectralNovelty": curve_difference(novelty[start:end], reference_novelty[start:end]),
                           "onset": match_events(events, reference_events, tolerance),
                           "eventAvailabilityAgeMs": event_age(events, timeline)}
                run_data["metrics"][source][str(factor)] = metrics
                run_data["curves"][source][str(factor)] = {
                    "rms": rms[:end].round(7).tolist(), "novelty": novelty[:end].round(7).tolist(), "events": events}
        report["runs"][run.name] = run_data
    args.output.mkdir(parents=True, exist_ok=True)
    payload = json.dumps(report, ensure_ascii=False, separators=(",", ":"))
    (args.output / "controls.json").write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")
    page = r'''<!doctype html><html lang="zh-CN"><meta charset="utf-8"><title>Cadence 控制量对照</title>
<style>body{background:#101722;color:#dce7f2;font:15px/1.6 system-ui;max-width:1200px;margin:30px auto;padding:0 20px}select{background:#1d2c40;color:inherit;padding:8px;border:1px solid #48627e;border-radius:6px;margin-right:12px}canvas{width:100%;height:230px;background:#141f2d;border-radius:8px;margin:10px 0}table{border-collapse:collapse;width:100%;font-size:13px}td,th{padding:8px;text-align:left;border-bottom:1px solid #33465c}.muted{color:#9bacc1}h1{font-size:25px}</style>
<h1>Cadence · 控制量与可用时间</h1><p class="muted">相对 K=1 的估计对照，不是 ground truth，也不是产品 Onset detector。曲线按源音频时间对齐；批等待另看 event age，WAV 试听本身不会体现等待。</p>
<select id="run"></select><select id="source"><option>vocals</option><option>drums</option><option>bass</option><option>other</option></select>
<div id="legend"></div><div>23.2 ms RMS envelope</div><canvas id="rms" width="1500" height="280"></canvas><div>Spectral positive change 与 causal trigger</div><canvas id="novelty" width="1500" height="280"></canvas><div id="table"></div><p class="muted">Hann FFT 2048，hop1024，RMS1024 samples；startup前3.9s不参与指标，事件匹配容差46.4ms。Onset F1仅表示与同一 detector 的K1结果接近程度。</p>
<script>const data=__DATA__,r=document.querySelector('#run'),s=document.querySelector('#source'),colors={'1':'#e7edf5','2':'#70dfc0','4':'#f1c477','8':'#c89af0'};for(const key of Object.keys(data.runs)){const o=document.createElement('option');o.value=key;o.textContent=key;r.append(o)}
function draw(id,key,curves){const c=document.querySelector('#'+id),ctx=c.getContext('2d'),w=c.width,h=c.height;ctx.clearRect(0,0,w,h);let max=1e-9;for(const v of Object.values(curves))for(const n of v[key])max=Math.max(max,n);const count=curves['1'][key].length;for(const [k,v]of Object.entries(curves)){ctx.strokeStyle=colors[k];ctx.lineWidth=k==='1'?2:1.4;ctx.beginPath();v[key].forEach((n,i)=>{const x=i/(count-1)*w,y=h-20-n/max*(h-40);i?ctx.lineTo(x,y):ctx.moveTo(x,y)});ctx.stroke();if(key==='novelty'){ctx.fillStyle=colors[k];for(const i of v.events)ctx.fillRect(i/(count-1)*w,Number(k)*4,2,6)}}ctx.fillStyle='#92a5bc';ctx.font='16px system-ui';ctx.fillText('0s',8,h-3);ctx.fillText((count*data.hopFrames/data.sampleRate).toFixed(2)+'s',w-75,h-3)}
function fmt(x,n=3){return x===null?'—':x.toFixed(n)}function render(){const d=data.runs[r.value],m=d.metrics[s.value];document.querySelector('#legend').innerHTML=Object.keys(m).map(k=>`<span style="color:${colors[k]};margin-right:22px">K=${k}</span>`).join('');draw('rms','rms',d.curves[s.value]);draw('novelty','novelty',d.curves[s.value]);document.querySelector('#table').innerHTML='<table><tr><th>K</th><th>RMS corr / relative error</th><th>Novelty corr</th><th>Onset F1 / events</th><th>Event age p50 / p95</th></tr>'+Object.entries(m).map(([k,v])=>`<tr><td>${k}</td><td>${fmt(v.rms.correlation)} / ${fmt(v.rms.relativeRmsError)}</td><td>${fmt(v.spectralNovelty.correlation)}</td><td>${fmt(v.onset.f1ToK1)} / ${v.onset.candidateEvents}</td><td>${fmt(v.eventAvailabilityAgeMs.p50,1)} / ${fmt(v.eventAvailabilityAgeMs.p95,1)} ms</td></tr>`).join('')+'</table>'}r.onchange=s.onchange=render;render();</script></html>'''
    (args.output / "review.html").write_text(page.replace("__DATA__", payload), encoding="utf-8")
    print(f"RESULT {args.output / 'controls.json'}")
    print(f"REVIEW {args.output / 'review.html'}")


if __name__ == "__main__":
    main()
