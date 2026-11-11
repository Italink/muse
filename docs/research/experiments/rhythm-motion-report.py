import hashlib
import html
import json
from pathlib import Path

import numpy as np


ROOT = Path(__file__).resolve().parents[3]
CACHE = ROOT / "build/research/rhythm-motion"
VIDEO = ROOT / "build/research/youtube-cT2nu16IB3g"
FPS = 40
VARIANTS = [
    {"key": "short", "row": 6, "name": "短窗 · 当前连续幅度", "note": "2048 Hann · 功率积分 · 原空间核"},
    {"key": "long", "row": 8, "name": "长窗 · 直接替换", "note": "8192 Hann · 同一频带与控制包络"},
    {"key": "hybrid", "row": 9, "name": "双时标 · 瞬态接管", "note": "稳定时用长窗，瞬态时短窗接管"},
    {"key": "narrow", "row": 10, "name": "双时标 · 窄空间核", "note": "只把峰传播核从 1.5 柱缩到 0.6 柱"},
    {"key": "peak", "row": 11, "name": "双时标 · 带内峰值", "note": "同一窄核 · 长窗改用标定后的带内峰"},
    {"key": "velocity", "row": 4, "name": "上一版 · 速度冲击", "note": "保留第四轮的弹簧与慢谱形"},
    {"key": "snap", "row": 7, "name": "快起跳 · 快谱形", "note": "位置起跳与快速谱形，保留弹性回落"},
    {"key": "novelty", "row": 12, "name": "谱变化 · 同一谱形", "note": "能量上升 + spectral novelty · 保留原弹性动作"},
    {"key": "novelty-amplitude", "row": 13, "name": "谱变化 · 保留幅度", "note": "同一新驱动 · 保留局部强弱与持续音底层"},
]
for variant in VARIANTS:
    variant.setdefault("low", 40)
    variant.setdefault("high", 12000)
    variant.setdefault("log", True)
STUDIES = [
    {"name": "谱变化与通用驱动", "keys": ["snap", "novelty", "novelty-amplitude"], "note": "先补充等响度换音的谱变化驱动，再保留原幅度。相同频率布局、谱形时间响应和弹性参数。"},
    {"name": "窗口与双时标", "keys": ["short", "long", "hybrid"], "note": "只换谱形窗口，再加入瞬态接管；控制包络保持相同。"},
    {"name": "空间核与聚合", "keys": ["hybrid", "narrow", "peak"], "note": "先缩小空间核，再换长窗带内峰值；音频和控制包络保持相同。"},
    {"name": "动作与力度", "keys": ["velocity", "snap", "short"], "note": "保留第五轮的动作对照，观察持续音、重音与回收。"},
]

provenance = json.loads((VIDEO / "provenance.json").read_text(encoding="utf-8"))
values = np.genfromtxt(CACHE / "youtube-cT2nu16IB3g.csv", delimiter=",", names=True)
times = values["time"]
duration = max(provenance["durationSeconds"], float(times[-1]))
selected = np.searchsorted(times, np.arange(0, duration, 1 / FPS), side="right") - 1
recorded = np.stack([
    np.column_stack([values[f"r{v['row']}b{i}"] for i in range(64)])[selected.clip(0, len(times) - 1)]
    for v in VARIANTS
], axis=1)
recorded[selected < 0] = 0
if not np.isfinite(recorded).all():
    raise ValueError("Non-finite analyser output")

