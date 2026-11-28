import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import {spawn} from 'node:child_process';
import assert from 'node:assert/strict';
import {fileURLToPath,pathToFileURL} from 'node:url';
const root=path.resolve(path.dirname(fileURLToPath(import.meta.url)),'..'),pkg=path.join(root,'wallpapers/rain-glass');
const ev=path.join(root,'build/rain-glass-verification/pane-regression'),rev=path.join(ev,'frames');
fs.mkdirSync(rev,{recursive:true});
const manifest=JSON.parse(fs.readFileSync(path.join(pkg,'wallpaper.json'),'utf8'));
const values=Object.fromEntries(manifest.settings.map(s=>[s.key,s.default]));
const profile=fs.mkdtempSync(path.join(os.tmpdir(),'muse-record-shop-front-back-'));
const proc=spawn('C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe',['--headless=new','--no-first-run','--no-default-browser-check','--remote-debugging-port=0','--remote-debugging-address=127.0.0.1','--user-data-dir='+profile,'about:blank'],{windowsHide:true,stdio:'ignore'});
const sleep=t=>new Promise(r=>setTimeout(r,t));
async function wait(f){for(let i=0;i<140;i++){try{let v=await f();if(v)return v;}catch{}await sleep(75);}throw Error('Timeout');}
const report={cases:[],errors:[],network:[]};let ws,send;
try{
  await wait(()=>fs.existsSync(path.join(profile,'DevToolsActivePort')));const port=fs.readFileSync(path.join(profile,'DevToolsActivePort'),'utf8').split(/\s/)[0];
  const page=(await(await fetch('http://127.0.0.1:'+port+'/json/list')).json()).find(x=>x.type==='page');
  ws=new WebSocket(page.webSocketDebuggerUrl);await new Promise((r,j)=>{ws.onopen=r;ws.onerror=j;});
  let i=0;const pending=new Map();ws.onmessage=e=>{const z=JSON.parse(e.data),p=pending.get(z.id);
    if(p){pending.delete(z.id);z.error?p.j(Error(JSON.stringify(z.error))):p.r(z.result);}
    if(z.method==='Runtime.exceptionThrown')report.errors.push(z.params.exceptionDetails.text);
    if(z.method==='Network.requestWillBeSent'&&/^https?:/.test(z.params.request.url))report.network.push(z.params.request.url);
  };
  send=(method,params={})=>new Promise((r,j)=>{const id=++i;pending.set(id,{r,j});ws.send(JSON.stringify({id,method,params}));});
  const js=async expression=>{let z=await send('Runtime.evaluate',{expression,returnByValue:true,awaitPromise:true});if(z.exceptionDetails)throw Error(z.exceptionDetails.exception?.description??z.exceptionDetails.text);return z.result.value;};
  await send('Runtime.enable');await send('Page.enable');await send('Network.enable');
  await send('Page.addScriptToEvaluateOnNewDocument',{source:`let now=3000,idx=0;const queue=new Map();performance.now=()=>now;requestAnimationFrame=f=>{const i=++idx;queue.set(i,f);return i};cancelAnimationFrame=i=>queue.delete(i);
    window.step=()=>{now+=1000/24;const c=[...queue.values()];queue.clear();c.forEach(f=>f(now));};
    if(location.search.includes('noGL=1')){const get=HTMLCanvasElement.prototype.getContext;HTMLCanvasElement.prototype.getContext=function(t,...a){return t==='webgl2'?null:get.call(this,t,...a);};}`});
  const signatures={};
  const rows=[['wide',1440,810,['front','back','dark-front','dark-back']],['narrow',600,820,['front','back','dark-front']],['canvas',960,540,['front','back','dark-front']]];
  for(const [view,w,h,cases] of rows){
    await send('Emulation.setDeviceMetricsOverride',{width:w,height:h,mobile:false,deviceScaleFactor:1});
    for(const test of cases){
      const rear=test.endsWith('back'),dark=test.startsWith('dark');
      const input={...values,spectrumPosition:rear?'back':'front'};
      const query=new URLSearchParams({...input,capture:1,h3Review:1,time:'5.34375',silent:dark?'1':'0',noGL:view==='canvas'?'1':'0',case:view+'-'+test});
      if(test==='front')query.delete('spectrumPosition');
      await send('Page.navigate',{url:pathToFileURL(path.join(pkg,'index.html')).href+'?'+query});
      await wait(()=>js('location.search.includes("case='+view+'-'+test+'")&&window.museRain&&rainH3Street.state().ready&&rainEnvironmentPhoto.naturalWidth&&rainCityPhoto.naturalWidth'));
      await js('rainH3Street.reviewFrame(5.34375)');await js('step();step();step()');
      const s=await js('museRain.snapshot()');
      assert.equal(s.exhibit,'record-shop-light-curtain');assert.deepEqual(s.settings,input);
      assert.equal(s.renderer,view==='canvas'?'Canvas2D-fallback':'WebGL2');
      if(view!=='canvas'){assert.deepEqual(s.errors,[]);assert.equal(await js('document.querySelector("canvas").getContext("webgl2").getError()'),0);}
      assert.equal(s.background,'static-plate-with-street-patch');assert.equal(s.streetFilm.width,352);
      assert(dark?s.peak===0:s.peak>0);
      const png=await js('document.querySelector("canvas").toDataURL("image/png").split(",")[1]');
      fs.writeFileSync(path.join(rev,view+'-'+test+'.png'),Buffer.from(png,'base64'));
      if(view==='wide'){
        signatures[test]=await js(`(()=>{const canvas=document.querySelector('canvas'),copy=document.createElement('canvas');copy.width=canvas.width;copy.height=canvas.height;
          const ctx=copy.getContext('2d');ctx.drawImage(canvas,0,0);const p=ctx.getImageData(Math.round(copy.width*.53),Math.round(copy.height*.24),Math.round(copy.width*.315),Math.round(copy.height*.39));
          let out='';for(let i=0;i<p.data.length;i+=4){out+=String.fromCharCode(Math.round(.2126*p.data[i]+.7152*p.data[i+1]+.0722*p.data[i+2]));}return {w:p.width,bytes:btoa(out)};})()`);
      }
      report.cases.push({view,test,peak:s.peak,light:s.lightPeak,film:s.streetFilm.time,photoFrame:s.photoFrame,pos:s.spectrumPosition,renderer:s.renderer});
    }
  }
  const lum=k=>Buffer.from(signatures[k].bytes,'base64'),dark=lum('dark-front'),w=signatures.front.w;
  assert.deepEqual(dark,lum('dark-back'));
  const fine=k=>{const p=lum(k);let high=0,sum=0,previous=0;for(let i=0;i<p.length;i++){const v=Math.max(0,p[i]-dark[i]);sum+=v;if(i%w)high+=Math.abs(v-previous);previous=v;}assert(sum>0);return high/sum;};
  report.hazeRatio=fine('back')/fine('front');assert(report.hazeRatio<.8,'Rear pane must optically diffuse the emitted spectrum');
  await send('Page.navigate',{url:pathToFileURL(path.join(pkg,'preview.html')).href});
  await wait(()=>js('document.querySelectorAll("input[name=spectrumPosition]").length===2'));
  const check=()=>js('({pos:museRain.snapshot().settings.spectrumPosition,labels:[...document.querySelectorAll(".pane-preview label")].map(v=>v.textContent),href:location.href,time:performance.timeOrigin})');
  const a=await check();await js('document.querySelector("input[value=back]").click()');const b=await check();
  await js('document.querySelector("input[value=front]").click()');const c=await check();
  assert.deepEqual([a.pos,b.pos,c.pos],['front','back','front']);assert.deepEqual(a.labels,['玻璃前','玻璃后']);assert.equal(a.time,b.time);assert.equal(b.time,c.time);report.livePreviewPositions=[a.pos,b.pos,c.pos];
  assert.deepEqual(report.errors,[]);assert.deepEqual(report.network,[]);report.ok=true;
}catch(e){report.failure=String(e.stack);console.error(e.stack);process.exitCode=1;}
finally{fs.writeFileSync(path.join(ev,'views.json'),JSON.stringify(report,null,2));if(send)try{await Promise.race([send('Browser.close'),sleep(400)]);}catch{}ws?.close();if(proc.exitCode===null)proc.kill();}
console.log(JSON.stringify({ok:report.ok??false,rows:report.cases.length}));
