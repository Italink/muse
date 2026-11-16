import argparse
import hashlib
import html
import importlib.metadata
import json
import os
import platform
from pathlib import Path
import subprocess
import sys
import time

import numpy as np
import soundfile as sf
import torch


def percentiles(values):
    return {name: float(np.percentile(values, value)) for name, value in
            [("p50", 50), ("p95", 95), ("p99", 99), ("max", 100)]}


def benchmark(model, sample, hop_ms, count=50):
    gpu_ms, wall_ms = [], []
    with torch.inference_mode():
        for _ in range(10):
            model(sample)
        torch.cuda.synchronize()
        for _ in range(count):
            start, end = torch.cuda.Event(enable_timing=True), torch.cuda.Event(enable_timing=True)
            begin = time.perf_counter()
            start.record()
            result = model(sample)
            end.record()
            torch.cuda.synchronize()
            gpu_ms.append(start.elapsed_time(end))
            wall_ms.append((time.perf_counter() - begin) * 1000)
        assert bool(result.isfinite().all())
    return dict(gpu_ms=percentiles(gpu_ms), wall_ms=percentiles(wall_ms),
                median_rtf=float(np.median(wall_ms) / hop_ms),
                deadline_misses=sum(t > hop_ms for t in wall_ms), iterations=count,
                raw_gpu_ms=gpu_ms, raw_wall_ms=wall_ms)


class TimedSeparator(torch.nn.Module):
    def __init__(self, model, metadata):
        super().__init__()
        self.model = model
        for name in ("sources", "segment", "hop", "window_size"):
            setattr(self, name, getattr(metadata, name))
        self.times = []

    def forward(self, audio):
        torch.cuda.synchronize()
        start = time.perf_counter()
        result = self.model(audio)
        torch.cuda.synchronize()
        self.times.append((time.perf_counter() - start) * 1000)
        if len(self.times) % 100 == 0:
            print(f"stream hops={len(self.times)}, recent median={np.median(self.times[-100:]):.2f} ms", flush=True)
        return result


def rms_curve(audio, hop=441):
    data = audio.T
    data = np.pad(data, ((0, (-len(data)) % hop), (0, 0)))
    return np.sqrt(np.mean(data.reshape(-1, hop, 2) ** 2, axis=(1, 2))).round(6).tolist()


