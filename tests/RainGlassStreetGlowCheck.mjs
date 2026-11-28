import fs from 'node:fs';
import path from 'node:path';
import {spawn} from 'node:child_process';
import {fileURLToPath,pathToFileURL} from 'node:url';
import assert from 'node:assert/strict';
import {createHash} from 'node:crypto';
const root=path.resolve(path.dirname(fileURLToPath(import.meta.url)),'..');
const out=path.join(root,'build/rain-glass-verification/street-glow-1.5.4');
const label=process.env.RAIN_FLOW_LABEL||'after';
const profile=fs.mkdtempSync(path.join(out,'edge-frost-'));
const child=spawn('C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe',[
  '--headless=new','--no-first-run','--no-default-browser-check','--remote-debugging-port=0',
  `--user-data-dir=${profile}`,'--window-size=1200,675','about:blank'
],{windowsHide:true,stdio:['ignore','ignore','pipe']});
let socket,stderr='';
child.stderr.on('data',data=>stderr+=data);
const sleep=ms=>new Promise(resolve=>setTimeout(resolve,ms));
async function wait(test){for(let i=0;i<150;i++){const value=await test();if(value)return value;await sleep(100);}throw new Error('Timeout '+stderr.slice(-300));}
const report={ok:false,input:'actual production longitudinal glow pulse Shader, projected lane direction, depth-scaled widths and warm/red palette',desktopCapture:false};
report.version=JSON.parse(fs.readFileSync(path.join(root,'wallpapers/rain-glass/wallpaper.json'))).version;
report.sourceHashes=Object.fromEntries(['audio.js','showroom.js','wallpaper.js','shaders.js','wallpaper.json','scene-settings.js','index.html','lighting.js','city-bokeh.jpg'].filter(name=>fs.existsSync(path.join(root,'wallpapers/rain-glass',name))).map(name=>[name,createHash('sha256').update(fs.readFileSync(path.join(root,'wallpapers/rain-glass',name))).digest('hex')]));
try{
  await wait(()=>fs.existsSync(path.join(profile,'DevToolsActivePort')));
  const port=fs.readFileSync(path.join(profile,'DevToolsActivePort'),'utf8').split(/\r?\n/)[0];
  const tabs=await(await fetch(`http://127.0.0.1:${port}/json/list`)).json();
  socket=new WebSocket(tabs.find(tab=>tab.type==='page').webSocketDebuggerUrl);
  await new Promise((resolve,reject)=>{socket.onopen=resolve;socket.onerror=reject;});
  let id=0;const pending=new Map();
  socket.onmessage=event=>{const message=JSON.parse(event.data),item=pending.get(message.id);if(item){pending.delete(message.id);message.error?item.reject(new Error(JSON.stringify(message.error))):item.resolve(message.result);}};
  const send=(method,params={})=>new Promise((resolve,reject)=>{const request=++id;pending.set(request,{resolve,reject});socket.send(JSON.stringify({id:request,method,params}));});
  const evaluate=async expression=>{const result=await send('Runtime.evaluate',{expression,returnByValue:true,awaitPromise:true});if(result.exceptionDetails)throw new Error(JSON.stringify(result.exceptionDetails));return result.result.value;};
  await send('Runtime.enable');await send('Page.enable');
  await send('Emulation.setDeviceMetricsOverride',{width:1200,height:675,deviceScaleFactor:1,mobile:false});
  await send('Page.addScriptToEvaluateOnNewDocument',{source:`
    window.__clock=0;window.__queue=new Map();window.__next=0;window.__listeners=[];
    performance.now=()=>window.__clock;
    requestAnimationFrame=callback=>{const id=++window.__next;window.__queue.set(id,callback);return id;};
    cancelAnimationFrame=id=>window.__queue.delete(id);
    window.muse={addEventListener:(type,callback)=>window.__listeners.push(callback),postMessage:()=>{}};
    window.__send=data=>window.__listeners.forEach(callback=>callback({data:{version:1,...data}}));
    window.__advance=()=>{window.__clock+=1000/60;const queue=[...window.__queue.values()];window.__queue.clear();queue.forEach(callback=>callback(window.__clock));};
  `});
  await send('Page.navigate',{url:pathToFileURL(path.join(root,'wallpapers/rain-glass/index.html')).href+'?capture=1'});
  await wait(()=>evaluate('!!window.museRain&&!!window.rainCityPhoto?.complete&&!!window.rainEnvironmentPhoto?.complete'));
  report.flow=await evaluate(fs.readFileSync(path.join(root,'tests/street-glow-probe.js'),'utf8'));
  console.log(JSON.stringify(report.flow,null,2));
  assert(report.flow.modern,'Add actual longitudinal street glow, not only a cross-street illumination sweep');
  const {goldFar,goldNear,redNear,redFar}=report.flow;
  assert(goldNear.y>goldFar.y+.025&&goldNear.x<goldFar.x-.01,'Warm flow must advance along the left street toward the viewer');
  assert(redFar.y<redNear.y-.02&&redFar.x>redNear.x+.003,'Muted red flow must recede toward the street vanishing point');
  assert(goldNear.alongVariance>goldNear.crossVariance*2,'Glow must stretch along the street, not form floating point lights');
  assert(goldNear.crossVariance>goldFar.crossVariance*1.3,'Near glow must widen with perspective');
  assert(redNear.redOverGreen>goldNear.redOverGreen*1.5,'Keep distinct but restrained warm and tail-light palettes');
  report.ok=true;console.log('PASS real GPU longitudinal flow, opposite directions, elongated glow, near/far width and warm/red layering');
}catch(error){report.failure=String(error.stack);console.error(error.stack);process.exitCode=1;}
finally{fs.writeFileSync(path.join(out,`${label}-flow-report.json`),JSON.stringify(report,null,2));socket?.close();child.kill();}
