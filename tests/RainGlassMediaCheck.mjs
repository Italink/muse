import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import assert from 'node:assert/strict';
import {spawn} from 'node:child_process';
import {fileURLToPath,pathToFileURL} from 'node:url';
import {createHash} from 'node:crypto';
import {checkDew} from './RainGlassDewProbe.mjs';
import {checkSleeve} from './RainGlassSleeveProbe.mjs';
import {checkType} from './RainGlassTypeProbe.mjs';
const root=path.resolve(path.dirname(fileURLToPath(import.meta.url)),'..'),pkg=process.env.RAIN_MEDIA_PACKAGE||path.join(root,'wallpapers/rain-glass');
const d=process.env.RAIN_MEDIA_OUTPUT||path.join(root,'build/rain-glass-verification/record-shop-v2.4.2');
const ev=path.join(d,'evidence'),review=path.join(d,'review');
for(const p of [ev,review])fs.mkdirSync(p,{recursive:true});
const profile=fs.mkdtempSync(path.join(os.tmpdir(),'muse-exhibit-'));
const proc=spawn(process.env.EDGE_BINARY||'C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe',['--headless=new','--no-first-run','--no-default-browser-check','--remote-debugging-port=0','--remote-debugging-address=127.0.0.1','--user-data-dir='+profile,'about:blank'],{windowsHide:true,stdio:'ignore'});
const sleep=ms=>new Promise(r=>setTimeout(r,ms));
async function wait(f){let last;for(let i=0;i<140;i++){try{const v=await f();if(v)return v;}catch(e){last=e;}await sleep(60);}throw Error('Timeout: '+last);}
const rpt={shots:{},errors:[],network:[]};let ws,send;
try{
  await wait(()=>fs.existsSync(path.join(profile,'DevToolsActivePort')));const port=fs.readFileSync(path.join(profile,'DevToolsActivePort'),'utf8').trim().split(/\s/)[0];
  const page=(await(await fetch('http://127.0.0.1:'+port+'/json/list')).json()).find(x=>x.type==='page');
  ws=new WebSocket(page.webSocketDebuggerUrl);await new Promise((r,j)=>{ws.onopen=r;ws.onerror=j;});
  let id=0;const pending=new Map();ws.onmessage=e=>{const z=JSON.parse(e.data);if(pending.has(z.id)){const p=pending.get(z.id);pending.delete(z.id);z.error?p.j(Error(JSON.stringify(z.error))):p.r(z.result);}
    if(z.method==='Runtime.exceptionThrown')rpt.errors.push(z.params.exceptionDetails.text);
    if(z.method==='Network.requestWillBeSent'&&/^https?:/.test(z.params.request.url))rpt.network.push(z.params.request.url);};
  send=(method,params={})=>new Promise((r,j)=>{const n=++id;pending.set(n,{r,j});ws.send(JSON.stringify({id:n,method,params}));});
  const js=async expression=>{const z=await send('Runtime.evaluate',{expression,returnByValue:true,awaitPromise:true});if(z.exceptionDetails)throw Error(z.exceptionDetails.exception?.description??z.exceptionDetails.text);return z.result.value;};
  await send('Runtime.enable');await send('Page.enable');await send('Network.enable');
  await send('Page.addScriptToEvaluateOnNewDocument',{source:
    "let now=3000,id=0;const raf=new Map();performance.now=()=>now;requestAnimationFrame=f=>{raf.set(++id,f);return id;};cancelAnimationFrame=i=>raf.delete(i);window.step=(s=1)=>{for(let i=0;i<s;i++){now+=1000/24;const all=[...raf.values()];raf.clear();all.forEach(f=>f(now));}};"+
    "if(location.search.includes('fixture=1')){const e=new EventTarget();window.muse={addEventListener:e.addEventListener.bind(e),postMessage:v=>window.ready=v};window.deliver=data=>e.dispatchEvent(new MessageEvent('message',{data:{version:1,...data}}));}"+
    "if(location.search.includes('flat=1')){const get=HTMLCanvasElement.prototype.getContext;HTMLCanvasElement.prototype.getContext=function(t,...a){return t==='webgl2'?null:get.call(this,t,...a);};}"});
  const monitor=(width,height)=>send('Emulation.setDeviceMetricsOverride',{width,height,mobile:false,deviceScaleFactor:1});
  let seq=0;const pref={rainAmount:.95,rainSpeed:1.3,frost:1,motionAmount:2,cityReflection:.6,curtainCount:141,spectrumBrightness:.6375,spectrumPosition:'back'};
  async function open(dir,extra={}){
    const token=++seq,q=new URLSearchParams({...pref,capture:1,time:5.34375,h3Review:1,...extra,test:token});
    await send('Page.navigate',{url:pathToFileURL(path.join(dir,'index.html')).href+'?'+q});
    await wait(()=>js("new URLSearchParams(location.search).get('test')==='"+token+"'&&!!window.museRain&&rainH3Street.state().ready&&rainEnvironmentPhoto.naturalWidth&&rainCityPhoto.naturalWidth"));
    if(extra.fixture){await js("deliver({type:'settings',values:"+JSON.stringify(pref)+"});step()");
      await wait(()=>js("!document.querySelector('video')&&Math.abs(rainH3Street.state().time-5.34375)<.06"));await sleep(100);
    }else await js('rainH3Street.reviewFrame('+Number(extra.time??5.34375)+')');
    await js('step(3)');
  }
  async function shot(n){
    const s=await js('museRain.snapshot()');
    const b=Buffer.from(await js('document.querySelector("#scene").toDataURL("image/png").split(",")[1]'),'base64');
    fs.writeFileSync(path.join(review,n+'.png'),b);
    const h=createHash('sha256').update(b).digest('hex');
    rpt.shots[n]={sha256:h,renderer:s.renderer,peak:s.peak,media:s.media,film:s.streetFilm.time,frame:s.photoFrame};
    if(s.renderer==='WebGL2'){assert.deepEqual(s.errors,[]);assert.equal(await js('document.querySelector("#scene").getContext("webgl2").getError()'),0);}
    return h;
  }
  await monitor(1440,810);
  const original=process.env.RAIN_MEDIA_BEFORE||path.join(d,'original');
  rpt.typography=await checkType({js,open,monitor,wait,shot,pkg,original:fs.existsSync(path.join(original,'index.html'))?original:null,sample:process.env.RAIN_SLEEVE_SAMPLE,metadata:process.env.RAIN_TRACK_SAMPLE,horizontal:process.env.RAIN_MEDIA_HORIZONTAL});
  let prior;
  if(fs.existsSync(path.join(original,'index.html'))){
    await open(original);prior=await shot('original');
    await open(original,{exhibitDemo:1,time:9.25,spectrumPosition:'front'});await wait(()=>js('step(2);museRain.snapshot().media.cover'));await js('step(18)');await shot('before-window');
  }
  await open(pkg);const untouched=await shot('empty');
  if(prior)assert.equal(untouched,prior,'No media must leave the previous wallpaper pixel-identical');
  await open(pkg,{exhibitDemo:1});await wait(()=>js('step(2);museRain.snapshot().media.cover'));await js('step(18)');
  assert.notEqual(await shot('shop-display'),untouched);assert.equal(rpt.shots['shop-display'].media.line,'把最后一盏灯，留给晚归的人');
  await open(pkg,{exhibitDemo:1,time:9.25,spectrumPosition:'front'});await wait(()=>js('step(2);museRain.snapshot().media.cover&&museRain.snapshot().media.face==="ShopPress"'));await js('step(22)');
  await shot('window');const label=rpt.shots.window.media;
  assert.equal(label.text,'慢转的街灯');assert.equal(label.line,'雨停在唱针落下的地方');assert(label.titleSize>=label.lyricSize*1.4);
  assert(label.plaque&&label.fog&&label.face==='ShopPress');
  await open(pkg,{exhibitDemo:1,time:1.25,spectrumPosition:'front'});await wait(()=>js('step(2);museRain.snapshot().media.cover&&museRain.snapshot().media.face==="ShopPress"'));await js('step(20)');await shot('window-early');
  await monitor(620,980);await js('window.dispatchEvent(new Event("resize"));step(17)');await shot('portrait');
  await monitor(1960,680);await js('window.dispatchEvent(new Event("resize"));step(17)');await shot('ultrawide');
  for(const k of ['shop-display','portrait','ultrawide']){
    const s=rpt.shots[k],f=s.frame;for(const r of Object.values(s.media.rects)){assert(r[0]>=f[0]&&r[1]>=f[1]&&r[0]+r[2]<=f[0]+f[2]+.0001&&r[1]+r[3]<=f[1]+f[3]+.0001,k);}
  }
  await monitor(960,540);await open(pkg,{flat:1,exhibitDemo:1});await wait(()=>js('step(2);museRain.snapshot().media.cover'));await js('step(15)');
  await shot('fallback');assert.equal(rpt.shots.fallback.renderer,'Canvas2D-fallback');
  await monitor(1440,810);await open(pkg,{fixture:1,exhibitDemo:1});
  assert.equal(await js("window.rainShopDemo===undefined&&!museRain.snapshot().media.copy&&window.ready.type==='ready'"),true,'Real Bridge must never start the demo');
  await js("new Promise((r,j)=>{const s=document.createElement('script');s.src='exhibit-preview.js';s.onload=r;s.onerror=j;document.head.append(s);})");
  await js("window.track=rainShopDemo();deliver(track);deliver({type:'mediaPosition',position:1,duration:180,rate:1,playing:false});step()");
  await wait(()=>js('step();museRain.snapshot().media.cover'));await js('step(18)');
  const state=()=>js('museRain.snapshot().media');
  const first=await state();assert.equal(first.line,'把最后一盏灯，留给晚归的人');
  await js('step(35)');assert.equal((await state()).uploads,first.uploads,'Unchanged page must not re-upload cover or ink');
  await js("deliver({type:'mediaPosition',position:5.9,duration:180,playing:true,rate:2});step(5)");
  assert.equal((await state()).line,'雨停在唱针落下的地方');
  const second=await state();assert.equal(second.text,first.text);assert.equal(second.letterings,first.letterings,'Lyrics must not repaint the title');
  assert(second.inscriptions>first.inscriptions);assert.equal(second.jackets,first.jackets);assert.equal(second.titleSize,first.titleSize);
  await js("deliver({...track,lyrics:'[offset:150]\\n[00:00.00]开场\\n[00:02.00][00:04.00]回声\\n[00:06.00]\\n[00:08.00]终曲'});deliver({type:'mediaPosition',position:2.05,playing:false});step(14)");
  assert.equal((await state()).line,'开场');
  await js("deliver({type:'mediaPosition',position:4.3,playing:false});step(13)");assert.equal((await state()).line,'回声');
  await js("deliver({type:'mediaPosition',position:7,playing:false});step(14)");assert.equal((await state()).text, '慢转的街灯');
  await js("deliver(track);deliver({type:'mediaPosition',position:1,playing:false});deliver({type:'settings',values:{showLyrics:false}});step(15)");
  await shot('sleeve-and-title');assert.equal((await state()).line,'');assert((await state()).cover);
  await js("deliver({type:'settings',values:{showLyrics:true,showNowPlaying:false}});step(15)");
  assert((await state()).line&&!(await state()).cover&&!(await state()).plaque&&(await state()).lyricSize>15);
  await js("deliver({type:'settings',values:{showLyrics:false}});step(15)");assert(!(await state()).copy&&!(await state()).cover);
  await js("deliver({type:'settings',values:{showNowPlaying:true,showLyrics:true}});deliver({...track,title:'另一张唱片',cover:'',lyrics:''});step(15)");
  assert.equal((await state()).text,'另一张唱片');assert(!(await state()).cover&&!(await state()).line);
  await js("deliver({...track,title:'甲'});deliver({...track,title:'乙',cover:'data:image/png;base64,eA==',lyrics:''});step(3)");await sleep(120);await js('step(3)');
  assert(!(await state()).cover&&!(await state()).line);
  await js("deliver({...track,cover:'https://example.invalid/no-cover.png',lyrics:''});step()");assert(!(await state()).cover);
  await js("deliver({...track,title:'沿着雨夜唱片店的路走到街灯熄灭'.repeat(4)+' (Live)',cover:''});deliver({type:'mediaPosition',position:7,playing:false});step(25)");
  const long=await state();assert(long.titleSize===34&&long.lyricSize===22&&long.fog&&long.plaque&&long.titleLines.length===1&&long.titleLines[0].endsWith('…'));rpt.longTitle={titleSize:long.titleSize,lyricSize:long.lyricSize};
  await js("deliver(track);deliver({type:'mediaPosition',position:7,playing:false});deliver({type:'settings',values:{showNowPlaying:true,showLyrics:true,frost:1,rainAmount:0,grain:0,sceneMotion:false}});step(3)");
  await wait(()=>js('step();museRain.snapshot().media.cover&&museRain.snapshot().media.face==="ShopPress"'));await js('step(23)');
  await shot('wet-trace');await js("deliver({type:'settings',values:{showLyrics:false}});step(3)");await shot('wet-pane');
  await js("deliver({type:'settings',values:{frost:0}});step(3)");await shot('dry-pane');
  await js("deliver({type:'settings',values:{showLyrics:true}});step(25)");await shot('dry-trace');
  await js("deliver({type:'media',title:'',album:'',artist:'',cover:'',lyrics:''});step(15)");
  assert(!(await state()).copy&&!(await state()).cover);
  rpt.footprint=await checkDew({js,open,pkg,original:fs.existsSync(path.join(original,'index.html'))?original:null});
  rpt.sleeve=await checkSleeve({js,open,monitor,wait,pkg,original:fs.existsSync(path.join(original,'index.html'))?original:null,review,sample:process.env.RAIN_SLEEVE_SAMPLE});
  assert.deepEqual(rpt.errors,[]);assert.deepEqual(rpt.network,[]);rpt.ok=true;
  console.log('PASS no fog backplate at full, default or zero moisture; two-line transition changes only ink strokes in WebGL2 and Canvas 2D');
  console.log('PASS actual WebGL2 / Canvas 2D exhibit, untouched empty scene, crop anchors, Bridge cue/seek/rate/pause, missing/late covers, independent switches, no wallpaper network');
}catch(e){rpt.failure=String(e.stack);console.error(e.stack);process.exitCode=1;}
finally{fs.writeFileSync(path.join(ev,'media-frames.json'),JSON.stringify(rpt,null,2));if(send)try{await Promise.race([send('Browser.close'),sleep(300)]);}catch{}ws?.close();if(proc.exitCode===null)proc.kill();}
