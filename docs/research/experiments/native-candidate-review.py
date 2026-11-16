"""Create an offline, silent-by-default native stem comparison report."""

from __future__ import annotations

import argparse
import json
import math
import os
from pathlib import Path
import re
import time
from typing import Any

os.environ["OPENBLAS_NUM_THREADS"] = "1"
os.environ["MKL_NUM_THREADS"] = "1"

import numpy as np
import soundfile as sf


RATE, HOP, WINDOW = 44100, 1024, 2048
SOURCES = ("vocals", "drums", "bass", "other", "mixture")


def read_json(path: Path) -> Any:
    return json.loads(path.read_text(encoding="utf-8"))


def feature_probe(audio: np.ndarray, start: float, end: float) -> dict[str, Any]:
    count = len(audio) // HOP
    audio = audio[:count * HOP].astype(np.float64)
    rms = np.sqrt(np.mean(audio.reshape(count, HOP, 2) ** 2, axis=(1, 2)))
    padded = np.pad(audio, ((WINDOW - HOP, 0), (0, 0)))
    windows = np.lib.stride_tricks.sliding_window_view(padded, WINDOW, axis=0)[::HOP]
    transform = np.fft.rfft(windows * np.hanning(WINDOW), axis=-1)
    power = np.mean(np.abs(transform) ** 2, axis=1)
    compressed = np.log1p(np.sqrt(power))
    novelty = np.mean(np.maximum(compressed - np.vstack((compressed[:1], compressed[:-1])), 0), axis=1)
    frequency = np.fft.rfftfreq(WINDOW, 1 / RATE)
    edges = np.geomspace(40, 20000, 34)
    log_frequency, log_edges = np.log(np.maximum(frequency, 1)), np.log(edges)
    filters = []
    for index in range(32):
        left = (log_frequency - log_edges[index]) / (log_edges[index + 1] - log_edges[index])
        right = (log_edges[index + 2] - log_frequency) / (log_edges[index + 2] - log_edges[index + 1])
        weights = np.maximum(0, np.minimum(left, right))
        filters.append(weights / max(float(weights.sum()), 1e-20))
    band_power = power @ np.asarray(filters).T
    band_shape = band_power / np.maximum(band_power.sum(axis=1, keepdims=True), 1e-20)
    events, last = [], -3
    for index, value in enumerate(novelty):
        previous = novelty[max(0, index - 43):index]
        median = float(np.median(previous)) if len(previous) else 0.0
        mad = float(np.median(np.abs(previous - median))) if len(previous) else 0.0
        if value > median + 3 * mad + 1e-4 and rms[index] > 1e-4 and index - last >= 3:
            events.append(index)
            last = index
    times = (np.arange(count) + 1) * HOP / RATE
    selected = (times >= start) & (times <= end)
    indices = np.flatnonzero(selected)
    if not len(indices):
        raise ValueError("No analysis frames in the requested common interval")
    first, stop = int(indices[0]), int(indices[-1]) + 1
    chosen_events = [event - first for event in events if first <= event < stop]
    mean_power = band_power[selected].mean(axis=0)
    mean_shape = mean_power / max(float(mean_power.sum()), 1e-20)
    return {"rms": rms[selected], "novelty": novelty[selected], "shape": band_shape[selected],
            "events": chosen_events, "times": times[selected], "bandCenters": edges[1:-1],
            "meanBandDb": 10 * np.log10(np.maximum(mean_shape, 1e-10))}


def correlation(left: np.ndarray, right: np.ndarray) -> float | None:
    left, right = left - left.mean(), right - right.mean()
    denominator = float(np.linalg.norm(left) * np.linalg.norm(right))
    return float(np.clip(np.dot(left, right) / denominator, -1, 1)) if denominator > 1e-20 else None


