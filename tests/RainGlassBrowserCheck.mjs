import fs from 'node:fs';
import path from 'node:path';
import {spawn} from 'node:child_process';
import {fileURLToPath, pathToFileURL} from 'node:url';
import assert from 'node:assert/strict';
import {createHash} from 'node:crypto';
const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const output = path.join(root, 'build/rain-glass-verification');
fs.mkdirSync(output, {recursive: true});
const profile = fs.mkdtempSync(path.join(output, 'edge-test-'));
const edge = process.env.EDGE_BINARY || 'C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe';
const child = spawn(edge, ['--headless=new', '--no-first-run', '--no-default-browser-check', '--remote-debugging-port=0', `--user-data-dir=${profile}`, '--window-size=1600,900', 'about:blank'], {windowsHide: true, stdio: ['ignore','ignore','pipe']});
let stderr = '';
child.stderr.on('data', chunk => {stderr += chunk;});
const sleep = ms => new Promise(resolve => setTimeout(resolve, ms));
const wait = async (test, timeout = 15000) => {
  const until = Date.now() + timeout;
  while (Date.now() < until) {const result = await test(); if (result) return result; await sleep(100);}
  throw new Error('Timed out waiting for browser: ' + stderr.slice(-1000));
};
let socket;
const report = {runtime: 'isolated Edge headless / actual WebGL2', checks: [], errors: []};
try {
  await wait(() => fs.existsSync(path.join(profile, 'DevToolsActivePort')));
  const port = fs.readFileSync(path.join(profile, 'DevToolsActivePort'), 'utf8').split(/\r?\n/)[0];
  const pages = await (await fetch(`http://127.0.0.1:${port}/json/list`)).json();
  socket = new WebSocket(pages.find(page => page.type === 'page').webSocketDebuggerUrl);
  await new Promise((resolve, reject) => {socket.onopen = resolve; socket.onerror = reject;});
  let id = 0;
  const pending = new Map();
  socket.onmessage = event => {
    const msg = JSON.parse(event.data);
    if (msg.id) {const task = pending.get(msg.id); pending.delete(msg.id); msg.error ? task.reject(new Error(JSON.stringify(msg.error))) : task.resolve(msg.result);}
    else if (msg.method === 'Runtime.exceptionThrown') report.errors.push(msg.params.exceptionDetails.text);
  };
  const send = (method, params = {}) => new Promise((resolve, reject) => {const request = ++id; pending.set(request, {resolve,reject}); socket.send(JSON.stringify({id: request,method,params}));});
  const evaluate = async expression => {
    const result = await send('Runtime.evaluate', {expression, returnByValue: true, awaitPromise: true});
    if (result.exceptionDetails) throw new Error(JSON.stringify(result.exceptionDetails));
    return result.result.value;
  };
  await send('Runtime.enable'); await send('Page.enable');
  await send('Emulation.setDeviceMetricsOverride', {width:1600,height:900,deviceScaleFactor:1,mobile:false});
  const url = pathToFileURL(path.join(root, 'wallpapers/rain-glass/index.html')).href;
  const navigate = async suffix => {await send('Page.navigate',{url:url+suffix}); await wait(() => evaluate('!!window.museRain && window.museRain.snapshot().frames > 5'));};
  const shot = async name => {
    const result = await send('Page.captureScreenshot',{format:'png',captureBeyondViewport:false});
    fs.writeFileSync(path.join(output,name),Buffer.from(result.data,'base64'));
    return createHash('sha256').update(result.data).digest('hex');
  };
  await navigate('?time=1.7&capture=1');
  await wait(()=>evaluate("window.museRain.snapshot().background === 'static-plate-with-street-patch' && window.museRain.snapshot().environment === 'local-photographic-asset'"));
  let snapshot = await evaluate('window.museRain.snapshot()');
  report.initial = snapshot;
  assert.equal(snapshot.renderer,'WebGL2'); assert.equal(snapshot.errors.length,0); assert(snapshot.peak>0);
  await shot('preview.png'); report.checks.push({name:'offline synthetic preview',snapshot});
  if(process.env.RAIN_RECORD==='1') {
    await navigate('?capture=1');
    const recorded=await evaluate(`new Promise(resolve=>{const canvas=document.querySelector('canvas');const stream=canvas.captureStream(30);const recorder=new MediaRecorder(stream,{mimeType:'video/webm;codecs=vp9',videoBitsPerSecond:6000000});const chunks=[];recorder.ondataavailable=e=>chunks.push(e.data);recorder.onstop=()=>{stream.getTracks().forEach(track=>track.stop());const reader=new FileReader();reader.onload=()=>resolve(reader.result.split(',')[1]);reader.readAsDataURL(new Blob(chunks,{type:'video/webm'}));};recorder.start();setTimeout(()=>recorder.stop(),8000);})`);
    fs.writeFileSync(path.join(output,'preview-motion.webm'),Buffer.from(recorded,'base64'));
    report.checks.push({name:'8-second actual realtime canvas recording, 30 FPS stream'});
  }
  await navigate('?rainAmount=0&showSpectrum=false&sceneMotion=false&capture=1');
  await wait(()=>evaluate("window.museRain.snapshot().background === 'static-plate-with-street-patch'"));
  const settledFrame=await evaluate('window.museRain.snapshot().frames');
  await wait(async()=>await evaluate('window.museRain.snapshot().frames')>settledFrame+4);
  const staticA=await shot('lights-static-a.png');await sleep(650);const staticB=await shot('lights-static-b.png');
  assert.equal(staticA,staticB,'motion disabled, rain zero and spectrum hidden must produce a stable image');
  await navigate('?rainAmount=0&showSpectrum=false&sceneMotion=true&capture=1');
  await wait(()=>evaluate("window.museRain.snapshot().background === 'static-plate-with-street-patch'"));
  const motionA=await shot('lights-motion-a.png');await sleep(1200);const motionB=await shot('lights-motion-b.png');
  assert.notEqual(motionA,motionB,'lights must animate independently of rain and audio');
  report.checks.push({name:'visual A/B proves independent dynamic lights; static control remains pixel-identical'});
  await navigate('?silent=1&capture=1');
  snapshot = await evaluate('window.museRain.snapshot()');
  assert.equal(snapshot.peak,0); assert.equal(snapshot.errors.length,0);
  const rainTime = snapshot.rainTime; await sleep(350);
  assert((await evaluate('window.museRain.snapshot().rainTime'))>rainTime);
  await shot('silent.png'); report.checks.push({name:'silence retains animated rain, zero spectrum',snapshot});
  const fakeBridge = `window.__messages=[];window.__posted=[];window.muse={addEventListener:(type,listener)=>window.__messages.push(listener),postMessage:message=>{window.__ready=message;window.__posted.push(message)}};window.__send=data=>window.__messages.forEach(listener=>listener({data:{version:1,...data}}));`;
  await send('Page.addScriptToEvaluateOnNewDocument',{source:fakeBridge});
  await navigate('?capture=1');
  assert.equal(await evaluate('window.__ready.type'),'ready');
  await evaluate(`window.__send({type:'audio',streamId:'test',bands:Array(256).fill(.6),onsetPulse:1,beatPulse:1})`);
  await sleep(250);
  snapshot = await evaluate('window.museRain.snapshot()');
  assert.equal(snapshot.mode,'host-audio'); assert(snapshot.peak>.5 && snapshot.pulse>0);
  report.checks.push({name:'Bridge v1 settings/audio handshake',snapshot});
  await navigate('?time=2.7&capture=1&rainAmount=0&sceneMotion=false&musicReactive=false&spectrumPosition=front&spectrumMirror=false');
  await evaluate(`window.__send({type:'settings',values:{rainAmount:0,sceneMotion:false,musicReactive:false,spectrumPosition:'front',spectrumMirror:false}})`);
  await wait(()=>evaluate("window.museRain.snapshot().background==='static-plate-with-street-patch'"));
  await evaluate(`window.__send({type:'audio',streamId:'city-bass',bands:Array.from({length:256},(_,i)=>i<40?.85:0),beatPulse:0,onsetPulse:0})`);
  await sleep(240);const bassImage=await shot('city-bass-profile.png');
  await evaluate(`window.__send({type:'audio',streamId:'city-treble',bands:Array.from({length:256},(_,i)=>i>215?.85:0),beatPulse:0,onsetPulse:0})`);
  await sleep(240);const trebleImage=await shot('city-treble-profile.png');
  assert.notEqual(bassImage,trebleImage,'different frequency distributions must light different scene regions');
  await evaluate(`window.__send({type:'audio',streamId:'city-treble',bands:[],beatPulse:0,onsetPulse:0})`);await sleep(2500);
  assert.equal(await evaluate('window.museRain.snapshot().peak'),0);await shot('city-silent-profile.png');
  report.checks.push({name:'scene-integrated frequency A/B changes actual city lights and reflections; empty input returns to ambient scene'});
  await navigate('?capture=1');
  const schema = JSON.parse(fs.readFileSync(path.join(root,'wallpapers/rain-glass/wallpaper.json'))).settings;
  for (const item of schema) {
    const values = item.type === 'number' ? [item.min,item.max,item.default] : item.type === 'boolean' ? [!item.default,item.default] : item.type === 'color' ? ['#88CCDD',item.default] : item.options.map(option=>option.value);
    for (const value of values) {
      await evaluate(`window.__send({type:'settings',values:${JSON.stringify({[item.key]:value})}})`);
      await sleep(35);
      const state = await evaluate('window.museRain.snapshot()');
      assert.equal(state.settings[item.key],value); assert.equal(state.errors.length,0,item.key);
    }
    await evaluate(`window.__send({type:'settings',values:${JSON.stringify({[item.key]:item.default})}})`);
  }
  report.checks.push({name:'all manifest parameter values and limits',count:schema.length});
  await evaluate(`window.__send({type:'settings',values:{sceneMotion:false}})`);await sleep(150);
  const pausedTime=await evaluate('window.museRain.snapshot().sceneTime');await sleep(200);
  assert.equal(await evaluate('window.museRain.snapshot().sceneTime'),pausedTime);
  await evaluate(`window.__send({type:'settings',values:{sceneMotion:true,motionAmount:1}})`);await sleep(150);
  assert((await evaluate('window.museRain.snapshot().sceneTime'))>pausedTime);
  report.checks.push({name:'lights pause/resume preserves phase instead of jumping to a different scene'});
  await evaluate(`window.__send({type:'audio',streamId:'test2',bands:[]})`); await sleep(2600);
  assert.equal(await evaluate('window.museRain.snapshot().peak'),0);
  report.checks.push({name:'real Bridge empty audio fades to zero'});
  for (const [width,height,dpr] of [[900,1400,1],[2560,1080,1],[1000,700,2],[3840,2160,1]]) {
    await send('Emulation.setDeviceMetricsOverride',{width,height,deviceScaleFactor:dpr,mobile:false});
    await sleep(400); snapshot=await evaluate('window.museRain.snapshot()');
    assert(snapshot.width*snapshot.height<=8294400*1.01); assert.equal(snapshot.errors.length,0);
    report.checks.push({name:'resize/DPR',viewport:[width,height,dpr],render:[snapshot.width,snapshot.height]});
  }
  await sleep(3500); snapshot=await evaluate('window.museRain.snapshot()');
  report.checks.push({name:'measured browser performance',snapshot});
  await send('Emulation.setDeviceMetricsOverride',{width:1600,height:900,deviceScaleFactor:1,mobile:false});
  await evaluate(`window.__send({type:'settings',values:{frameRate:'30',renderScale:.5}})`); await sleep(1600);
  snapshot=await evaluate('window.museRain.snapshot()');
  const rateStart=performance.now(),frameStart=snapshot.frames;
  await sleep(1400);snapshot=await evaluate('window.museRain.snapshot()');
  const measuredRate=(snapshot.frames-frameStart)*1000/(performance.now()-rateStart);
  assert(measuredRate<=32 && measuredRate>0); assert.equal(snapshot.width,800); assert.equal(snapshot.height,450);
  report.checks.push({name:'30 FPS / half resolution',measuredRate,snapshot});
  await evaluate(`window.__send({type:'settings',values:{frameRate:'60',renderScale:1}})`);
  await sleep(300);
  const frames=await evaluate('window.museRain.snapshot().frames');
  await evaluate(`window.__loss=document.querySelector('canvas').getContext('webgl2').getExtension('WEBGL_lose_context'); window.__loss.loseContext(); setTimeout(()=>window.__loss.restoreContext(),200);`);
  await wait(async()=>{const state=await evaluate('window.museRain.snapshot()');return state.frames>frames+5 && state.contextLosses>0;});
  snapshot=await evaluate('window.museRain.snapshot()'); assert.equal(snapshot.renderer,'WebGL2'); assert.equal(snapshot.errors.length,0);
  report.checks.push({name:'WebGL context loss/recovery',snapshot});
  await send('Page.navigate',{url:pathToFileURL(path.join(root,'apps/muse/hub/index.html')).href});
  await wait(()=>evaluate("!!window.museSettingsTree && window.__ready?.type === 'ready'"));
  const manifest=JSON.parse(fs.readFileSync(path.join(root,'wallpapers/rain-glass/wallpaper.json')));
  const defaults=Object.fromEntries(manifest.settings.map(item=>[item.key,item.default]));
  await evaluate(`window.__send(${JSON.stringify({type:'catalog',packages:[manifest],selected:manifest.id,values:defaults})}); window.__send({type:'navigate',panel:'settings'});`);
  const tree=await evaluate(`Array.from(document.querySelectorAll('.setting-node')).map(row=>({key:row.dataset.settingKey,parent:row.parentElement.closest('.setting-node')?.dataset.settingKey||null}))`);
  assert.equal(tree.length,schema.length);
  for(const item of schema)assert.equal(tree.find(row=>row.key===item.key).parent,item.parent||null);
  const change=async(key,value)=>evaluate(`(()=>{const input=document.querySelector('[data-setting="${key}"]');${typeof value==='boolean'?`input.checked=${value}`:`input.value=${JSON.stringify(String(value))}`};input.dispatchEvent(new Event('input',{bubbles:true}));})()`);
  const hidden=key=>evaluate(`document.querySelector('[data-setting-key="${key}"]').hidden`);
  await change('reactivity',1.15); await change('musicReactive',false); assert(await hidden('reactivity'));
  await change('musicReactive',true); assert.equal(await evaluate(`document.querySelector('[data-setting="reactivity"]').value`),'1.15');
  for(const key of ['cityLightResponse','barCount','spectrumPlacement','spectrumDiffusion']){
    assert.equal(await evaluate(`document.querySelector('[data-setting="${key}"]')===null`),true,key);
  }
  await change('spectrumBrightness',.6375);
  await change('showSpectrum',false); assert(await hidden('spectrumBrightness')); await change('showSpectrum',true);
  assert.equal(await hidden('spectrumBrightness'),false);
  assert.equal(await evaluate("document.querySelector('[data-setting=spectrumBrightness]').valueAsNumber"),.6375);
  await change('spectrumPosition','back');await change('showSpectrum',false);assert(await hidden('spectrumPosition'));
  await change('showSpectrum',true);assert.equal(await evaluate("document.querySelector('[data-setting=spectrumPosition]').value"),'back');await change('spectrumPosition','front');
  await change('audioSource','drums'); assert.equal(await hidden('stemPerformance'),false);
  await change('stemPerformance','quality'); await change('audioSource','mix'); assert(await hidden('stemPerformance'));
  await change('audioSource','drums'); assert.equal(await evaluate(`document.querySelector('[data-setting="stemPerformance"]').value`),'quality');
  await change('advanced',true); assert.equal(await hidden('spectrumMirror'),false);
  await change('spectrumMirror',false);await change('releaseMs',80);await change('showSpectrum',false);
  assert(await hidden('spectrumMirror'));assert(await hidden('releaseMs'));assert.equal(await hidden('refraction'),false);
  await change('showSpectrum',true);assert.equal(await hidden('releaseMs'),false);
  assert.equal(await evaluate("document.querySelector('[data-setting=releaseMs]').valueAsNumber"),80);
  assert.equal(await evaluate("document.querySelector('[data-setting=spectrumMirror]').checked"),false);
  for(const [width,height] of [[1600,1000],[700,1100]]) {
    await send('Emulation.setDeviceMetricsOverride',{width,height,deviceScaleFactor:1,mobile:false}); await sleep(200);
    assert(await evaluate('document.documentElement.scrollWidth<=innerWidth+1'));
    const overflow=await evaluate(`Array.from(document.querySelectorAll('[data-setting]')).filter(input=>input.getClientRects().length).filter(input=>{const r=input.getBoundingClientRect();return r.left<0||r.right>innerWidth+1}).map(input=>input.dataset.setting)`);
    assert.deepEqual(overflow,[]); await shot(width===700?'hub-narrow.png':'hub-wide.png');
  }
  report.checks.push({name:'real Hub DOM hierarchy, conditional branches preserve values, wide/narrow no overflow',count:tree.length});
  await send('Network.enable');
  await send('Network.emulateNetworkConditions',{offline:true,latency:0,downloadThroughput:0,uploadThroughput:0});
  await navigate('?silent=1');
  await wait(()=>evaluate("window.museRain.snapshot().background==='static-plate-with-street-patch'"));
  assert.equal((await evaluate('window.museRain.snapshot()')).errors.length,0);
  report.checks.push({name:'offline local photographic asset and scripts'});
  await send('Page.addScriptToEvaluateOnNewDocument',{source:`window.__getContext=HTMLCanvasElement.prototype.getContext;HTMLCanvasElement.prototype.getContext=function(type,...args){return type==='webgl2'?null:window.__getContext.call(this,type,...args)};`});
  await navigate('?silent=1'); snapshot=await evaluate('window.museRain.snapshot()');
  assert.equal(snapshot.renderer,'Canvas2D-fallback'); assert(snapshot.frames>5);
  report.checks.push({name:'graceful Canvas2D fallback without WebGL2',snapshot});
  assert.equal(report.errors.length,0);
  report.ok=true;
  console.log('PASS',report.checks.map(check=>check.name).join('; '));
} catch (error) {report.ok=false; report.failure=String(error.stack); console.error(error); process.exitCode=1;}
finally {
  fs.writeFileSync(path.join(output,'browser-report.json'),JSON.stringify(report,null,2));
  socket?.close(); child.kill();
}
