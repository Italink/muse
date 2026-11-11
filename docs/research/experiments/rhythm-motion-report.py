import hashlib
import html
import json
from pathlib import Path

import numpy as np


ROOT = Path(__file__).resolve().parents[3]
CACHE = ROOT / "build/research/rhythm-motion"
VIDEO = ROOT / "build/research/video-BV1Wy4y1h74j"
FPS = 40

provenance = json.loads((VIDEO / "provenance.json").read_text(encoding="utf-8"))
values = np.genfromtxt(CACHE / "video-BV1Wy4y1h74j.csv", delimiter=",", names=True)
times = values["time"]
duration = provenance["durationSeconds"]
selected = np.searchsorted(times, np.arange(0, duration, 1 / FPS), side="right") - 1
recorded = np.stack([
    np.column_stack([values[f"r{row}b{i}"] for i in range(64)])[selected.clip(0, len(times) - 1)]
    for row in range(3)
], axis=1)
recorded[selected < 0] = 0
if not np.isfinite(recorded).all():
    raise ValueError("Non-finite analyser output")

data = {"fps": FPS, "duration": duration, "frames": recorded.round(4).tolist()}
result = {
    "source": provenance,
    "analysedAudioSeconds": float(times[-1]),
    "frameCount": len(recorded),
    "fps": FPS,
    "sourceSha256": {
        str(path.relative_to(ROOT)): hashlib.sha256(path.read_bytes()).hexdigest()
        for path in [ROOT / "Demo/SpectrumMotionPrototype/MotionAnalyser.cpp",
                     ROOT / "Demo/SpectrumMotionPrototype/MotionAnalyser.h"]
    },
    "meanClippedFraction": [float(values[f"clip{row}"].mean()) for row in range(3)],
    "allValuesFinite": True,
    "playbackClock": "HTMLVideoElement.currentTime",
    "otherCases": False,
}
Path(__file__).with_name("video-motion-results.json").write_text(
    json.dumps(result, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")

template = r'''<!doctype html>
<html lang="zh-CN">
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>视频与频谱动作对比</title>
<style>
*{box-sizing:border-box}body{margin:0;background:#0d1219;color:#e6edf6;font:14px "Microsoft YaHei UI",sans-serif}
main{max-width:1140px;margin:0 auto;padding:18px 20px 24px}header{display:flex;justify-content:space-between;align-items:center;gap:16px;margin-bottom:10px}
h1{font-size:21px;margin:0 0 4px}p{margin:0;color:#9fb0c4;line-height:1.7}a{color:#71ddc6;text-decoration:none}a:hover{text-decoration:underline}
.source{font-size:12px;max-width:40%;text-align:right}.player{background:#000;border:1px solid #253242;border-radius:8px;overflow:hidden}
video{display:block;width:100%;height:min(42vh,430px);object-fit:contain;background:#000}
.status{display:flex;justify-content:space-between;align-items:center;min-height:32px;color:#9fb0c4;font-size:12px}
.schemes{display:grid;gap:8px}.scheme{display:grid;grid-template-columns:208px minmax(0,1fr);gap:14px;align-items:center;background:#131c27;border:1px solid #253242;border-radius:7px;padding:10px 14px}
.scheme.preferred{border-left:3px solid #71ddc6}.scheme h2{font-size:15px;margin:0 0 6px}.scheme p{font-size:12px}.scheme output{font-size:11px;color:#8b9caf;display:block;margin-top:5px}
.badge{font-size:10px;color:#71ddc6;font-weight:normal;margin-left:8px}canvas{display:block;width:100%;height:86px;min-width:0}
details{color:#8b9caf;font-size:12px;margin-top:12px}details p{margin-top:8px;max-width:1000px}
@media(max-width:660px){main{padding:12px}header{display:block}.source{max-width:none;text-align:left;margin-top:6px}h1{font-size:19px}video{height:32vh}.scheme{grid-template-columns:148px minmax(0,1fr);padding:9px;gap:8px}.scheme h2{font-size:13px}.scheme p{font-size:11px}canvas{height:90px}}
</style>
<main>
<header><div><h1>视频与频谱动作对比</h1><p>播放上方视频，下方三种方案随同一音轨变化。</p></div>
<a class="source" href="__SOURCE__" target="_blank" rel="noopener">__TITLE__<br>原作者：__AUTHOR__ · Bilibili</a></header>
<div class="player"><video id="video" controls loop playsinline preload="auto" aria-label="参考视频"><source src="../video-BV1Wy4y1h74j/reference.mp4" type="video/mp4"></video></div>
<div class="status"><span id="status">加载视频…</span><span>播放、暂停和拖动均以上方视频为准</span></div>
<div class="schemes">
<section class="scheme"><div><h2>频谱跟随</h2><p>持续能量直接跟随</p><output></output></div><canvas aria-label="频谱跟随"></canvas></section>
<section class="scheme"><div><h2>局部重音 · 短促冲击</h2><p>局部起跳，密集时加快收落</p><output></output></div><canvas aria-label="短促冲击"></canvas></section>
<section class="scheme preferred"><div><h2>局部重音 · 弹性回落<span class="badge">主候选</span></h2><p>保留速度与惯性，逐渐收落</p><output></output></div><canvas aria-label="弹性回落"></canvas></section>
</div>
<details><summary>关于本次对比</summary><p>使用 BV1Wy4y1h74j 的完整公开音轨，三种方案沿用当前 Qt 原型的算法和参数。分析按音频块顺序计算，页面根据视频当前时间回放对应柱高；原视频中的画面保留原样。素材只用于本地试听对比，原作品权利归原作者。</p></details>
</main>
<script>
const recording=__RECORDING__;
const video=document.querySelector('#video'),status=document.querySelector('#status');
const canvases=[...document.querySelectorAll('canvas')],outputs=[...document.querySelectorAll('output')];
const contexts=canvases.map(canvas=>canvas.getContext('2d'));
let lastFrame=-1;
function clock(seconds){if(!Number.isFinite(seconds))return '--:--';return Math.floor(seconds/60).toString().padStart(2,'0')+':'+Math.floor(seconds%60).toString().padStart(2,'0');}
function paint(force=false){
 const index=Math.min(recording.frames.length-1,Math.max(0,Math.floor(video.currentTime*recording.fps)));
 if(index===lastFrame&&!force)return;
 lastFrame=index;
 const frame=recording.frames[index],scale=window.devicePixelRatio||1;
 canvases.forEach((canvas,row)=>{
  const width=canvas.clientWidth,height=canvas.clientHeight,ctx=contexts[row];
  if(canvas.width!==Math.round(width*scale)||canvas.height!==Math.round(height*scale)){canvas.width=Math.round(width*scale);canvas.height=Math.round(height*scale);}
  ctx.setTransform(scale,0,0,scale,0,0);ctx.clearRect(0,0,width,height);
  const bottom=height-5,available=height-12;
  ctx.strokeStyle='#253242';ctx.lineWidth=1;
  for(const level of [0,.5,1]){ctx.beginPath();ctx.moveTo(0,bottom-level*available);ctx.lineTo(width,bottom-level*available);ctx.stroke();}
  const slot=width/64;ctx.fillStyle='#71ddc6';
  for(let band=0;band<64;band++){const value=frame[row][band]*available;ctx.fillRect((band+.16)*slot,bottom-value,Math.max(1,slot*.68),value);}
  outputs[row].textContent='峰高 '+Math.max(...frame[row]).toFixed(2);
 });
 status.textContent=(video.seeking?'定位中':video.paused?'已暂停':'播放中')+' · '+clock(video.currentTime)+' / '+clock(video.duration);
}
function tick(){paint();requestAnimationFrame(tick);}
for(const event of ['loadeddata','loadedmetadata','play','pause','seeked','seeking','ended','ratechange'])video.addEventListener(event,()=>paint(true));
video.addEventListener('error',()=>{status.textContent='视频加载失败，请确认 reference.mp4 位于页面旁的 video-BV1Wy4y1h74j 缓存目录。';});
window.addEventListener('resize',()=>paint(true));tick();
</script>
</html>'''
page = (template.replace("__SOURCE__", html.escape(provenance["source"], quote=True))
        .replace("__TITLE__", html.escape(provenance["title"]))
        .replace("__AUTHOR__", html.escape(provenance["author"]))
        .replace("__RECORDING__", json.dumps(data, separators=(",", ":"))))
report = CACHE / "rhythm-comparison.html"
report.write_text(page, encoding="utf-8")
print(f"Saved single-video comparison: {len(recorded)} frames, {duration:g} seconds")
