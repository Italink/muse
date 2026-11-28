import fs from 'node:fs';
import path from 'node:path';
import {spawn} from 'node:child_process';
import {fileURLToPath,pathToFileURL} from 'node:url';
import assert from 'node:assert/strict';
import {createHash} from 'node:crypto';
const root=path.resolve(path.dirname(fileURLToPath(import.meta.url)),'..');
const out=process.env.RAIN_ROAD_OUTPUT||path.join(root,'build/rain-glass-verification/road-lighting-1.5.3');
const label=process.env.RAIN_ROAD_LABEL||'after';
const profile=fs.mkdtempSync(path.join(out,'edge-frost-'));
const child=spawn('C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe',[
  '--headless=new','--no-first-run','--no-default-browser-check','--remote-debugging-port=0',
  `--user-data-dir=${profile}`,'--window-size=1200,675','about:blank'
],{windowsHide:true,stdio:['ignore','ignore','pipe']});
let socket,stderr='';
child.stderr.on('data',data=>stderr+=data);
const sleep=ms=>new Promise(resolve=>setTimeout(resolve,ms));
async function wait(test){for(let i=0;i<150;i++){const value=await test();if(value)return value;await sleep(100);}throw new Error('Timeout '+stderr.slice(-300));}
const report={ok:false,input:'actual scene emission Shader, 48-second motion coverage, calibrated receiver/occlusion fixture',desktopCapture:false};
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
  const fixture=JSON.parse(fs.readFileSync(path.join(root,'tests/fixtures/rain-glass-road.json'),'utf8'));
  const pointInside=(x,y)=>{let inside=false;for(let i=0,j=fixture.receiver.length-1;i<fixture.receiver.length;j=i++){const a=fixture.receiver[i],b=fixture.receiver[j];if((a[1]>y)!==(b[1]>y)&&x<(b[0]-a[0])*(y-a[1])/(b[1]-a[1])+a[0])inside=!inside;}return inside;};
  for(const landmark of fixture.landmarks)assert.equal(pointInside(...landmark.point),landmark.ground,landmark.name);
  const overlay=await evaluate(`(()=>{const f=${JSON.stringify(fixture)},canvas=document.createElement('canvas');canvas.width=1200;canvas.height=675;const x=canvas.getContext('2d');x.drawImage(window.rainCityPhoto,0,0,1200,675);x.beginPath();f.receiver.forEach((p,i)=>i?x.lineTo(p[0]*1200,p[1]*675):x.moveTo(p[0]*1200,p[1]*675));x.closePath();x.fillStyle='rgba(40,210,180,.12)';x.fill();x.strokeStyle='#35d8b0';x.lineWidth=2;x.stroke();x.font='13px sans-serif';for(const p of f.landmarks){x.fillStyle=p.ground?'#35d8b0':'#ff876b';x.beginPath();x.arc(p.point[0]*1200,p.point[1]*675,4,0,Math.PI*2);x.fill();x.fillText(p.name,p.point[0]*1200+8,p.point[1]*675-5);}x.fillStyle='#ffe190';x.fillText('2D ground receiver / excluded tree, door and facade',22,28);return canvas.toDataURL('image/png').split(',')[1];})()`);
  fs.writeFileSync(path.join(out,'receiver-calibration.png'),Buffer.from(overlay,'base64'));
  const capture=await evaluate(`(()=>{
    const canvas=document.createElement('canvas');canvas.width=512;canvas.height=288;const gl=canvas.getContext('webgl2');
    const modern=window.rainGlassShaders.scene.includes('streetReflections');
    const call=modern?'streetReflections(uPhotoFrame.xy+photographUV*uPhotoFrame.zw,pow(photograph,vec3(2.2))*.85)':'streetTraffic(uPhotoFrame.xy+photographUV*uPhotoFrame.zw)';
    const source=window.rainGlassShaders.scene.replace('fragColor = vec4(color,1.0);','fragColor=vec4('+call+'*16.0,1.0);');
    const compile=(type,text)=>{const s=gl.createShader(type);gl.shaderSource(s,text);gl.compileShader(s);if(!gl.getShaderParameter(s,gl.COMPILE_STATUS))throw new Error(gl.getShaderInfoLog(s));return s;};
    const program=gl.createProgram();gl.attachShader(program,compile(gl.VERTEX_SHADER,window.rainGlassShaders.vertex));gl.attachShader(program,compile(gl.FRAGMENT_SHADER,source));gl.linkProgram(program);if(!gl.getProgramParameter(program,gl.LINK_STATUS))throw new Error(gl.getProgramInfoLog(program));gl.useProgram(program);gl.bindVertexArray(gl.createVertexArray());gl.viewport(0,0,512,288);gl.disable(gl.DITHER);
    const texture=gl.createTexture();gl.activeTexture(gl.TEXTURE0);gl.bindTexture(gl.TEXTURE_2D,texture);gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_MIN_FILTER,gl.LINEAR);gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_MAG_FILTER,gl.LINEAR);gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_WRAP_S,gl.CLAMP_TO_EDGE);gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_WRAP_T,gl.CLAMP_TO_EDGE);gl.texImage2D(gl.TEXTURE_2D,0,gl.RGBA,gl.RGBA,gl.UNSIGNED_BYTE,window.rainCityPhoto);gl.uniform1i(gl.getUniformLocation(program,'uCity'),0);gl.uniform4f(gl.getUniformLocation(program,'uPhotoFrame'),0,0,1,1);gl.uniform1f(gl.getUniformLocation(program,'uBrightness'),1);
    const maximum=new Uint8Array(512*288*4);let frames=[];
    for(let frame=0;frame<32;frame++){gl.uniform1f(gl.getUniformLocation(program,'uSceneTime'),frame*1.5);gl.drawArrays(gl.TRIANGLES,0,3);const p=new Uint8Array(maximum.length);gl.readPixels(0,0,512,288,gl.RGBA,gl.UNSIGNED_BYTE,p);for(let i=0;i<p.length;i++)maximum[i]=Math.max(maximum[i],p[i]);if(frame===5||frame===9)frames.push(Array.from(p));}
    return {modern,maximum:Array.from(maximum),frames};
  })()`);
  let outside=0,total=0,treeMaximum=0,windowMaximum=0;
  for(let y=0;y<288;y++)for(let x=0;x<512;x++){
    const px=(x+.5)/512,py=1-(y+.5)/288,i=(y*512+x)*4;
    const energy=capture.maximum[i]+capture.maximum[i+1]+capture.maximum[i+2];
    total+=energy;if(!pointInside(px,py))outside+=energy;
    if(px<.052&&py>.65&&py<.93)treeMaximum=Math.max(treeMaximum,capture.maximum[i],capture.maximum[i+1],capture.maximum[i+2]);
    if(px>.42&&py<.85)windowMaximum=Math.max(windowMaximum,capture.maximum[i],capture.maximum[i+1],capture.maximum[i+2]);
  }
  let movement=0;for(let i=0;i<capture.frames[0].length;i++)if(i%4!==3)movement+=Math.abs(capture.frames[0][i]-capture.frames[1][i]);
  report.alignment={modernReceiver: capture.modern,outsideEnergyFraction:total?outside/total:0,treeMaximum,windowMaximum,movementByteSum:movement};
  if(capture.modern){
    const calibration=await evaluate('({receiver:window.rainSceneLighting.receiver,vanishingPoint:window.rainSceneLighting.vanishingPoint})');
    assert.deepEqual(calibration.receiver,fixture.receiver);assert.deepEqual(calibration.vanishingPoint,fixture.vanishingPoint);
  }
  report.fixture=fixture;
  console.log(JSON.stringify(report.alignment,null,2));
  assert(report.alignment.outsideEnergyFraction<.002,'Moving illumination must stay on the calibrated wet ground receiver');
  assert.equal(treeMaximum,0,'Moving illumination must not run through the tree trunk');
  assert.equal(windowMaximum,0,'Road reflections must not paint the shop facade');
  assert(capture.modern&&movement>1000,'Keep actual moving surface illumination instead of only deleting the bad vehicle layer');
  report.ok=true;console.log('PASS actual GPU motion coverage, calibrated receiver, tree/facade occlusion and moving wet-stone reflections');
}catch(error){report.failure=String(error.stack);console.error(error.stack);process.exitCode=1;}
finally{fs.writeFileSync(path.join(out,`${label}-road-report.json`),JSON.stringify(report,null,2));socket?.close();child.kill();}