def make_review(output, report, modes):
    data = json.dumps(dict(report=report, modes=modes), ensure_ascii=False)
    template = r'''<!doctype html>
<html lang="zh-CN"><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>HT-Demucs 四轨试听</title>
<style>
:root{color-scheme:dark;font:16px/1.6 system-ui;background:#0b111a;color:#e6edf5}body{max-width:1080px;margin:40px auto;padding:0 22px}h1{font-size:30px;margin-bottom:6px}.muted{color:#94a6ba}section{background:#121d2a;border:1px solid #27374a;border-radius:14px;padding:20px;margin:20px 0}button,select{font:inherit;background:#1c2c40;border:1px solid #405674;border-radius:8px;padding:8px 14px;color:inherit;margin:4px;cursor:pointer}button.active{background:#186c64;border-color:#66d8bc}audio{width:100%;margin-top:15px}canvas{width:100%;height:300px;background:#0b1420;border-radius:8px;cursor:crosshair}.stats{display:flex;gap:24px;flex-wrap:wrap}.stats b{display:block;font-size:23px;color:#75dcc8}code{color:#b7d3f3}a{color:#8ac6ff}.small{font-size:14px}.error{color:#ffb5a9}label{display:block;margin-top:8px}
</style>
<h1>HT-Demucs · 四轨试听</h1><div class="muted">__TITLE__ · 同一时间轴切换人声、鼓、贝斯和其余伴奏</div>
<section><div class="stats" id="stats"></div><p class="muted small">预先计算的流式模拟结果。音轨已按原音频位置对齐，试听不体现实际输出等待；算法延迟不包含推理、采集与画面呈现。</p></section>
<section><label>处理方式 <select id="mode"></select></label><div id="tracks"></div><audio id="audio" controls preload="metadata"></audio><div id="status" class="muted small"></div><p class="small muted">各轨采用同一个防 clipping 增益，保留相对强弱。重建混音为四轨求和；Residual 为原混音减去四轨之和。</p></section>
<section><div>各声部 RMS 活动曲线 <span class="muted small">· 10 ms 一格、统一纵轴 · 点击跳转</span></div><canvas id="curves" width="1500" height="420"></canvas><div id="clock" class="muted small"></div></section>
<section><div>本机测量</div><pre id="details" class="small" style="white-space:pre-wrap"></pre><a href="results.json">原始结果 JSON</a></section>
<script>
const data=__DATA__, audio=document.querySelector('#audio'), modes=document.querySelector('#mode'), names={mixture:'原始混音',vocals:'人声',drums:'鼓',bass:'贝斯',other:'其余伴奏',sum:'重建混音',residual:'Residual'};
let selected='vocals',current=data.modes.find(m=>m.key==='stream93')||data.modes[0],switchId=0,pendingPosition=null,pendingPlaying=false;
for(const m of data.modes){const option=document.createElement('option');option.value=m.key;option.textContent=m.title;modes.append(option)}modes.value=current.key;
const b=data.report.benchmark[data.report.selected_backend],hop=data.report.model.hop_ms;
document.querySelector('#stats').innerHTML=`<div><b>${data.report.gpu}</b>GPU · ${(data.report.model.segment/data.report.model.sample_rate).toFixed(1)} s context</div><div><b>${b.wall_ms.p50.toFixed(2)} ms</b>每 hop 推理 p50</div><div><b>${b.median_rtf.toFixed(2)}</b>推理 RTF，低于 1 才能跟上</div><div><b>${hop.toFixed(2)} ms</b>输入 hop 间隔</div>`;
const buttons=document.querySelector('#tracks');for(const [key,title]of Object.entries(names)){const button=document.createElement('button');button.textContent=title;button.dataset.track=key;button.onclick=()=>{selected=key;load()};buttons.append(button)}
function load(){const position=pendingPosition??(audio.currentTime||0),playing=pendingPosition===null?!audio.paused:pendingPlaying,id=++switchId;pendingPosition=position;pendingPlaying=playing;audio.pause();audio.src=current.files[selected];audio.onloadedmetadata=()=>{if(id!==switchId)return;audio.currentTime=Math.min(position,Math.max(0,audio.duration-.01));pendingPosition=null;if(playing)audio.play().catch(e=>document.querySelector('#status').textContent=e.message)};audio.load();for(const b of buttons.children)b.classList.toggle('active',b.dataset.track===selected);document.querySelector('#status').textContent=`${current.title} / ${names[selected]}`}
modes.onchange=()=>{current=data.modes.find(m=>m.key===modes.value);load()};audio.onerror=()=>document.querySelector('#status').textContent='音频加载失败，请从原输出目录打开本页。';load();
const colors={vocals:'#e6a5ee',drums:'#71dcc1',bass:'#e6bd78',other:'#80b3ee'},canvas=document.querySelector('#curves'),ctx=canvas.getContext('2d');let curveMax=.001;for(const mode of data.modes)for(const curve of Object.values(mode.curves))for(const v of curve)curveMax=Math.max(curveMax,v);
function draw(){const w=canvas.width,h=canvas.height,duration=data.report.duration_seconds;ctx.clearRect(0,0,w,h);const order=['vocals','drums','bass','other'],max=curveMax;for(let row=0;row<order.length;row++){const key=order[row],values=current.curves[key],top=row*h/4,bottom=top+h/4-14;ctx.strokeStyle='#26384b';ctx.beginPath();ctx.moveTo(0,bottom);ctx.lineTo(w,bottom);ctx.stroke();ctx.fillStyle=colors[key];ctx.font='19px system-ui';ctx.fillText(names[key],10,top+23);ctx.strokeStyle=colors[key];ctx.beginPath();values.forEach((v,i)=>{const x=i/values.length*w,y=bottom-v/max*(h/4-30);i?ctx.lineTo(x,y):ctx.moveTo(x,y)});ctx.stroke()}const x=(audio.currentTime||0)/duration*w;ctx.strokeStyle='#fff';ctx.beginPath();ctx.moveTo(x,0);ctx.lineTo(x,h);ctx.stroke();document.querySelector('#clock').textContent=`片段 ${(audio.currentTime||0).toFixed(2)} / ${duration.toFixed(2)} s · 原曲 ${(data.report.source_offset+(audio.currentTime||0)).toFixed(2)} s`;requestAnimationFrame(draw)}
canvas.onclick=e=>audio.currentTime=(e.clientX-canvas.getBoundingClientRect().left)/canvas.getBoundingClientRect().width*data.report.duration_seconds;draw();document.querySelector('#details').textContent=JSON.stringify({backend:data.report.selected_backend,benchmark:data.report.benchmark,stream:data.report.streaming,encoding_gain:data.report.encoding_gain},(key,value)=>key.startsWith('raw_')?undefined:value,2);
</script></html>'''
    page = template.replace("__DATA__", data).replace("__TITLE__", html.escape(report.get("title", "四轨调试")))
    (output / "review.html").write_text(page, encoding="utf-8", newline="\n")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--input", type=Path, default=Path("build/research/vocal-focus-pipa/input-104-125.wav"))
    parser.add_argument("--output", type=Path, default=Path("build/research/realtime-source-rhythm/trial"))
    parser.add_argument("--root", type=Path, default=Path("build/research/realtime-source-rhythm"))
    parser.add_argument("--compile", action="store_true")
    parser.add_argument("--context", type=float)
    parser.add_argument("--benchmark-only", action="store_true")
    parser.add_argument("--title", default="黄龄《琵琶行》104–125 秒")
    parser.add_argument("--offset", type=float, default=104)
    parser.add_argument("--seconds", type=float)
    args = parser.parse_args()
    root, output = args.root.resolve(), args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    os.environ.setdefault("TORCH_HOME", str(root / "torch-cache"))
    os.environ.setdefault("HF_HOME", str(root / "hf-cache"))
    os.environ["HF_HUB_OFFLINE"] = "1"
    os.environ.setdefault("TORCHINDUCTOR_CACHE_DIR", str(root / "inductor-cache"))
    sys.path.insert(0, str(root / "upstream/src"))
    from mss_streaming.demucs import load_demucs
    from mss_streaming.inference import predict_ola, predict_realtime_multi
    torch.set_num_threads(8)
    torch.set_float32_matmul_precision("high")
    assert torch.cuda.is_available(), "A CUDA GPU is required for this trial."
    model = load_demucs(device="cuda", segment=args.context)
    audio, rate = sf.read(args.input, dtype="float32", always_2d=True)
    assert rate == 44100 and audio.shape[1] == 2
    if args.seconds:
        audio = audio[:round(args.seconds * rate)]
    mixture = torch.from_numpy(audio.T.copy())
    hop_ms = model.hop / rate * 1000
    with torch.inference_mode():
        sample = torch.zeros(1, 2, model.segment, device="cuda")
        available = min(len(audio), model.segment)
        sample[..., -available:] = mixture[:, :available].to("cuda")
    report = dict(input=str(args.input.resolve()), input_sha256=hashlib.sha256(args.input.read_bytes()).hexdigest(),
                  title=args.title, source_offset=args.offset,
                  upstream_commit=subprocess.check_output(["git", "-C", str(root / "upstream"), "rev-parse", "HEAD"], text=True).strip(),
                  platform=platform.platform(), python=sys.version, gpu=torch.cuda.get_device_name(),
                  versions={name: importlib.metadata.version(name) for name in ["torch", "demucs", "numpy", "soundfile"]},
                  cuda=torch.version.cuda, duration_seconds=len(audio) / rate,
                  model=dict(sources=model.sources, segment=model.segment, hop=model.hop,
                             window_size=model.window_size, sample_rate=rate, hop_ms=hop_ms), benchmark={})
    checkpoint = root / "torch-cache/hub/checkpoints/955717e8-8726e21a.th"
    if checkpoint.exists():
        report["checkpoint_sha256"] = hashlib.sha256(checkpoint.read_bytes()).hexdigest()
    print("Eager benchmark", flush=True)
    report["benchmark"]["eager"] = benchmark(model, sample, hop_ms, count=30)
    print(json.dumps(report["benchmark"]["eager"]["wall_ms"]), flush=True)
    selected, backend = model, "eager"
    if args.compile:
        print("Compiling model", flush=True)
        start = time.perf_counter()
        try:
            candidate = torch.compile(model, dynamic=False)
            report["benchmark"]["compiled"] = benchmark(candidate, sample, hop_ms)
            report["compile_seconds"] = time.perf_counter() - start
            if report["benchmark"]["compiled"]["median_rtf"] < report["benchmark"]["eager"]["median_rtf"]:
                selected, backend = candidate, "compiled"
        except Exception as error:
            report["compile_error"] = repr(error)
            print("Compile unavailable:", repr(error), flush=True)
    report["selected_backend"] = backend
    if backend == "compiled":
        with torch.inference_mode():
            original, optimized = model(sample), selected(sample)
        error = optimized - original
        report["compiler_comparison"] = dict(maximum_absolute_error=float(error.abs().max()),
                                              relative_rms_error=float(error.square().mean().sqrt() / original.square().mean().sqrt().clamp(min=1e-8)))
    (output / "benchmark.json").write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")
    if args.benchmark_only:
        print("RESULT", output / "benchmark.json", flush=True)
        return
    lookaheads = [-3, 0, 4]
    print("Warming complete streaming path with silence", flush=True)
    warm_start = time.perf_counter()
    with torch.inference_mode():
        predict_realtime_multi(torch.zeros(2, rate // 2), selected, lookaheads)
    report["stream_warmup_seconds"] = time.perf_counter() - warm_start
    timed = TimedSeparator(selected, model)
    print("Rendering streaming variants", flush=True)
    start = time.perf_counter()
    with torch.inference_mode():
        estimates = predict_realtime_multi(mixture, timed, lookaheads)
    elapsed = time.perf_counter() - start
    report["streaming"] = dict(wall_seconds=elapsed, wall_rtf=elapsed / report["duration_seconds"],
                               hops=len(timed.times), per_hop_model_wall_ms=percentiles(timed.times),
                               deadline_misses=sum(t > hop_ms for t in timed.times),
                               note="File-driven causal-window simulation, unpaced; includes three readouts and output copies, excludes audio capture and playback.")
    print("Streaming complete", report["streaming"], flush=True)
    print("Checking prefix invariance", flush=True)
    prefix_length = min(rate, mixture.shape[-1])
    with torch.inference_mode():
        prefix = predict_realtime_multi(mixture[:, :prefix_length], selected, lookaheads)
    report["prefix_check"] = {}
    for k in lookaheads:
        usable = max(0, (prefix_length - model.window_size - k * model.hop) // model.hop * model.hop)
        if usable == 0:
            report["prefix_check"][str(k)] = dict(compared_samples=0, skipped=True)
            continue
        difference = float((estimates[k][..., :usable] - prefix[k][..., :usable]).abs().max())
        report["prefix_check"][str(k)] = dict(compared_samples=usable, maximum_absolute_error=difference)
        assert difference < 1e-5, "Previously available output changed after appending future audio."
    print("Rendering offline reference", flush=True)
    with torch.inference_mode():
        reference = predict_ola(mixture, selected, track_normalization=None)
    variants = [(f"stream{round((model.window_size + k * model.hop) / rate * 1000)}",
                 f"流式模拟 · 算法延迟 {(model.window_size + k * model.hop) / rate * 1000:.1f} ms",
                 (model.window_size + k * model.hop) / rate * 1000, estimate.numpy())
                for k, estimate in estimates.items()]
    variants.append(("offline", "Offline reference · 不计入实时成绩", None, reference.numpy()))
    peak = max(float(np.abs(audio).max()), *(float(np.abs(x).max()) for _, _, _, x in variants))
    for _, _, _, value in variants:
        assert value.shape == (4, 2, len(audio)) and np.isfinite(value).all()
        peak = max(peak, float(np.abs(value.sum(axis=0)).max()), float(np.abs(audio.T - value.sum(axis=0)).max()))
    gain = min(1.0, .98 / max(peak, 1e-12))
    report["encoding_gain"] = gain
    sf.write(output / "mixture.wav", audio * gain, rate, subtype="PCM_16")
    modes = []
    for key, title, latency, value in variants:
        folder = output / key
        folder.mkdir(exist_ok=True)
        files, curves, stats = {"mixture": "mixture.wav"}, {}, {}
        tracks = dict(zip(model.sources, value))
        tracks["sum"] = value.sum(axis=0)
        tracks["residual"] = audio.T - tracks["sum"]
        for name, track in tracks.items():
            sf.write(folder / f"{name}.wav", track.T * gain, rate, subtype="PCM_16")
            files[name] = f"{key}/{name}.wav"
            stats[name] = dict(rms=float(np.sqrt(np.mean(track ** 2))), peak=float(np.abs(track).max()))
            if name in model.sources:
                curves[name] = rms_curve(track)
        modes.append(dict(key=key, title=title, latency_ms=latency, files=files, curves=curves, levels=stats))
    report["modes"] = [{k: v for k, v in mode.items() if k != "curves"} for mode in modes]
    report["peak_gpu_memory_bytes"] = torch.cuda.max_memory_allocated()
    (output / "results.json").write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8", newline="\n")
    make_review(output, report, modes)
    print("RESULT", output / "review.html", flush=True)


if __name__ == "__main__":
    main()