def event_match(candidate: list[int], reference: list[int]) -> dict[str, Any]:
    available, matched = set(range(len(reference))), 0
    for event in candidate:
        choices = [index for index in available if abs(event - reference[index]) <= 2]
        if choices:
            selected = min(choices, key=lambda index: abs(event - reference[index]))
            available.remove(selected)
            matched += 1
    denominator = len(candidate) + len(reference)
    return {"candidate": len(candidate), "reference": len(reference), "matched": matched,
            "f1": 2 * matched / denominator if denominator else 1.0}


def describe_cases(args: argparse.Namespace) -> list[dict[str, Any]]:
    deadline = time.monotonic() + args.wait_seconds
    previous = -1
    while True:
        complete = []
        for matrix_path in sorted(args.native_root.glob("*/matrix.json")):
            if matrix_path.parent.name == "scnet-short-cpu" and not args.include_short_cpu:
                continue
            try:
                matrix = read_json(matrix_path)
            except (OSError, json.JSONDecodeError):
                continue
            for key, profile in matrix.get("profiles", {}).items():
                folder = matrix_path.parent / key
                summary = folder / "summary.json"
                if (profile.get("exitCode") == 0 and summary.is_file()
                        and all((folder / f"{name}.wav").is_file() for name in SOURCES)):
                    complete.append(summary)
        complete.sort()
        if len(complete) != previous:
            print(f"Completed native recordings: {len(complete)} / {args.expect_native}", flush=True)
            previous = len(complete)
        if len(complete) >= args.expect_native:
            break
        if time.monotonic() >= deadline:
            raise RuntimeError("Native recordings are incomplete; existing historical reports were not changed")
        time.sleep(5)
    cases = []
    for path in complete:
        summary = read_json(path)
        folder, group = path.parent, path.parent.parent.name
        match = re.fullmatch(r"context-([0-9.]+)-k([0-9]+)", folder.name)
        if not match:
            continue
        if abs(float(summary.get("firstSourceTime", -1))) > 1e-9:
            raise ValueError(f"Nonzero source origin: {path}")
        for field in ("unexpectedGaps", "droppedInputFrames", "droppedOutputFrames"):
            if summary.get(field, 0):
                raise ValueError(f"Cannot compare discontinuous recording ({field}): {path}")
        context, hops = float(match[1]), int(match[2])
        identifier = f"native-{group}-{folder.name}"
        precision = "FP16" if "fp16" in group or "-fp16" in Path(summary.get("model", "")).stem else "FP32"
        family = "SCNet" if group.startswith("scnet") else "HT-Demucs"
        provider = summary.get("provider", "unknown")
        margin = int(summary.get("marginHops", 0))
        label = f"{family} {precision} · {provider} · {context:g}s · K{hops} · margin{margin}"
        adapters = summary.get("gpuAdapters")
        if isinstance(adapters, list):
            all_zero = all(row.get("localMiB", 0) == 0 and row.get("nonlocalMiB", 0) == 0 for row in adapters)
            memory_scope = "all-adapters-zero" if all_zero else "selected-adapter-dxgi"
        else:
            memory_scope = "legacy-duplicate-adapter-sum"
        cases.append({"id": identifier, "label": label, "folder": folder, "summary": summary,
                      "family": family, "precision": precision, "context": context,
                      "hops": hops, "margin": margin, "provider": provider, "kind": "native",
                      "memoryAccounting": memory_scope, "experimental": group == "scnet-short-cpu"})
    for base in (23, 93):
        folder = args.python_root / f"run-latency{base}" / "k1"
        metadata = read_json(folder.parent / "results.json")
        cases.append({"id": f"python-ht-{base}-k1", "label": f"HT Python K1 · {base} base · estimate reference",
                      "folder": folder, "summary": metadata["profiles"]["1"], "family": "HT-Demucs",
                      "precision": "FP32", "context": 3.9, "hops": 1,
                      "margin": 0 if base == 23 else 3, "kind": "python reference",
                      "provider": "PyTorch CUDA", "memoryAccounting": "not-recorded", "experimental": False})
    return cases


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--native-root", type=Path, required=True)
    parser.add_argument("--python-root", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--start", type=float, default=3.9)
    parser.add_argument("--end", type=float, default=20.8)
    parser.add_argument("--expect-native", type=int)
    parser.add_argument("--wait-seconds", type=float, default=0)
    parser.add_argument("--include-short-cpu", action="store_true")
    args = parser.parse_args()
    if args.expect_native is None:
        args.expect_native = 11 if args.include_short_cpu else 10
    if args.end <= args.start or args.start < 0:
        parser.error("The common interval must be positive and non-empty")
    if args.output.resolve() == args.native_root.resolve():
        parser.error("Use a new report directory; recordings are read-only")
    cases = describe_cases(args)
    first_frame, last_frame = round(args.start * RATE), round(args.end * RATE)
    audio_data: dict[str, Any] = {}
    probes: dict[str, Any] = {}
    peak = 0.0
    for case in cases:
        identifier = case["id"]
        audio_data[identifier], probes[identifier] = {}, {}
        print(f"Reading completed recording: {case['label']}", flush=True)
        for source in SOURCES:
            path = case["folder"] / f"{source}.wav"
            audio, rate = sf.read(path, always_2d=True, dtype="float32")
            if rate != RATE or audio.shape[1] != 2 or len(audio) < last_frame:
                raise ValueError(f"Insufficient or mismatched common coverage: {path}")
            if not np.isfinite(audio).all():
                raise ValueError(f"Non-finite samples: {path}")
            crop = audio[first_frame:last_frame].copy()
            audio_data[identifier][source] = crop
            probes[identifier][source] = feature_probe(audio[:last_frame + HOP], args.start, args.end)
            peak = max(peak, float(np.abs(crop).max()))
    baseline_mix = audio_data["python-ht-23-k1"]["mixture"]
    for case in cases:
        error = float(np.abs(audio_data[case["id"]]["mixture"] - baseline_mix).max())
        case["commonMixtureMaxAbsError"] = error
        if error > 1e-6:
            raise ValueError(f"Mixture is not source-aligned with the reference: {case['label']} ({error})")
    comparisons: dict[str, Any] = {case["id"]: {} for case in cases}
    for source in SOURCES:
        samples = np.stack([audio_data[case["id"]][source].ravel() for case in cases]).astype(np.float64)
        products = samples @ samples.T
        energy, sums, size = np.diag(products), samples.sum(axis=1), samples.shape[1]
        for candidate_index, candidate in enumerate(cases):
            left = probes[candidate["id"]][source]
            for reference_index, reference in enumerate(cases):
                right = probes[reference["id"]][source]
                difference_energy = max(0.0, float(energy[candidate_index] + energy[reference_index]
                                                   - 2 * products[candidate_index, reference_index]))
                if candidate_index == reference_index:
                    difference_energy = 0.0
                centered_product = products[candidate_index, reference_index] - sums[candidate_index] * sums[reference_index] / size
                denominator = math.sqrt(max(0.0, energy[candidate_index] - sums[candidate_index] ** 2 / size)
                                        * max(0.0, energy[reference_index] - sums[reference_index] ** 2 / size))
                active = (left["rms"] + right["rms"]) > 2e-4
                shape_error = .5 * np.sum(np.abs(left["shape"] - right["shape"]), axis=1)
                shape_dot = np.sum(left["shape"] * right["shape"], axis=1)
                shape_scale = np.linalg.norm(left["shape"], axis=1) * np.linalg.norm(right["shape"], axis=1)
                novelty_error = np.sqrt(np.mean((left["novelty"] - right["novelty"]) ** 2))
                metrics = {
                    "waveformCorrelation": float(np.clip(centered_product / denominator, -1, 1)) if denominator > 1e-20 else None,
                    "waveformRelativeRmse": math.sqrt(difference_energy / max(float(energy[reference_index]), 1e-20)),
                    "rmsCorrelation": correlation(left["rms"], right["rms"]),
                    "rmsRelativeError": float(np.sqrt(np.mean((left["rms"] - right["rms"]) ** 2))
                                              / max(float(np.sqrt(np.mean(right["rms"] ** 2))), 1e-20)),
                    "noveltyCorrelation": correlation(left["novelty"], right["novelty"]),
                    "noveltyRelativeError": float(novelty_error / max(float(np.sqrt(np.mean(right["novelty"] ** 2))), 1e-20)),
                    "shapeMeanTotalVariation": float(shape_error[active].mean()) if active.any() else None,
                    "shapeMeanCosine": float(np.mean(shape_dot[active] / np.maximum(shape_scale[active], 1e-20))) if active.any() else None,
                    "shapeActiveFrames": int(active.sum()), "trigger": event_match(left["events"], right["events"]),
                }
                comparisons[candidate["id"]].setdefault(reference["id"], {})[source] = metrics
        del samples
    args.output.mkdir(parents=True, exist_ok=True)
    gain = min(1.0, .98 / max(peak, 1e-20))
    report_cases = []
    for case in cases:
        identifier = case["id"]
        folder = args.output / "audio" / identifier
        folder.mkdir(parents=True, exist_ok=True)
        paths, curves = {}, {}
        for source in SOURCES:
            sf.write(folder / f"{source}.wav", audio_data[identifier][source] * gain, RATE, subtype="PCM_16")
            paths[source] = f"audio/{identifier}/{source}.wav"
            probe = probes[identifier][source]
            curves[source] = {"rms": probe["rms"].round(7).tolist(), "novelty": probe["novelty"].round(7).tolist(),
                              "events": probe["events"], "meanBandDb": probe["meanBandDb"].round(5).tolist()}
        serial = {key: value for key, value in case.items() if key != "folder"}
        serial.update(folder=str(case["folder"].resolve()), audio=paths, curves=curves)
        report_cases.append(serial)
    metadata = {
        "note": "All metrics describe differences between source estimates, not ground-truth separation accuracy. Probe triggers are not the product detector.",
        "audioNote": "Only the common 3.9-20.8s source interval is encoded for listening; no autoplay. Metrics use original float WAVs; PCM16 listening files share one gain.",
        "commonStartSeconds": args.start, "commonEndSeconds": args.end, "listeningGain": gain,
        "sampleRate": RATE, "hopFrames": HOP, "windowFrames": WINDOW,
        "times": probes[cases[0]["id"]]["vocals"]["times"].round(7).tolist(),
        "bandCenters": probes[cases[0]["id"]]["vocals"]["bandCenters"].round(3).tolist(),
        "triggerProbe": "previous43-frame median+3*MAD+1e-4, RMS gate1e-4, refractory3 frames; no future peak confirmation; match2 hops=46.4ms",
        "shapeProbe": "32 triangular log-frequency mean-power bands, 40-20000Hz; per-frame L1 normalization; joint RMS gate2e-4",
        "memoryAccountingNote": "Legacy GPU quality summaries sum duplicate NVIDIA DXGI adapters and overcount absolute local usage. Preserve raw values, do not call them exclusive VRAM. The 29-34% ratio uses the same old accounting on both sides. New summaries expose per-adapter values; Windows DedicatedUsage is a separate counter.",
        "cases": report_cases, "comparisons": comparisons,
    }
    (args.output / "report.json").write_text(json.dumps(metadata, ensure_ascii=False, indent=2), encoding="utf-8")
    payload = json.dumps(metadata, ensure_ascii=False, separators=(",", ":")).replace("</", "<\\/")
    template = r'''<!doctype html><html lang="zh-CN"><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>Native 分轨候选对照</title>
<style>body{background:#101722;color:#e5edf6;font:15px/1.6 system-ui;max-width:1240px;margin:28px auto;padding:0 20px}h1{font-size:27px;margin:0}h2{font-size:18px}.muted{color:#9aacbf}section{background:#152131;border:1px solid #31455d;border-radius:10px;padding:16px;margin:15px 0}label{display:block}select,button{background:#23354b;color:inherit;border:1px solid #4b6581;border-radius:6px;padding:8px;font:inherit;margin:5px 8px 5px 0;max-width:100%}button{cursor:pointer}.grid{display:grid;grid-template-columns:1fr 1fr;gap:16px}audio{width:100%;margin-top:10px}canvas{width:100%;height:175px;background:#101b29;border-radius:7px;margin:6px 0;cursor:crosshair}table{border-collapse:collapse;width:100%;font-size:12px}td,th{padding:7px;text-align:left;border-bottom:1px solid #304359}.scroll{overflow:auto}.a{color:#efb36b}.b{color:#7ad9bd}details{margin-top:12px}a{color:#8ecbff}@media(max-width:800px){.grid{grid-template-columns:1fr}}</style>
<h1>Native 分轨候选 · 同轨试听与控制量</h1><p class="muted">比较估计之间的差异，所有 correlation / trigger F1 都不代表 ground truth accuracy。共同源区间 3.9–20.8 s，排除 startup；试听文件已截取并对齐，不体现实际输出等待。</p>
<section><div class="grid"><label class="a">候选 A<select id="candidate"></select></label><label class="b">估计参照 B<select id="reference"></select></label></div><label>声部<select id="source"><option value="vocals">人声 vocals</option><option value="drums">鼓 drums</option><option value="bass">贝斯 bass</option><option value="other">其余 other</option><option value="mixture">原混音 mixture</option></select></label><button id="listenA">载入 A</button><button id="listenB">载入 B</button><span id="loaded" class="muted"></span><audio id="audio" controls preload="metadata"></audio><div id="clock" class="muted"></div><p class="muted">切换只载入并保持暂停。所有试听共用同一增益，保留相对强弱；按播放键才发声。图中点击可定位。</p></section>
<section><div id="legend"></div><div>RMS envelope · 23.2 ms / frame</div><canvas id="rms" width="1600" height="230"></canvas><div>Spectral positive change 与 causal trigger</div><canvas id="novelty" width="1600" height="230"></canvas><div>共同区间的平均谱形 · 32 log bands，40 Hz–20 kHz</div><canvas id="spectrum" width="1600" height="230"></canvas><div id="hover" class="muted"></div><div id="metrics"></div></section>
<section><h2>原始运行摘要</h2><p class="muted">CPU同时显示平均占用的core数与整机占比；FP16标的是模型图，CPU可能提升回FP32计算。旧GPU质量记录把重复的NVIDIA adapter合计，绝对local数偏高，不是独占显存；29–34%只保留为同旧口径的相对变化。新版按指定adapter统计，Windows DedicatedUsage又是另一口径。背景有其他GPU应用，跨backend性能也需结合运行条件。</p><div class="scroll" id="resources"></div><details><summary>分析与播放约定</summary><pre id="contract" style="white-space:pre-wrap"></pre><p><a href="report.json">完整 report.json</a></p></details></section>
<script>const data=__DATA__,byId=Object.fromEntries(data.cases.map(c=>[c.id,c])),a=document.querySelector('#candidate'),b=document.querySelector('#reference'),s=document.querySelector('#source'),audio=document.querySelector('#audio');let loadedId=null,pendingTime=0,loadToken=0;for(const c of data.cases){for(const select of [a,b]){const o=document.createElement('option');o.value=c.id;o.textContent=c.label;select.append(o)}}
function defaultReference(c){if(c.experimental&&c.family==='SCNet'){const pair=data.cases.find(v=>v.kind==='native'&&v.family==='SCNet'&&v.precision==='FP32'&&v.context===1.95&&v.hops===8&&v.margin===0);if(pair)return pair.id}if(c.family==='SCNet'&&c.precision==='FP16'){const pair=data.cases.find(v=>v.family===c.family&&v.precision==='FP32'&&v.context===c.context&&v.hops===c.hops&&v.margin===c.margin);if(pair)return pair.id}return c.margin===3?'python-ht-93-k1':'python-ht-23-k1'}
const first=data.cases.find(c=>c.experimental)||data.cases.find(c=>c.family==='SCNet'&&c.context===1.95&&c.hops===8&&c.precision==='FP32')||data.cases[0];a.value=first.id;b.value=defaultReference(first);
function fmt(x,n=3){return typeof x==='number'&&Number.isFinite(x)?x.toFixed(n):'—'}function load(id){pendingTime=audio.currentTime||0;audio.pause();loadedId=id;const token=++loadToken;audio.src=byId[id].audio[s.value];audio.onloadedmetadata=()=>{if(token===loadToken)audio.currentTime=Math.min(pendingTime,Math.max(0,audio.duration-.01))};audio.load();document.querySelector('#loaded').textContent='已载入 '+byId[id].label+' / '+s.options[s.selectedIndex].text;}
document.querySelector('#listenA').onclick=()=>load(a.value);document.querySelector('#listenB').onclick=()=>load(b.value);
function lineChart(id,key){const c=document.querySelector('#'+id),ctx=c.getContext('2d'),w=c.width,h=c.height,values=[byId[a.value].curves[s.value],byId[b.value].curves[s.value]],colors=['#efb36b','#7ad9bd'];ctx.clearRect(0,0,w,h);let max=1e-9;for(const v of values)for(const n of v[key])max=Math.max(max,n);for(let j=0;j<2;j++){const v=values[j];ctx.strokeStyle=colors[j];ctx.lineWidth=j?2:2.4;ctx.beginPath();v[key].forEach((n,i)=>{const x=i/(v[key].length-1)*w,y=h-24-n/max*(h-45);i?ctx.lineTo(x,y):ctx.moveTo(x,y)});ctx.stroke();if(key==='novelty'){ctx.fillStyle=colors[j];for(const i of v.events)ctx.fillRect(i/(v[key].length-1)*w,6+j*11,2,7)}}ctx.fillStyle='#91a7c0';ctx.font='16px system-ui';ctx.fillText(data.commonStartSeconds+'s',5,h-3);ctx.fillText(data.commonEndSeconds+'s',w-65,h-3);}
function spectrum(){const c=document.querySelector('#spectrum'),ctx=c.getContext('2d'),w=c.width,h=c.height;ctx.clearRect(0,0,w,h);for(const [id,color]of [[a.value,'#efb36b'],[b.value,'#7ad9bd']]){const v=byId[id].curves[s.value].meanBandDb;ctx.strokeStyle=color;ctx.lineWidth=2;ctx.beginPath();v.forEach((n,i)=>{const x=(Math.log(data.bandCenters[i])-Math.log(40))/(Math.log(20000)-Math.log(40))*w,y=15+Math.min(70,Math.max(0,-n))/70*(h-40);i?ctx.lineTo(x,y):ctx.moveTo(x,y)});ctx.stroke()}ctx.fillStyle='#91a7c0';ctx.font='16px system-ui';ctx.fillText('40 Hz',5,h-3);ctx.fillText('20 kHz',w-80,h-3);ctx.fillText('0 dB',5,17);ctx.fillText('-70 dB',5,h-24)}
function render(){audio.pause();document.querySelector('#legend').innerHTML='<span class="a">A · '+byId[a.value].label+'</span><br><span class="b">B · '+byId[b.value].label+'</span>';lineChart('rms','rms');lineChart('novelty','novelty');spectrum();const m=data.comparisons[a.value][b.value][s.value];document.querySelector('#metrics').innerHTML='<table><tr><th>波形 corr / relative RMSE</th><th>RMS corr / relative error</th><th>Novelty corr</th><th>谱形 TV / cosine</th><th>Trigger F1 / A:B counts</th></tr><tr><td>'+fmt(m.waveformCorrelation,5)+' / '+fmt(m.waveformRelativeRmse,5)+'</td><td>'+fmt(m.rmsCorrelation,5)+' / '+fmt(m.rmsRelativeError,5)+'</td><td>'+fmt(m.noveltyCorrelation,5)+'</td><td>'+fmt(m.shapeMeanTotalVariation,5)+' / '+fmt(m.shapeMeanCosine,5)+'</td><td>'+fmt(m.trigger.f1,4)+' / '+m.trigger.candidate+':'+m.trigger.reference+'</td></tr></table>';}
a.onchange=()=>{b.value=defaultReference(byId[a.value]);render();load(a.value)};b.onchange=render;s.onchange=()=>{render();load(loadedId||a.value)};
for(const id of ['rms','novelty']){const c=document.querySelector('#'+id);c.onclick=e=>{audio.currentTime=Math.max(0,Math.min(audio.duration||0,(e.clientX-c.getBoundingClientRect().left)/c.getBoundingClientRect().width*(data.commonEndSeconds-data.commonStartSeconds)))};c.onmousemove=e=>{const fraction=Math.max(0,Math.min(1,(e.clientX-c.getBoundingClientRect().left)/c.getBoundingClientRect().width)),i=Math.min(data.times.length-1,Math.round(fraction*(data.times.length-1))),left=byId[a.value].curves[s.value],right=byId[b.value].curves[s.value];document.querySelector('#hover').textContent='源时间 '+fmt(data.times[i],3)+'s · RMS A/B '+fmt(left.rms[i],5)+' / '+fmt(right.rms[i],5)+' · novelty '+fmt(left.novelty[i],5)+' / '+fmt(right.novelty[i],5)}}
audio.ontimeupdate=()=>document.querySelector('#clock').textContent='共同片段 '+fmt(audio.currentTime,2)+' / '+fmt(audio.duration,2)+' s · 原片段源时间 '+fmt(data.commonStartSeconds+audio.currentTime,2)+' s';
document.querySelector('#resources').innerHTML='<table><tr><th>方案</th><th>处理 p50 / p95 ms</th><th>lag p50 / p95 ms</th><th>CPU cores / 整机%</th><th>GPU local原值 / 口径</th><th>input/output drops</th><th>source start</th></tr>'+data.cases.map(c=>{const m=c.summary,p=m.inferenceMsPerOutputPacket||{},l=m.lagMs||{},scope={'legacy-duplicate-adapter-sum':'旧重复adapter合计','selected-adapter-dxgi':'指定adapter DXGI','all-adapters-zero':'所有adapter均0','not-recorded':'未记录'}[c.memoryAccounting];return '<tr><td>'+c.label+(c.experimental?' · 非默认实验':'')+'</td><td>'+fmt(p.p50,2)+' / '+fmt(p.p95,2)+'</td><td>'+fmt(l.p50,2)+' / '+fmt(l.p95,2)+'</td><td>'+fmt(typeof m.cpuCorePercent==='number'?m.cpuCorePercent/100:null,2)+' / '+fmt(m.cpuMachinePercent,2)+'</td><td>'+fmt(m.gpuLocalMiB,1)+' / '+scope+'</td><td>'+(m.droppedInputFrames??'—')+' / '+(m.droppedOutputFrames??'—')+'</td><td>'+fmt(m.firstSourceTime,3)+'</td></tr>'}).join('')+'</table>';
document.querySelector('#contract').textContent=JSON.stringify({note:data.note,audioNote:data.audioNote,start:data.commonStartSeconds,end:data.commonEndSeconds,listeningGain:data.listeningGain,probeWindow:data.windowFrames,probeHop:data.hopFrames,triggerProbe:data.triggerProbe,shapeProbe:data.shapeProbe,memoryAccounting:data.memoryAccountingNote},null,2);render();load(a.value);</script></html>'''
    (args.output / "review.html").write_text(template.replace("__DATA__", payload), encoding="utf-8")
    print(f"RESULT {args.output / 'report.json'}", flush=True)
    print(f"REVIEW {args.output / 'review.html'}", flush=True)


if __name__ == "__main__":
    main()
