import fs from 'node:fs';
import path from 'node:path';
import {spawn} from 'node:child_process';
import {fileURLToPath, pathToFileURL} from 'node:url';
import assert from 'node:assert/strict';
import {createHash} from 'node:crypto';
const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const output = path.join(root, 'build/rain-glass-verification/street-glow-1.5.4');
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
const report = {runtime: 'isolated Edge headless / actual WebGL2', input: 'default parameters, synthetic spectrum, no audio, not desktop capture', errors: []};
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
  await navigate('?capture=1');
  await wait(()=>evaluate("window.museRain.snapshot().background==='static-plate-with-street-patch'"));
  const recorded=await evaluate(`new Promise(resolve=>{const canvas=document.querySelector('canvas');const stream=canvas.captureStream(30);const recorder=new MediaRecorder(stream,{mimeType:'video/webm;codecs=vp9',videoBitsPerSecond:4500000});const chunks=[];recorder.ondataavailable=e=>chunks.push(e.data);recorder.onstop=()=>{stream.getTracks().forEach(track=>track.stop());const reader=new FileReader();reader.onload=()=>resolve(reader.result.split(',')[1]);window.__recordedBlob=new Blob(chunks,{type:'video/webm'});reader.readAsDataURL(window.__recordedBlob);};recorder.start();setTimeout(()=>recorder.stop(),8000);})`);
  const video=path.join(output,'street-glow-1.5.4-preview.webm');
  fs.writeFileSync(video,Buffer.from(recorded,'base64'));
  assert(fs.statSync(video).size>10000);
  report.snapshot=await evaluate('window.museRain.snapshot()');
  assert.equal(report.snapshot.renderer,'WebGL2');assert.deepEqual(report.snapshot.errors,[]);
  const decoded=await evaluate(`new Promise((resolve,reject)=>{const video=document.createElement('video');video.muted=true;const timer=setTimeout(()=>reject(new Error('Recorded video decode timeout')),15000);video.onerror=()=>reject(new Error('Recorded video decode error'));video.onloadeddata=()=>{video.currentTime=3;};video.onseeked=()=>{const canvas=document.createElement('canvas');canvas.width=video.videoWidth;canvas.height=video.videoHeight;canvas.getContext('2d').drawImage(video,0,0);clearTimeout(timer);resolve({width:video.videoWidth,height:video.videoHeight,seekSeconds:video.currentTime,duration:Number.isFinite(video.duration)?video.duration:null,png:canvas.toDataURL('image/png').split(',')[1]});};video.src=URL.createObjectURL(window.__recordedBlob);})`);
  fs.writeFileSync(path.join(output,'street-glow-video-frame.png'),Buffer.from(decoded.png,'base64'));delete decoded.png;
  assert(decoded.width>0&&decoded.height>0&&decoded.seekSeconds>=3);
  report.decodedReadback=decoded;
  report.video=video;report.bytes=fs.statSync(video).size;report.ok=true;
  await shot('street-glow-preview.png');
  console.log(JSON.stringify({ok:true,video,bytes:report.bytes,input:report.input},null,2));
}catch(error){report.failure=String(error.stack);console.error(error.stack);process.exitCode=1;}
finally{fs.writeFileSync(path.join(output,'preview-recording-report.json'),JSON.stringify(report,null,2));socket?.close();child.kill();}
