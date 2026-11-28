import fs from 'node:fs';
import path from 'node:path';
import {spawn} from 'node:child_process';
import {fileURLToPath, pathToFileURL} from 'node:url';
import assert from 'node:assert/strict';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const baseline = path.join(root, 'build/rain-glass-verification/reference-default-alignment');
const out = process.env.RAIN_REFERENCE_OUTPUT || baseline;
const profile = fs.mkdtempSync(path.join(out, 'edge-rendered-reference-'));
const child = spawn('C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe', [
  '--headless=new', '--no-first-run', '--no-default-browser-check', '--remote-debugging-port=0',
  `--user-data-dir=${profile}`, '--window-size=1200,675', 'about:blank'
], {windowsHide: true, stdio: ['ignore', 'ignore', 'pipe']});
let socket, stderr = '';
child.stderr.on('data', data => stderr += data);
const sleep = ms => new Promise(resolve => setTimeout(resolve, ms));
async function wait(test) {
  for (let i = 0; i < 150; i++) {const result = await test(); if (result) return result; await sleep(100);}
  throw new Error('Timeout: ' + stderr.slice(-300));
}
const report = {ok: false, input: 'deterministic Bridge spectrum, manual 60 FPS clock', desktopCapture: false};
try {
  await wait(() => fs.existsSync(path.join(profile, 'DevToolsActivePort')));
  const port = fs.readFileSync(path.join(profile, 'DevToolsActivePort'), 'utf8').split(/\r?\n/)[0];
  const tabs = await (await fetch(`http://127.0.0.1:${port}/json/list`)).json();
  socket = new WebSocket(tabs.find(tab => tab.type === 'page').webSocketDebuggerUrl);
  await new Promise((resolve, reject) => {socket.onopen = resolve; socket.onerror = reject;});
  let id = 0;
  const pending = new Map();
  socket.onmessage = event => {
    const message = JSON.parse(event.data), item = pending.get(message.id);
    if (item) {pending.delete(message.id); message.error ? item.reject(new Error(JSON.stringify(message.error))) : item.resolve(message.result);}
  };
  const send = (method, params = {}) => new Promise((resolve, reject) => {
    const request = ++id; pending.set(request, {resolve, reject});
    socket.send(JSON.stringify({id: request, method, params}));
  });
  const evaluate = async expression => {
    const result = await send('Runtime.evaluate', {expression, returnByValue: true, awaitPromise: true});
    if (result.exceptionDetails) throw new Error(JSON.stringify(result.exceptionDetails));
    return result.result.value;
  };
  await send('Runtime.enable'); await send('Page.enable');
  await send('Emulation.setDeviceMetricsOverride', {width: 1200, height: 675, deviceScaleFactor: 1, mobile: false});
  await send('Page.addScriptToEvaluateOnNewDocument', {source: `
    window.__clock=0;window.__callbacks=new Map();window.__timers=new Map();window.__next=0;
    performance.now=()=>window.__clock;
    requestAnimationFrame=callback=>{const id=++window.__next;window.__callbacks.set(id,callback);return id;};
    cancelAnimationFrame=id=>window.__callbacks.delete(id);
    setTimeout=(callback,delay=0,...args)=>{const id=++window.__next;window.__timers.set(id,{callback,args,due:window.__clock+Number(delay)});return id;};
    clearTimeout=id=>window.__timers.delete(id);
    window.__listeners=[];
    window.muse={addEventListener:(type,callback)=>window.__listeners.push(callback),postMessage:()=>{}};
    window.__send=data=>window.__listeners.forEach(callback=>callback({data:{version:1,...data}}));
    window.__advance=()=>{window.__clock+=1000/60;for(const [id,timer] of [...window.__timers])if(timer.due<=window.__clock){window.__timers.delete(id);timer.callback(...timer.args);}const pending=[...window.__callbacks.values()];window.__callbacks.clear();pending.forEach(callback=>callback(window.__clock));};
    const upload=WebGL2RenderingContext.prototype.texSubImage2D;
    WebGL2RenderingContext.prototype.texSubImage2D=function(...args){
      if(args[4]===256&&args[5]===1&&args[8]?.length===256)window.__uploaded=Array.from(args[8]);
      return upload.apply(this,args);
    };
  `});
  const stages = [
    ['quiet', Array(256).fill(0), 1], ['low', Array(256).fill(.1), 1],
    ['high-first', Array(256).fill(.8), 1], ['high-held', Array(256).fill(.8), 8],
    ['release-first', Array(256).fill(0), 1], ['silence', Array(256).fill(0), 20],
    ['profile', Array.from({length: 256}, (_, i) => .08 + .72 * Math.pow(Math.max(0, Math.sin(i * .11)), 6)), 1],
    ['stale', null, 40],
    ['resumed', Array.from({length: 256}, (_, i) => .08 + .72 * Math.pow(Math.max(0, Math.sin(i * .11)), 6)), 1]
  ];
  report.runs = {};
  for (const [name, folder] of [
    ['reference', path.join(root, 'wallpapers/spectrum-bars')],
    ['before', path.join(baseline, 'package-before')], ['after', path.join(root, 'wallpapers/rain-glass')]
  ]) {
    await send('Page.navigate', {url: pathToFileURL(path.join(folder, 'index.html')).href + '?time=2.7&capture=1'});
    const isRain = name !== 'reference';
    await wait(() => evaluate(isRain ? '!!window.museRain&&!!window.rainCityPhoto?.complete&&!!window.rainEnvironmentPhoto?.complete' : 'typeof render==="function"&&!!window.museWallpaperDefaults'));
    if (isRain) {
      await evaluate(`window.__send({type:'settings',values:{rainAmount:0,sceneMotion:false,musicReactive:false}});
        const step=RainGlassAudio.prototype.step;
        RainGlassAudio.prototype.step=function(...args){const result=step.apply(this,args);window.__heights=Array.from(this.lightHeights);return result;};`);
    }
    const run = {stages: {}};
    for (const [stage, bands, frames] of stages) {
      await evaluate(`for(let i=0;i<${frames};i++){${bands === null ? '' : `window.__send({type:'audio',streamId:'render-reference',bands:${JSON.stringify(bands)},beatPulse:0,onsetPulse:0});`}window.__advance();}`);
      run.stages[stage] = await evaluate(isRain ? '({heights:window.__heights,uploaded:window.__uploaded,snapshot:window.museRain.snapshot()})' : '({heights:Array.from(heights)})');
      if (isRain) {
        assert.equal(run.stages[stage].snapshot.renderer, 'WebGL2');
        assert.deepEqual(run.stages[stage].snapshot.errors, []);
        assert.equal(run.stages[stage].snapshot.settings.curtainCount, 256);
        assert.equal(run.stages[stage].uploaded.length, 256);
        if(name==='after')assert(!Object.hasOwn(run.stages[stage].snapshot.settings,'barCount'));
        await evaluate(`window.__pixels=()=>{const c=document.querySelector('canvas'),p=document.createElement('canvas');p.width=c.width;p.height=c.height;const x=p.getContext('2d');x.drawImage(c,0,0);return x.getImageData(0,0,p.width,p.height).data;};`);
        if (stage === 'quiet') await evaluate('window.__quietPixels=window.__pixels()');
        if (stage === 'low' || stage === 'high-first') run.stages[stage].top = await evaluate(`(()=>{
          const p=window.__pixels(),b=window.rainShowroom.bounds,f=window.rainShowroom.frame(1200/675);
          const x0=Math.ceil((b[0]-f[0])/f[2]*1200),x1=Math.floor((b[0]+b[2]-f[0])/f[2]*1200);
          for(let y=Math.ceil((b[1]-f[1])/f[3]*675);y<(b[1]+b[3]-f[1])/f[3]*675;y++){
            let sum=0;for(let x=x0;x<x1;x++){const k=(y*1200+x)*4;sum+=.2126*(p[k]-window.__quietPixels[k])+.7152*(p[k+1]-window.__quietPixels[k+1])+.0722*(p[k+2]-window.__quietPixels[k+2]);}
            if(sum/(x1-x0)>6)return y/675;
          }return 1;
        })()`);
        if (stage === 'high-first') await evaluate('window.__firstPixels=window.__pixels()');
        if (stage === 'high-held') run.heldPixelDelta = await evaluate('(()=>{const p=window.__pixels();return p.reduce((sum,v,i)=>sum+Math.abs(v-window.__firstPixels[i]),0)/p.length;})()');
        if (['quiet', 'low', 'high-first', 'high-held', 'release-first', 'profile'].includes(stage)) {
          const shot = await send('Page.captureScreenshot', {format: 'png', captureBeyondViewport: false});
          fs.writeFileSync(path.join(out, `${name}-${stage}.png`), Buffer.from(shot.data, 'base64'));
        }
      }
    }
    report.runs[name] = run;
  }
  let maxError = 0, maxBeforeError = 0;
  for (const [stage] of stages) for (let i = 0; i < 256; i++) {
    const wanted = report.runs.reference.stages[stage].heights[i];
    const after = report.runs.after.stages[stage];
    maxError = Math.max(maxError, Math.abs(after.heights[i] - wanted));
    maxBeforeError = Math.max(maxBeforeError, Math.abs(report.runs.before.stages[stage].heights[i] - wanted));
    assert(Math.abs(after.heights[i] - wanted) < 1e-10, `${stage} rendered band ${i} differs from actual reference page`);
    assert.equal(after.uploaded[i], Math.round(wanted * 255), 'GPU upload must contain the reference envelope, not a separately smoothed version');
  }
  assert(maxBeforeError > .3, 'The replay must catch the old delayed lighting response');
  assert(report.runs.after.heldPixelDelta < .01, 'The first visible high frame must already equal the held high frame');
  assert(report.runs.before.heldPixelDelta > 1, 'The baseline should visibly lag before reaching the same held input');
  const lengthDelta = report.runs.after.stages.low.top - report.runs.after.stages['high-first'].top;
  assert(Math.abs(lengthDelta - .7 * .94 * .38) < .015, 'Actual illuminated length must scale linearly rather than lift weak input and saturate early');
  report.summary = {maxError, maxBeforeError, afterFirstVsHeldPixelDelta: report.runs.after.heldPixelDelta, beforeFirstVsHeldPixelDelta: report.runs.before.heldPixelDelta, renderedLengthDelta: lengthDelta};
  report.ok = true;
  console.log(JSON.stringify(report.summary, null, 2));
  console.log('PASS actual reference page / rain WebGL2 frame replay and GPU upload; first-frame pixels do not lag');
} catch (error) {
  report.failure = String(error.stack); console.error(error.stack); process.exitCode = 1;
} finally {
  fs.writeFileSync(path.join(out, 'rendered-reference-report.json'), JSON.stringify(report, null, 2));
  socket?.close(); child.kill();
}