data = {"fps": FPS, "duration": duration, "frames": recorded.round(4).tolist(), "variants": VARIANTS, "studies": STUDIES}
result = {
    "source": provenance,
    "analysedAudioSeconds": float(times[-1]),
    "frameCount": len(recorded),
    "fps": FPS,
    "plotHeightScale": 3,
    "displayedVariants": STUDIES[0]["keys"],
    "recordedVariants": VARIANTS,
    "studies": STUDIES,
    "commonEventCount": int(values["commonEvents"][-1]),
    "unifiedEventCount": int(values["unifiedEvents"][-1]),
    "sourceSha256": {
        str(path.relative_to(ROOT)): hashlib.sha256(path.read_bytes()).hexdigest()
        for path in [ROOT / "Demo/SpectrumMotionPrototype/MotionAnalyser.cpp",
                     ROOT / "Demo/SpectrumMotionPrototype/MotionAnalyser.h",
                     ROOT / "Demo/SpectrumMotionPrototype/SpectralNovelty.h"]
    },
    "meanClippedFraction": {v["key"]: float(values[f"clip{v['row']}"].mean()) for v in VARIANTS},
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
video{display:block;width:100%;height:min(35vh,360px);object-fit:contain;background:#000}
.status{display:flex;justify-content:space-between;align-items:center;min-height:32px;color:#9fb0c4;font-size:12px}
.schemes{display:grid;gap:8px}.scheme{display:grid;grid-template-columns:208px minmax(0,1fr);gap:14px;align-items:center;background:#131c27;border:1px solid #253242;border-radius:7px;padding:10px 14px}
.scheme.preferred{border-left:3px solid #71ddc6}.scheme h2{font-size:15px;margin:0 0 6px}.scheme p{font-size:12px}.scheme output{font-size:11px;color:#8b9caf;display:block;margin-top:5px}
.badge{font-size:10px;color:#71ddc6;font-weight:normal;margin-left:8px}canvas{display:block;width:100%;height:294px;min-width:0}
details{color:#8b9caf;font-size:12px;margin-top:12px}details p{margin-top:8px;max-width:1000px}
.studies{display:flex;flex-wrap:wrap;gap:8px;margin:2px 0 6px}.studies button{background:#1c2937;color:#b7c8da;border:1px solid #334456;border-radius:5px;padding:7px 12px;cursor:pointer}.studies button.selected{color:#71ddc6;border-color:#71ddc6}#study-note{font-size:12px;margin-bottom:8px}
@media(max-width:660px){main{padding:12px}header{display:block}.source{max-width:none;text-align:left;margin-top:6px}h1{font-size:19px}video{height:32vh}.scheme{grid-template-columns:148px minmax(0,1fr);padding:9px;gap:8px}.scheme h2{font-size:13px}.scheme p{font-size:11px}canvas{height:270px}}
</style>
<main>
<header><div><h1>视频与频谱动作对比</h1><p>同一视频，分组比较动作、窗口与主峰表现。</p></div>
<a class="source" href="__SOURCE__" target="_blank" rel="noopener">__TITLE__<br>原作者：__AUTHOR__ · YouTube</a></header>
<div class="player"><video id="video" controls loop playsinline preload="auto" aria-label="参考视频"><source src="../youtube-cT2nu16IB3g/reference.mp4" type="video/mp4"></video></div>
<div class="status"><span id="status">加载视频…</span><span>频谱区域高度 ×3 · 播放、暂停和拖动均以上方视频为准</span></div>
<div class="studies" aria-label="选择对比内容"></div><p id="study-note"></p>
<div class="schemes">
<section class="scheme"><div><h2>上一版 · 速度冲击</h2><p>保留第四轮的弹簧与慢谱形</p><output></output></div><canvas aria-label="上一版速度冲击"></canvas></section>
<section class="scheme"><div><h2>快起跳 · 快谱形</h2><p>上升单独加快，保留弹性回落</p><output></output></div><canvas aria-label="快起跳与快谱形"></canvas></section>
<section class="scheme preferred"><div><h2>连续重音 · 保留幅度<span class="badge">实验</span></h2><p>恢复强弱变化，持续与渐强也响应</p><output></output></div><canvas aria-label="连续重音与原幅度"></canvas></section>
</div>
<details><summary>关于本次对比</summary><p>只使用当前指定的 cT2nu16IB3g 视频。切换分组保持视频位置和播放状态。全部保持 40–12000 Hz、64 个 log 频带，没有按本曲频点、BPM 或时间点设置参数。新分支在驱动侧检测能量归一化后的谱形正向变化，显示侧独立比较相对谱形与原幅度；前两行保留相同相对谱形，第三行改变幅度表示并增加持续音底层。窗口组继续检查长窗迟滞、短窗接管，峰形组比较空间核与聚合。事件候选保留峰值谱形归一化，幅度候选共用固定满高参考，均未按整曲最大值另行缩放。分析按音频块顺序计算，页面根据视频当前时间回放对应柱高。素材只用于本地试听对比，原作品权利归原作者。</p></details>
</main>
<script>
const recording=__RECORDING__;
const video=document.querySelector('#video'),status=document.querySelector('#status');
const canvases=[...document.querySelectorAll('canvas')],outputs=[...document.querySelectorAll('output')];
const contexts=canvases.map(canvas=>canvas.getContext('2d'));
const titles=[...document.querySelectorAll('.scheme h2')],notes=[...document.querySelectorAll('.scheme p')];
let visibleRows=[];
let lastFrame=-1;
function chooseStudy(index){
 const study=recording.studies[index];
 visibleRows=study.keys.map(key=>recording.variants.findIndex(variant=>variant.key===key));
 visibleRows.forEach((row,i)=>{titles[i].textContent=recording.variants[row].name;notes[i].textContent=recording.variants[row].note;canvases[i].setAttribute('aria-label',recording.variants[row].name);});
 document.querySelector('#study-note').textContent=study.note;
 document.querySelectorAll('.studies button').forEach((button,i)=>button.classList.toggle('selected',i===index));
 lastFrame=-1;paint(true);
}
recording.studies.forEach((study,index)=>{const button=document.createElement('button');button.textContent=study.name;button.addEventListener('click',()=>chooseStudy(index));document.querySelector('.studies').append(button);});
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
  const middle=(height-20)/2,available=middle-6;
  ctx.strokeStyle='#253242';ctx.lineWidth=1;
  for(const level of [-1,0,1]){ctx.beginPath();ctx.moveTo(0,middle-level*available);ctx.lineTo(width,middle-level*available);ctx.stroke();}
  const slot=width/64;ctx.fillStyle='#71ddc6';
  const levels=frame[visibleRows[row]];
  for(let band=0;band<64;band++){const value=levels[band]*available;ctx.fillRect((band+.16)*slot,middle-value,Math.max(1,slot*.68),value*2);}
  const variant=recording.variants[visibleRows[row]];ctx.fillStyle='#8b9caf';ctx.font='10px sans-serif';
  for(const fraction of [0,.25,.5,.75,1]){const frequency=variant.log?variant.low*Math.pow(variant.high/variant.low,fraction):variant.low+(variant.high-variant.low)*fraction;ctx.textAlign=fraction===0?'left':fraction===1?'right':'center';ctx.fillText(frequency>=1000?(frequency/1000).toFixed(1)+'k':Math.round(frequency)+'',fraction*width,height-2);}
  outputs[row].textContent='峰高 '+Math.max(...levels).toFixed(2);
 });
 status.textContent=(video.seeking?'定位中':video.paused?'已暂停':'播放中')+' · '+clock(video.currentTime)+' / '+clock(video.duration);
}
function tick(){paint();requestAnimationFrame(tick);}
for(const event of ['loadeddata','loadedmetadata','play','pause','seeked','seeking','ended','ratechange'])video.addEventListener(event,()=>paint(true));
video.addEventListener('error',()=>{status.textContent='视频加载失败，请确认 reference.mp4 位于页面旁的 youtube-cT2nu16IB3g 缓存目录。';});
window.addEventListener('resize',()=>paint(true));chooseStudy(0);tick();
</script>
</html>'''
page = (template.replace("__SOURCE__", html.escape(provenance["source"], quote=True))
        .replace("__TITLE__", html.escape(provenance["title"]))
        .replace("__AUTHOR__", html.escape(provenance["author"]))
        .replace("__RECORDING__", json.dumps(data, separators=(",", ":"))))
report = CACHE / "rhythm-comparison.html"
report.write_text(page, encoding="utf-8")
print(f"Saved single-video comparison: {len(recorded)} frames, {duration:g} seconds")
