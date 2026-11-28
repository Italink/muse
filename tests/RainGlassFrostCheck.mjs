import fs from 'node:fs';
import path from 'node:path';
import {spawn} from 'node:child_process';
import {fileURLToPath,pathToFileURL} from 'node:url';
import assert from 'node:assert/strict';
const root=path.resolve(path.dirname(fileURLToPath(import.meta.url)),'..');
const out=path.join(root,'build/rain-glass-verification/frost-064-change');
const profile=fs.mkdtempSync(path.join(out,'edge-frost-'));
const child=spawn('C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe',[
  '--headless=new','--no-first-run','--no-default-browser-check','--remote-debugging-port=0',
  `--user-data-dir=${profile}`,'--window-size=1200,675','about:blank'
],{windowsHide:true,stdio:['ignore','ignore','pipe']});
let socket,stderr='';
child.stderr.on('data',data=>stderr+=data);
const sleep=ms=>new Promise(resolve=>setTimeout(resolve,ms));
async function wait(test){for(let i=0;i<150;i++){const value=await test();if(value)return value;await sleep(100);}throw new Error('Timeout '+stderr.slice(-300));}
const report={ok:false,input:'deterministic Bridge spectrum; fixed rain and scene time',desktopCapture:false};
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
  await send('Page.navigate',{url:pathToFileURL(path.join(root,'wallpapers/rain-glass/index.html')).href+'?time=2.7&capture=1'});
  await wait(()=>evaluate('!!window.museRain&&!!window.rainCityPhoto?.complete&&!!window.rainEnvironmentPhoto?.complete'));
  report.defaultFrost=await evaluate('window.museRain.snapshot().settings.frost');
  assert.equal(report.defaultFrost,.64);
  await evaluate(`window.__send({type:'settings',values:{sceneMotion:false,musicReactive:false}});
    window.__send({type:'audio',streamId:'frost-check',bands:RainGlassAudio.synthetic(4.7).bands,beatPulse:0,onsetPulse:0});
    window.__pixels=()=>{const c=document.querySelector('canvas'),p=document.createElement('canvas');p.width=c.width;p.height=c.height;const x=p.getContext('2d');x.drawImage(c,0,0);return x.getImageData(0,0,p.width,p.height).data;};
    window.__edge=p=>{let sum=0,n=0;for(let y=1;y<674;y++)for(let x=1;x<1199;x++){const k=(y*1200+x)*4;sum+=Math.abs(p[k]-p[k-4])+Math.abs(p[k+1]-p[k-3])+Math.abs(p[k+2]-p[k-2]);n+=3;}return sum/n;};
  `);
  for(const [label,value] of [['before',.36],['after',.64]]){
    await evaluate(`window.__send({type:'settings',values:{frost:${value}}});window.__advance();window.__${label}=window.__pixels();`);
    report[label]=await evaluate(`({snapshot:window.museRain.snapshot(),edgeEnergy:window.__edge(window.__${label})})`);
    assert.equal(report[label].snapshot.renderer,'WebGL2');
    assert.deepEqual(report[label].snapshot.errors,[]);
    const shot=await send('Page.captureScreenshot',{format:'png',captureBeyondViewport:false});
    fs.writeFileSync(path.join(out,`${label}.png`),Buffer.from(shot.data,'base64'));
  }
  report.pixelDelta=await evaluate('window.__after.reduce((sum,v,i)=>sum+Math.abs(v-window.__before[i]),0)/window.__after.length');
  report.edgeRatio=report.after.edgeEnergy/report.before.edgeEnergy;
  assert(report.pixelDelta>.1,'Frost must change actual rendered pixels');
  assert(report.edgeRatio<1,'Heavier frost must soften background edges');
  const before=report.before.snapshot,after=report.after.snapshot;
  for(const key of ['releaseMs','gain','spectrumBrightness','curtainCount','rainAmount','curtainSoftness'])assert.equal(before.settings[key],after.settings[key]);
  assert.equal(after.settings.releaseMs,20);
  assert.equal(after.settings.curtainCount,256);
  assert.equal(before.lightPeak,after.lightPeak,'Frost must not change audio response');
  report.ok=true;
  console.log(JSON.stringify({defaultFrost:report.defaultFrost,pixelDelta:report.pixelDelta,edgeRatio:report.edgeRatio,responseUnchanged:true},null,2));
  console.log('PASS actual WebGL2 frost A/B and unchanged reference spectrum response');
}catch(error){report.failure=String(error.stack);console.error(error.stack);process.exitCode=1;}
finally{fs.writeFileSync(path.join(out,'browser-report.json'),JSON.stringify(report,null,2));socket?.close();child.kill();}
