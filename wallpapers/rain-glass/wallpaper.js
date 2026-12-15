(() => {
  'use strict';
  let canvas = document.querySelector('#scene');
  const bridge = window.muse ?? window.chrome?.webview;
  const preview = !bridge;
  const query = new URLSearchParams(location.search);
  const settings = {...window.museWallpaperDefaults};
  const audio = new RainGlassAudio(settings);
  const exhibit = window.rainShopMedia.create();
  const bytes = new Uint8Array(audio.heights.length*4);
  const opticalWeights = new Float32Array(9);
  const stats = {mode: preview ? 'synthetic-preview' : 'host-audio', renderer: 'WebGL2', frames: 0, fps: 0, cpuMs: 0, contextLosses: 0, errors: []};
  const clamp = (v, a, b) => Math.max(a, Math.min(b, v));
  const frozenTime = query.has('time') && Number.isFinite(Number(query.get('time'))) ? Number(query.get('time')) : null;
  let gl, programs, cityTexture, photoTexture, bandTexture, environmentTexture, targets = [], vao, cityCanvas, bokeh;
  let filmTexture = null, exhibitGL = null;
  let last = null, rainTime = 17.4, sceneTime = 7.2, mistTime = 0, running = true, resizeDirty = true, cityDirty = true;
  let frameHandle = 0, sampledAt = null, sampledFrames = 0, previewLastTime = null;
  let offlineQueue = Promise.resolve();
  let fallbackContext = null, environmentDirty = true;
  function error(message) {
    stats.errors.push(String(message));
    console.error('[Rain Glass]', message);
  }
  function updateSettings(values) {
    const previousSignature = JSON.stringify(settings);
    const previousMirror = settings.spectrumMirror;
    const previousStyle = settings.spectrumStyle;
    const previousLights = settings.cityLights;
    for (const item of window.museWallpaperSchema) {
      const value = values[item.key];
      if (item.type === 'number' && Number.isFinite(value)) settings[item.key] = clamp(value, item.min, item.max);
      else if (item.type === 'boolean' && typeof value === 'boolean') settings[item.key] = value;
      else if (item.type === 'select' && item.options.some(option => option.value === value)) settings[item.key] = value;
    }
    if (previousMirror !== settings.spectrumMirror || previousStyle !== settings.spectrumStyle || !settings.showSpectrum) audio.resetSpectrum();
    if (previousLights !== settings.cityLights) cityDirty = true;
    if (JSON.stringify(settings) !== previousSignature) audio.invalidate();
    resizeDirty = true;
  }
  function makeProgram(fragment, vertex = window.rainGlassShaders.vertex) {
    const program = gl.createProgram();
    for (const [type, source] of [[gl.VERTEX_SHADER, vertex], [gl.FRAGMENT_SHADER, fragment]]) {
      const shader = gl.createShader(type);
      gl.shaderSource(shader, source); gl.compileShader(shader);
      if (!gl.getShaderParameter(shader, gl.COMPILE_STATUS)) throw new Error(gl.getShaderInfoLog(shader));
      gl.attachShader(program, shader); gl.deleteShader(shader);
    }
    gl.linkProgram(program);
    if (!gl.getProgramParameter(program, gl.LINK_STATUS)) throw new Error(gl.getProgramInfoLog(program));
    return {program, locations: new Map()};
  }
  function uniform(program, key, ...values) {
    if (!program.locations.has(key)) program.locations.set(key, gl.getUniformLocation(program.program, key));
    const location = program.locations.get(key);
    gl['uniform' + values.length + 'f'](location, ...values);
  }
  function bindTexture(program, key, texture, unit) {
    gl.activeTexture(gl.TEXTURE0 + unit); gl.bindTexture(gl.TEXTURE_2D, texture);
    if (!program.locations.has(key)) program.locations.set(key, gl.getUniformLocation(program.program, key));
    gl.uniform1i(program.locations.get(key), unit);
  }
  function texture() {
    const value = gl.createTexture(); gl.bindTexture(gl.TEXTURE_2D, value);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.LINEAR);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.LINEAR);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
    return value;
  }
  function initializeGL() {
    gl = canvas.getContext('webgl2', {alpha: false, antialias: false, depth: false, stencil: false, powerPreference: 'high-performance', preserveDrawingBuffer: query.has('capture')});
    if (!gl) throw new Error('WebGL2 unavailable; using Canvas 2D fallback');
    gl.disable(gl.DITHER);
    programs = Object.fromEntries(['scene','depth','defocus','glass'].map(key => [key, makeProgram(window.rainGlassShaders[key])]));
    stats.hdr = !!gl.getExtension('EXT_color_buffer_float');
    vao = gl.createVertexArray(); gl.bindVertexArray(vao);
    bokeh={...makeProgram(window.rainBokeh.fragment,window.rainBokeh.vertex),vao:gl.createVertexArray(),buffer:gl.createBuffer()};
    gl.bindVertexArray(bokeh.vao);gl.bindBuffer(gl.ARRAY_BUFFER,bokeh.buffer);
    const lights=window.rainBokeh.createData();bokeh.count=lights.length/12;
    stats.lightModel='photographic-emission-patches';stats.lightCount=bokeh.count;
    gl.bufferData(gl.ARRAY_BUFFER,lights,gl.STATIC_DRAW);
    for(let i=0;i<3;i++){gl.enableVertexAttribArray(i);gl.vertexAttribPointer(i,4,gl.FLOAT,false,48,i*16);gl.vertexAttribDivisor(i,1);}
    gl.bindVertexArray(vao);
    cityTexture = texture(); photoTexture = texture(); bandTexture = texture();
    gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA8, audio.heights.length, 1, 0, gl.RGBA, gl.UNSIGNED_BYTE, bytes);
    filmTexture=window.rainH3Street.attach(gl);
    exhibitGL=exhibit.gpu(gl,makeProgram,uniform,bindTexture,texture);
    environmentTexture = texture();
    updateEnvironment();
    targets = [];
    resizeDirty = cityDirty = true;
  }
  function resize() {
    const device = Math.min(devicePixelRatio || 1, 2) * settings.renderScale;
    const limit = Math.min(1, Math.sqrt(8294400 / Math.max(1, innerWidth * innerHeight * device * device)));
    const width = Math.max(2, Math.round(innerWidth * device * limit));
    const height = Math.max(2, Math.round(innerHeight * device * limit));
    if (canvas.width === width && canvas.height === height && (fallbackContext || targets.length === 6)) {resizeDirty = false; return;}
    canvas.width = width; canvas.height = height;
    if (gl && !fallbackContext) {
      for (const target of targets) {gl.deleteFramebuffer(target.framebuffer); gl.deleteTexture(target.texture);}
      targets = [];
      const scale = Math.min(1, 1920 / width, 1080 / height);
      const w = Math.max(2, Math.round(width * scale)), h = Math.max(2, Math.round(height * scale));
      for (let i = 0; i < 6; i++) {
        const reduced=i===3||i===4;
        const tw=Math.max(2,Math.round(w*(reduced?.5:1))),th=Math.max(2,Math.round(h*(reduced?.5:1)));
        const tex = texture();
        gl.texImage2D(gl.TEXTURE_2D, 0, stats.hdr ? gl.RGBA16F : gl.RGBA8, tw, th, 0, gl.RGBA, stats.hdr ? gl.HALF_FLOAT : gl.UNSIGNED_BYTE, null);
        const framebuffer = gl.createFramebuffer(); gl.bindFramebuffer(gl.FRAMEBUFFER, framebuffer);
        gl.framebufferTexture2D(gl.FRAMEBUFFER, gl.COLOR_ATTACHMENT0, gl.TEXTURE_2D, tex, 0);
        if (gl.checkFramebufferStatus(gl.FRAMEBUFFER) !== gl.FRAMEBUFFER_COMPLETE) throw new Error('Incomplete scene framebuffer');
        targets.push({texture: tex, framebuffer, width: tw, height: th});
      }
    }
    cityDirty = true; resizeDirty = false;
  }
  function updateCity() {
    cityCanvas = window.createRainCity(canvas.width / canvas.height, settings);
    stats.background = window.rainCityPhoto.complete && window.rainCityPhoto.naturalWidth ? 'local-photographic-asset' : 'procedural-loading-fallback';
    if (gl && !fallbackContext) {
      gl.bindTexture(gl.TEXTURE_2D, cityTexture);
      gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA, gl.RGBA, gl.UNSIGNED_BYTE, cityCanvas);
      gl.bindTexture(gl.TEXTURE_2D,photoTexture);
      gl.texImage2D(gl.TEXTURE_2D,0,gl.RGBA,gl.RGBA,gl.UNSIGNED_BYTE,window.rainCityPhoto.naturalWidth?window.rainCityPhoto:cityCanvas);
    }
    cityDirty = false;
  }
  function updateEnvironment() {
    gl.bindTexture(gl.TEXTURE_2D,environmentTexture);
    gl.texImage2D(gl.TEXTURE_2D,0,gl.RGBA,gl.RGBA,gl.UNSIGNED_BYTE,window.createRainEnvironment());
    gl.generateMipmap(gl.TEXTURE_2D);
    gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_MIN_FILTER,gl.LINEAR_MIPMAP_LINEAR);
    stats.environment = window.rainEnvironmentPhoto.complete && window.rainEnvironmentPhoto.naturalWidth ? 'local-photographic-asset' : 'procedural-loading-fallback';
    environmentDirty = false;
  }
  function draw(program, target) {
    gl.bindFramebuffer(gl.FRAMEBUFFER, target ? target.framebuffer : null);
    gl.viewport(0, 0, target ? target.width : canvas.width, target ? target.height : canvas.height);
    gl.useProgram(program.program);
  }
  function defocus(source,horizontal,vertical,sigma){
    const program=programs.defocus;
    let total=0;
    for(let i=0;i<opticalWeights.length;i++){
      opticalWeights[i]=Math.exp(-i*i/(2*Math.max(.2,sigma)**2));
      total+=opticalWeights[i]*(i?2:1);
    }
    for(let i=0;i<opticalWeights.length;i++)opticalWeights[i]/=total;
    draw(program,horizontal);bindTexture(program,'uImage',source.texture,0);
    if(!program.locations.has('uWeights'))program.locations.set('uWeights',gl.getUniformLocation(program.program,'uWeights[0]'));
    gl.uniform1fv(program.locations.get('uWeights'),opticalWeights);
    uniform(program,'uStep',1/horizontal.width,0);gl.drawArrays(gl.TRIANGLES,0,3);
    draw(program,vertical);bindTexture(program,'uImage',horizontal.texture,0);
    uniform(program,'uStep',0,1/horizontal.height);gl.drawArrays(gl.TRIANGLES,0,3);
  }
  function renderGL(now,photoFrame) {
    gl.bindVertexArray(vao);
    const {scene,depth,glass}=programs;
    draw(scene, targets[0]);
    const liveFilm=filmTexture.refresh();
    const photoSource=liveFilm?filmTexture.tex:cityTexture;
    if(liveFilm)stats.background='static-plate-with-street-patch';
    uniform(scene,'uFullFilm',liveFilm?1:0);
    uniform(scene,'uFilmExposure',settings.cityLights/1.2);
    bindTexture(scene, 'uCity', photoSource, 0); bindTexture(scene, 'uBands', bandTexture, 1);
    const wet=settings.spectrumStyle==='wet-print';
    const groove=settings.spectrumStyle==='groove';
    const aspect=canvas.width/canvas.height;
    if(groove)audio.packGroove(bytes);
    else if(wet)window.rainWetPrint.pack(bytes,audio,true);
    else window.rainShowroom.packCurtain(bytes,audio,aspect,exhibit.posterBottom());
    gl.texSubImage2D(gl.TEXTURE_2D, 0, 0, 0, audio.heights.length, 1, gl.RGBA, gl.UNSIGNED_BYTE, bytes);
    uniform(scene,'uWetPrint',wet?1:0);
    uniform(scene,'uGroove',groove?1:0);
    uniform(scene,'uWetTime',frozenTime===null?rainTime:frozenTime*settings.rainSpeed);
    uniform(scene,'uWetPulse',audio.pulse);
    uniform(scene,'uMistTime',audio.mistTime);
    uniform(scene,'uRearPane',settings.spectrumPosition==='back'?1:0);
    uniform(scene, 'uBrightness', settings.sceneBrightness);
    uniform(scene,'uCurtainBrightness',settings.showSpectrum?settings.spectrumBrightness:0);
    uniform(scene,'uReflectionGain',settings.cityReflection);
    uniform(scene,'uPhotoFrame',...photoFrame);
    uniform(scene,'uCurtainCount',Math.round(settings.curtainCount));
    uniform(scene,'uCurtainSoftness',settings.curtainSoftness);
    const bounds=groove?window.rainGroove.bounds:wet?window.rainWetPrint.bounds:window.rainShowroom.curtainBounds;
    uniform(scene,'uCurtainRect',...bounds(aspect));
    uniform(scene,'uSceneTime',frozenTime!==null&&settings.sceneMotion?frozenTime:sceneTime);
    gl.drawArrays(gl.TRIANGLES, 0, 3);
    gl.useProgram(bokeh.program);gl.bindVertexArray(bokeh.vao);
    uniform(bokeh,'uResolution',targets[0].width,targets[0].height);
    uniform(bokeh,'uTime',frozenTime!==null&&settings.sceneMotion?frozenTime:sceneTime);
    uniform(bokeh,'uDepth',settings.depthStrength);
    uniform(bokeh,'uBrightness',settings.sceneBrightness*settings.cityLights/1.2);
    uniform(bokeh,'uPhotoFrame',...photoFrame);
    bindTexture(bokeh,'uPhotograph',liveFilm?filmTexture.tex:photoTexture,0);
    gl.enable(gl.BLEND);gl.blendFunc(gl.ONE,gl.ONE);
    gl.drawArraysInstanced(gl.TRIANGLES,0,6,bokeh.count);
    gl.disable(gl.BLEND);gl.bindVertexArray(vao);
    let focused=targets[0];
    if(settings.depthStrength>0){
      const dofSigma=(.7+settings.depthStrength*1.7)*targets[3].height/540;
      defocus(targets[0],targets[3],targets[4],dofSigma);
      draw(depth,targets[5]);bindTexture(depth,'uScene',targets[0].texture,0);bindTexture(depth,'uDefocused',targets[4].texture,1);
      uniform(depth,'uPhotoFrame',...photoFrame);uniform(depth,'uDepth',settings.depthStrength);
      gl.drawArrays(gl.TRIANGLES,0,3);focused=targets[5];
    }
    const fogSigma=(1+settings.frost*2.5)*targets[0].height/1080;
    const spare=focused===targets[0]?targets[5]:targets[0];
    const region=exhibitGL.scatterPrint(focused,spare,now,photoFrame,settings.sceneBrightness);
    defocus(focused,targets[1],targets[2],fogSigma);
    if(region)exhibitGL.transfer(spare,focused,region);
    if(exhibit.inkVisible()){
      gl.bindFramebuffer(gl.FRAMEBUFFER,focused.framebuffer);
      gl.viewport(0,0,focused.width,focused.height);
      exhibitGL.drawInk(photoFrame,settings.sceneBrightness);
      gl.bindFramebuffer(gl.FRAMEBUFFER,targets[2].framebuffer);
      gl.viewport(0,0,targets[2].width,targets[2].height);
      exhibitGL.drawInk(photoFrame,settings.sceneBrightness*.94,1.8);
    }
    draw(glass, null);
    bindTexture(glass, 'uScene', focused.texture, 0); bindTexture(glass, 'uSoft', targets[2].texture, 1);
    bindTexture(glass, 'uEnvironment', environmentTexture, 2);
    exhibitGL.bindMist(glass,now,photoFrame);
    exhibitGL.bindSleeve(glass,now,photoFrame,settings.sceneBrightness);
    const reaction = settings.musicReactive ? settings.reactivity : 0;
    uniform(glass, 'uResolution', canvas.width, canvas.height);
    uniform(glass, 'uTime', frozenTime === null ? rainTime : frozenTime * settings.rainSpeed);
    uniform(glass, 'uDensity', settings.rainAmount * (1 + audio.energy * reaction * .55));
    uniform(glass, 'uRefraction', settings.refraction * (1 + audio.pulse * reaction * .32));
    uniform(glass, 'uFrost', settings.frost);
    uniform(glass,'uAttachedOnly',preview&&query.get('dropTest')==='attached'?1:0);
    uniform(glass, 'uVignette', settings.vignette); uniform(glass, 'uGrain', settings.grain);
    gl.drawArrays(gl.TRIANGLES, 0, 3);
  }
  function fallback(reason) {
    error(reason);
    const next = canvas.cloneNode(false);
    canvas.replaceWith(next); canvas = next;
    fallbackContext = canvas.getContext('2d');
    gl = null; stats.renderer = 'Canvas2D-fallback';
    resizeDirty = cityDirty = true;
  }
  function renderFallback(now,photoFrame) {
    const ctx = fallbackContext, w = canvas.width, h = canvas.height;
    ctx.clearRect(0, 0, w, h);
    ctx.globalAlpha = settings.sceneBrightness;
    if(!window.rainH3Street.flat(ctx,w,h,photoFrame))ctx.drawImage(cityCanvas,0,0,w,h);
    else stats.background='static-plate-with-street-patch';
    ctx.globalAlpha=1;
    window.rainShowroom.drawFallback(ctx,w,h,settings,audio,exhibit.posterBottom());
    exhibit.flat(ctx,w,h,photoFrame,now,settings.sceneBrightness,settings.frost);
    ctx.strokeStyle = 'rgba(175,200,210,.16)'; ctx.lineWidth = Math.max(1, h / 900);
    const count = Math.round(settings.rainAmount * 55);
    for (let i = 0; i < count; i++) {
      const x = ((i * .61803398875) % 1) * w;
      const y = ((i * .371 + rainTime * (.018 + (i % 5) * .004)) % 1) * h;
      ctx.beginPath(); ctx.ellipse(x, y, h * .0018, h * .0035, 0, 0, Math.PI * 2); ctx.stroke();
    }
  }
  function whenImageReady(image) {
    if (!image || image.complete) return Promise.resolve();
    return new Promise(resolve => {
      const done = () => {
        image.removeEventListener('load', done);
        image.removeEventListener('error', done);
        resolve();
      };
      image.addEventListener('load', done, {once: true});
      image.addEventListener('error', done, {once: true});
    });
  }
  function whenPhotosReady() {
    return Promise.all([whenImageReady(window.rainCityPhoto), whenImageReady(window.rainEnvironmentPhoto)]);
  }
  function commitOfflineFrame() {
    if (document.hidden) return Promise.resolve();
    return new Promise(resolve => requestAnimationFrame(resolve));
  }
  function schedulePreview() {
    if (!preview || frameHandle || !running || document.hidden) return;
    frameHandle = requestAnimationFrame(previewTick);
  }
  function step(timestamp, delta, mode = 'realtime') {
    const offline = mode === 'offline';
    if (!running || (!offline && document.hidden)) return;
    const interval = 1 / Number(settings.frameRate);
    let elapsed = Math.max(0, Number(delta) || 0);
    if (!offline) {
      if (last !== null && timestamp - last < interval - (preview ? .0006 : .003)) {
        if (preview) schedulePreview();
        return;
      }
      if (last !== null) elapsed = Math.max(0, timestamp - last);
    }
    const dt = offline ? Math.max(0, elapsed) : Math.min(.1, elapsed);
    last = timestamp;
    if (preview) audio.receive(query.get('silent') === '1' ? {streamId: 'silent-preview', bands: []} : RainGlassAudio.synthetic(frozenTime ?? timestamp), timestamp);
    audio.step(timestamp, elapsed, mode);
    // Advect the vapor independently of rainfall. Audio changes speed, never phase.
    mistTime += dt * (1 + .38 * audio.lightPulse + .24 * audio.energy);
    audio.mistTime = frozenTime ?? mistTime;
    const reaction = settings.musicReactive ? settings.reactivity : 0;
    rainTime += dt * settings.rainSpeed * (1 + reaction * (audio.energy * .18 + audio.pulse * .35));
    sceneTime += dt*(settings.sceneMotion?settings.motionAmount:0);
    try {
      if (!offline) window.rainH3Street.clock(settings.sceneMotion, timestamp, frozenTime);
      if (resizeDirty) resize();
      if (cityDirty) updateCity();
      if (environmentDirty && gl && !fallbackContext) updateEnvironment();
      const photoFrame=window.rainShowroom.frame(canvas.width/canvas.height);
      exhibit.tick(timestamp,photoFrame,settings);
      if (fallbackContext) renderFallback(timestamp,photoFrame);
      else {
        renderGL(timestamp,photoFrame);
        if (offline && gl) gl.flush();
      }
    } catch (failure) {
      if (!fallbackContext) fallback(failure.message);
      else error(failure.message);
    }
    stats.frames++;
    if (sampledAt === null) {
      sampledAt = timestamp;
      sampledFrames = stats.frames;
    } else if (timestamp - sampledAt >= 1) {
      stats.fps = (stats.frames - sampledFrames) / (timestamp - sampledAt);
      sampledAt = timestamp; sampledFrames = stats.frames;
    }
    if (preview) schedulePreview();
  }
  function previewTick(ms) {
    frameHandle = 0;
    const timestamp = ms / 1000;
    const delta = previewLastTime === null ? 0 : Math.min(0.1, Math.max(0, timestamp - previewLastTime));
    previewLastTime = timestamp;
    step(timestamp, delta, 'realtime');
  }
  canvas.addEventListener('webglcontextlost', event => {
    event.preventDefault(); running = false; stats.contextLosses++;
    if (frameHandle) { cancelAnimationFrame(frameHandle); frameHandle = 0; }
  });
  canvas.addEventListener('webglcontextrestored', () => {
    try {initializeGL(); running = true; last = null; if (preview) schedulePreview();} catch (failure) {fallback(failure.message); running = true; if (preview) schedulePreview();}
  });
  window.addEventListener('resize', () => {resizeDirty = true;});
  window.addEventListener('rain-city-ready', () => {cityDirty = true;});
  window.addEventListener('rain-environment-ready', () => {environmentDirty = true;});
  document.addEventListener('visibilitychange', () => {
    if (!document.hidden && running) {
      last = null;
      previewLastTime = null;
      if (preview) schedulePreview();
    }
  });
  window.museRain = Object.freeze({
    snapshot: () => ({...stats, errors: [...stats.errors], width: canvas.width, height: canvas.height, rainTime,sceneTime,streetFilm:window.rainH3Street.state(),
      spectrumPosition:settings.spectrumPosition,energy: audio.energy, pulse: audio.pulse, peak: Math.max(...audio.heights),
      lightPeak:Math.max(...audio.lightHeights),lightPulse:audio.lightPulse,
      exhibit:'record-shop-'+settings.spectrumStyle,media:exhibit.state(),curtainCount:settings.curtainCount,
      photoFrame:window.rainShowroom.frame(canvas.width/canvas.height),active: audio.active, settings: {...settings}})
  });
  if (bridge) {
    bridge.addEventListener('message', ({data}) => {
      if (data?.version !== 1) return;
      if (data.type === 'settings' && data.values && typeof data.values === 'object') updateSettings(data.values);
      else if (data.type === 'audio') audio.receive(data, null);
      else if (data.type === 'media' || data.type === 'mediaPosition') exhibit.receive(data, null);
      else if (data.type === 'frame' && Number.isFinite(data.timestamp) && Number.isFinite(data.delta)) {
        if (data.mode === 'offline') {
          const frameIndex = data.frameIndex;
          const ts = data.timestamp;
          const dt = data.delta;
          offlineQueue = offlineQueue.then(async () => {
            await Promise.all([whenPhotosReady(), exhibit.whenReady(), window.rainH3Street.syncOffline(settings.sceneMotion, ts)]);
            step(ts, dt, 'offline');
            await commitOfflineFrame();
            if (Number.isInteger(frameIndex)) bridge.postMessage({type: 'frameDone', version: 1, frameIndex});
          });
        } else {
          step(data.timestamp, data.delta, 'realtime');
        }
      }
    });
    try {initializeGL();} catch (failure) {fallback(failure.message);}
    bridge.postMessage({type: 'ready', version: 1, capabilities: {frameClock: true}});
  } else {
    const values = {};
    for (const item of window.museWallpaperSchema) if (query.has(item.key)) {
      const text = query.get(item.key);
      values[item.key] = item.type === 'number' ? Number(text) : item.type === 'boolean' ? text === 'true' || text === '1' : text;
    }
    updateSettings(values);
    if(query.get('exhibitDemo')==='1'&&query.get('empty')!=='1'){
      const demo=document.createElement('script');demo.src='exhibit-preview.js';
      demo.onload=()=>{
        exhibit.receive(window.rainShopDemo(),null);
        exhibit.receive({type:'mediaPosition',version:1,position:frozenTime??3,duration:180,rate:1,playing:frozenTime===null},null);
      };document.head.append(demo);
    }
    if(query.get('previewControls')==='1'){
      const controls=document.createElement('form');
      controls.className='pane-preview';controls.setAttribute('aria-label','频谱位置');
      const item=window.museWallpaperSchema.find(s=>s.key==='spectrumPosition');
      for(const option of item.options){
        const label=document.createElement('label'),radio=document.createElement('input');
        radio.type='radio';radio.name=item.key;radio.value=option.value;radio.checked=settings[item.key]===option.value;
        radio.addEventListener('change',()=>updateSettings({[item.key]:radio.value}));
        label.append(radio,document.createTextNode(option.label));controls.append(label);
      }
      document.body.append(controls);
    }
    try {initializeGL();} catch (failure) {fallback(failure.message);}
    schedulePreview();
  }
})();
