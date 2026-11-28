import fs from 'node:fs';
import path from 'node:path';
import {spawn} from 'node:child_process';
import {fileURLToPath,pathToFileURL} from 'node:url';
import assert from 'node:assert/strict';
import {createHash} from 'node:crypto';
const root=path.resolve(path.dirname(fileURLToPath(import.meta.url)),'..');
const out=process.env.RAIN_OPTICS_OUTPUT||path.join(root,'build/rain-glass-verification/condensation-depth-1.5.2');
const label=process.env.RAIN_OPTICS_LABEL||'after';
const profile=fs.mkdtempSync(path.join(out,'edge-frost-'));
const child=spawn('C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe',[
  '--headless=new','--no-first-run','--no-default-browser-check','--remote-debugging-port=0',
  `--user-data-dir=${profile}`,'--window-size=1200,675','about:blank'
],{windowsHide:true,stdio:['ignore','ignore','pipe']});
let socket,stderr='';
child.stderr.on('data',data=>stderr+=data);
const sleep=ms=>new Promise(resolve=>setTimeout(resolve,ms));
async function wait(test){for(let i=0;i<150;i++){const value=await test();if(value)return value;await sleep(100);}throw new Error('Timeout '+stderr.slice(-300));}
const report={ok:false,input:'deterministic Bridge; fixed camera; isolated depth and condensation probes',desktopCapture:false};
report.version=JSON.parse(fs.readFileSync(path.join(root,'wallpapers/rain-glass/wallpaper.json'))).version;
report.sourceHashes=Object.fromEntries(['audio.js','showroom.js','wallpaper.js','shaders.js','wallpaper.json','scene-settings.js'].map(name=>[name,createHash('sha256').update(fs.readFileSync(path.join(root,'wallpapers/rain-glass',name))).digest('hex')]));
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
  await evaluate(`
    window.__send({type:'settings',values:{sceneMotion:false,musicReactive:false,rainAmount:0,frost:0,showSpectrum:false,depthStrength:0}});
    window.__pixels=()=>{const c=document.querySelector('canvas'),gl=c.getContext('webgl2'),raw=new Uint8Array(c.width*c.height*4),pixels=new Uint8Array(raw.length);gl.bindFramebuffer(gl.FRAMEBUFFER,null);gl.readPixels(0,0,c.width,c.height,gl.RGBA,gl.UNSIGNED_BYTE,raw);for(let y=0;y<c.height;y++)pixels.set(raw.subarray((c.height-1-y)*c.width*4,(c.height-y)*c.width*4),y*c.width*4);return pixels;};
    window.__delta=(a,b,region=[0,0,1,1])=>{let sum=0,n=0;for(let y=Math.ceil(region[1]*675);y<region[3]*675;y++)for(let x=Math.ceil(region[0]*1200);x<region[2]*1200;x++){const i=(y*1200+x)*4;for(let c=0;c<3;c++){sum+=Math.abs(a[i+c]-b[i+c]);n++;}}return sum/n;};
  `);
  for(const [name,values] of [['depth-zero',{depthStrength:0}],['depth-full',{depthStrength:1.5}],['condensation',{depthStrength:0,frost:.64}]]){
    await evaluate(`window.__send({type:'settings',values:${JSON.stringify(values)}});window.__advance();window[${JSON.stringify(name)}]=window.__pixels();`);
    const snapshot=await evaluate('window.museRain.snapshot()');
    assert.equal(snapshot.renderer,'WebGL2');assert.deepEqual(snapshot.errors,[]);
    const shot=await send('Page.captureScreenshot',{format:'png',captureBeyondViewport:false});
    fs.writeFileSync(path.join(out,`${label}-${name}.png`),Buffer.from(shot.data,'base64'));
  }
  report.depth=await evaluate(`({farDelta:window.__delta(window['depth-zero'],window['depth-full'],[.02,.12,.43,.78]),focusedWindowDelta:window.__delta(window['depth-zero'],window['depth-full'],[.55,.27,.83,.62])})`);
  await evaluate(`
    window.__jump=()=>{window.__clock+=100;const queue=[...window.__queue.values()];window.__queue.clear();queue.forEach(callback=>callback(window.__clock));};
    window.__send({type:'settings',values:{frost:0,depthStrength:0,sceneMotion:false}});window.__advance();window.__paused=window.__pixels();
    for(let i=0;i<60;i++)window.__jump();window.__pausedAfter=window.__pixels();
    window.__send({type:'settings',values:{sceneMotion:true}});window.__advance();window.__moving=window.__pixels();
  `);
  const motionStart=await send('Page.captureScreenshot',{format:'png',captureBeyondViewport:false});
  fs.writeFileSync(path.join(out,`${label}-motion-start.png`),Buffer.from(motionStart.data,'base64'));
  await evaluate('for(let i=0;i<60;i++)window.__jump();window.__movingAfter=window.__pixels()');
  const motionEnd=await send('Page.captureScreenshot',{format:'png',captureBeyondViewport:false});
  fs.writeFileSync(path.join(out,`${label}-motion-end.png`),Buffer.from(motionEnd.data,'base64'));
  report.motion=await evaluate(`({pausedDelta:window.__delta(window.__paused,window.__pausedAfter),streetDelta:window.__delta(window.__moving,window.__movingAfter,[.02,.42,.43,.96]),windowDelta:window.__delta(window.__moving,window.__movingAfter,[.55,.27,.83,.62])})`);
  await evaluate(`window.__send({type:'settings',values:{sceneMotion:false}});window.__advance()`);
  await evaluate(`
    window.__cityFactory=window.createRainCity;
    window.__drawInstanced=document.querySelector('canvas').getContext('webgl2').drawArraysInstanced;
    window.createRainCity=()=>{const canvas=document.createElement('canvas');canvas.width=1200;canvas.height=675;const context=canvas.getContext('2d');context.fillStyle='#202830';context.fillRect(0,0,1200,675);return canvas;};
    document.querySelector('canvas').getContext('webgl2').drawArraysInstanced=()=>{};
    window.__send({type:'settings',values:{cityLights:1.25,depthStrength:0,frost:0,rainAmount:0,vignette:0,grain:0,spectrumPosition:'back'}});window.__advance();window.__flatClear=window.__pixels();
    window.__send({type:'settings',values:{frost:.64}});window.__advance();window.__flatFog=window.__pixels();
  `);
  report.flatCondensation=await evaluate(`(()=>{let sum=0,square=0,n=0;for(let y=70;y<540;y++)for(let x=660;x<1080;x++){const i=(y*1200+x)*4;const d=(window.__flatFog[i]-window.__flatClear[i]+window.__flatFog[i+1]-window.__flatClear[i+1]+window.__flatFog[i+2]-window.__flatClear[i+2])/3;sum+=d;square+=d*d;n++;}const mean=sum/n;return{mean,stddev:Math.sqrt(Math.max(0,square/n-mean*mean))};})()`);
  await evaluate('for(let i=0;i<45;i++)window.__advance()');
  report.flatCondensation.stationaryDelta=await evaluate('window.__delta(window.__flatFog,window.__pixels())');
  report.flatCondensation.stationaryNoise=await evaluate('(()=>{const p=window.__pixels();let maximum=0,changed=0;for(let i=0;i<p.length;i++)if(i%4!==3){const d=Math.abs(p[i]-window.__flatFog[i]);maximum=Math.max(maximum,d);changed+=d>0;}return{maxChannelDelta:maximum,changedFraction:changed/(1200*675*3)};})()');
  report.hasCondensation=await evaluate('window.rainGlassShaders.glass.includes("float fogCoverage")');
  if(report.hasCondensation){
    report.rainClearing=await evaluate(`(()=>{
      const canvas=document.createElement('canvas');canvas.width=512;canvas.height=288;const gl=canvas.getContext('webgl2');
      const compile=(type,source)=>{const shader=gl.createShader(type);gl.shaderSource(shader,source);gl.compileShader(shader);if(!gl.getShaderParameter(shader,gl.COMPILE_STATUS))throw new Error(gl.getShaderInfoLog(shader));return shader;};
      const fragment=window.rainGlassShaders.glass.replace('vec2 d=clamp(drop.xy','fragColor=vec4(vec3(fogCoverage*microFilm),1.0);return;\\nvec2 d=clamp(drop.xy');
      const program=gl.createProgram();gl.attachShader(program,compile(gl.VERTEX_SHADER,window.rainGlassShaders.vertex));gl.attachShader(program,compile(gl.FRAGMENT_SHADER,fragment));gl.linkProgram(program);if(!gl.getProgramParameter(program,gl.LINK_STATUS))throw new Error(gl.getProgramInfoLog(program));
      gl.useProgram(program);gl.bindVertexArray(gl.createVertexArray());gl.viewport(0,0,512,288);gl.disable(gl.DITHER);
      gl.uniform2f(gl.getUniformLocation(program,'uResolution'),512,288);gl.uniform1f(gl.getUniformLocation(program,'uTime'),2.7);gl.uniform1f(gl.getUniformLocation(program,'uFrost'),.64);gl.uniform1f(gl.getUniformLocation(program,'uRefraction'),.75);gl.uniform1f(gl.getUniformLocation(program,'uAttachedOnly'),0);
      const shot=density=>{gl.uniform1f(gl.getUniformLocation(program,'uDensity'),density);gl.drawArrays(gl.TRIANGLES,0,3);const pixels=new Uint8Array(512*288*4);gl.readPixels(0,0,512,288,gl.RGBA,gl.UNSIGNED_BYTE,pixels);return pixels;};
      const dry=shot(0),wet=shot(.8);gl.uniform1f(gl.getUniformLocation(program,'uTime'),12.7);const later=shot(0);let changed=0,removed=0,stationaryMaskDelta=0;for(let i=0;i<dry.length;i+=4){const d=dry[i]-wet[i];changed+=d>5;removed+=Math.max(0,d);stationaryMaskDelta=Math.max(stationaryMaskDelta,Math.abs(dry[i]-later[i]));}return{clearedFraction:changed/(512*288),meanRemoved:removed/(512*288),stationaryMaskDelta};
    })()`);
  }
  await evaluate(`window.createRainCity=window.__cityFactory;document.querySelector('canvas').getContext('webgl2').drawArraysInstanced=window.__drawInstanced;
    window.__send({type:'settings',values:{cityLights:1.2,sceneMotion:true,musicReactive:false,showSpectrum:true,spectrumPosition:'front',rainAmount:.58,vignette:.38,grain:.3,depthStrength:.85,frost:.64}});
    window.__send({type:'audio',streamId:'preview',bands:RainGlassAudio.synthetic(4.7).bands,beatPulse:0,onsetPulse:0});window.__advance();`);
  for(const [name,values] of [['default-preview',{}],['current-preview',{depthStrength:0,frost:1}]]){
    await evaluate(`window.__send({type:'settings',values:${JSON.stringify(values)}});window.__advance()`);
    const shot=await send('Page.captureScreenshot',{format:'png',captureBeyondViewport:false});
    fs.writeFileSync(path.join(out,`${label}-${name}.png`),Buffer.from(shot.data,'base64'));
  }
  console.log(JSON.stringify({depth:report.depth,motion:report.motion,flatCondensation:report.flatCondensation,rainClearing:report.rainClearing,hasCondensation:report.hasCondensation},null,2));
  assert(report.depth.farDelta>.5,'Depth must visibly affect the actual far-street background, not only faint emission patches');
  assert(report.depth.farDelta>report.depth.focusedWindowDelta*3,'Depth must keep the focused window separate from the far street');
  assert(report.motion.streetDelta>.08,'Dynamic lights must visibly move in the far street, not only breathe at nearly imperceptible strength');
  assert(report.motion.streetDelta>report.motion.windowDelta*3,'Dynamic lights must not animate the entire photograph');
  assert.equal(report.motion.pausedDelta,0,'Disabling dynamic lights must freeze their phase');
  assert(report.flatCondensation.stddev>.5,'Surface condensation must have thickness variation even over a flat background, not merely blur the photograph');
  assert(report.flatCondensation.stationaryNoise.maxChannelDelta<=1&&report.flatCondensation.stationaryNoise.changedFraction<1e-5,'Final stationary composite may differ only by isolated 1-LSB quantization, not visible drift');
  assert.equal(report.rainClearing?.stationaryMaskDelta,0,'Actual condensation coverage and microtexture must not move with time');
  assert(report.hasCondensation&&report.rainClearing.clearedFraction>.001,'Rain tracks must clear the actual condensation coverage');
  report.ok=true;
  console.log('PASS actual far-field depth, focused window preservation, attached condensation thickness and rain-cleared tracks');
}catch(error){report.failure=String(error.stack);console.error(error.stack);process.exitCode=1;}
finally{fs.writeFileSync(path.join(out,`${label}-optics-report.json`),JSON.stringify(report,null,2));socket?.close();child.kill();}
