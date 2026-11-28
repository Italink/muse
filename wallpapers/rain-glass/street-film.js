(() => {
  'use strict';
  const video=document.createElement('video');
  video.muted=true;video.defaultMuted=true;video.loop=true;video.preload='auto';video.playsInline=true;
  const bridge=window.muse??window.chrome?.webview;
  const query=new URLSearchParams(location.search);
  const review=!bridge&&query.get('h3Review')==='1';
  const source=window.rainH3Source;
  const {size:[W,H],rect:[X,Y,RW,RH],fps}=window.rainH3Layout;
  const plate=window.rainCityPhoto;
  let serial=0,uploads=0,baseUploads=0,attempting=false,lastTry=-1e5,failure='',pinned=null;
  let mediaTime=-1,lastCallback=-Infinity,flatFrame=null,flatStamp=null;
  const validPlate=()=>plate.complete&&plate.naturalWidth===W&&plate.naturalHeight===H;
  const validPatch=()=>video.readyState>=2&&!video.seeking&&video.videoWidth===RW&&video.videoHeight===RH;
  const increment=(now,meta)=>{
    mediaTime=meta.mediaTime;lastCallback=now;video.requestVideoFrameCallback(increment);
  };
  function stamp(){
    const t=!video.paused&&mediaTime>=0&&performance.now()-lastCallback<180?mediaTime:video.currentTime;
    return serial+':'+Math.floor(t*fps+.01);
  }
  if(video.requestVideoFrameCallback)video.requestVideoFrameCallback(increment);
  for(const evt of ['loadeddata','seeked'])video.addEventListener(evt,()=>serial++);
  video.addEventListener('error',()=>{failure='Media error '+String(video.error?.code??'unknown');});
  video.src=source;video.load();
  function stop(){if(!video.paused)video.pause();}
  document.addEventListener('visibilitychange',()=>{if(document.hidden)stop();});
  const wrap=(t,d)=>((t%d)+d)%d;
  function clock(active,time=null){
    if(review||time!==null||!active||document.hidden){
      stop();
      if(!review&&time!==null&&Number.isFinite(video.duration)&&video.duration>0){
        const target=wrap(time,video.duration);
        if(pinned!==target){pinned=target;video.currentTime=target;}
      }
      return;
    }
    pinned=null;
    if(video.paused&&!attempting&&!video.error&&performance.now()-lastTry>900){
      lastTry=performance.now();attempting=true;
      video.play().then(()=>{attempting=false;failure='';}).catch(e=>{attempting=false;failure=String(e?.message??e);});
    }
  }
  function attach(gl){
    const tex=gl.createTexture();let filled=false,last=null;
    gl.bindTexture(gl.TEXTURE_2D,tex);
    gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_MIN_FILTER,gl.LINEAR);
    gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_MAG_FILTER,gl.LINEAR);
    gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_WRAP_S,gl.CLAMP_TO_EDGE);
    gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_WRAP_T,gl.CLAMP_TO_EDGE);
    gl.texStorage2D(gl.TEXTURE_2D,1,gl.RGBA8,W,H);
    return {tex,refresh(){
      if(!validPlate())return false;
      if(!filled){
        gl.bindTexture(gl.TEXTURE_2D,tex);
        gl.texSubImage2D(gl.TEXTURE_2D,0,0,0,gl.RGBA,gl.UNSIGNED_BYTE,plate);
        filled=true;baseUploads++;
      }
      if(!validPatch())return true;
      const frame=stamp();
      if(frame!==last){
        gl.bindTexture(gl.TEXTURE_2D,tex);
        gl.texSubImage2D(gl.TEXTURE_2D,0,X,Y,gl.RGBA,gl.UNSIGNED_BYTE,video);
        last=frame;uploads++;
      }
      return true;
    }};
  }
  function flat(ctx,w,h,view){
    if(!validPlate())return false;
    if(!flatFrame){
      flatFrame=document.createElement('canvas');flatFrame.width=W;flatFrame.height=H;
      flatFrame.getContext('2d').drawImage(plate,0,0);
    }
    const frame=stamp();
    if(validPatch()&&frame!==flatStamp){
      flatFrame.getContext('2d').drawImage(video,X,Y);
      flatStamp=frame;
    }
    ctx.drawImage(flatFrame,view[0]*W,view[1]*H,view[2]*W,view[3]*H,0,0,w,h);
    return true;
  }
  async function reviewFrame(s){
    if(!review)throw Error('Only available in isolated preview');
    if(video.readyState<2||!Number.isFinite(video.duration))throw Error('Video not ready');
    stop();const t=Math.min(video.duration-.001,wrap(s,video.duration));
    if(!video.seeking&&Math.abs(video.currentTime-t)<.00005)return;
    await new Promise((yes,no)=>{
      const finish=()=>{cleanup();yes();},bad=()=>{cleanup();no(Error('Seek/decode error'));};
      const timer=setTimeout(bad,6000);
      function cleanup(){clearTimeout(timer);video.removeEventListener('seeked',finish);video.removeEventListener('error',bad);}
      video.addEventListener('seeked',finish);video.addEventListener('error',bad);video.currentTime=t;
    });
  }
  function state(){return {ready:validPlate()&&video.readyState>=2,full:[W,H],rect:[X,Y,RW,RH],baseUploads,patchPixelsUploaded:uploads*RW*RH,width:video.videoWidth,height:video.videoHeight,duration:Number.isFinite(video.duration)?video.duration:0,time:video.currentTime,paused:video.paused,uploads,error:failure};}
  window.rainH3Street=Object.freeze({attach,clock,flat,state,reviewFrame});
})();
