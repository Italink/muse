(() => {
  'use strict';
  const bounds=Object.freeze([.53,.245,.315,.38]);
  function frame(aspect){
    const photograph=1672/941;
    const width=Math.min(1,aspect/photograph),height=Math.min(1,photograph/aspect);
    const weight=Math.max(0,Math.min(1,(.87-width)/.45));
    const center=.5+.18*weight;
    return [Math.max(0,Math.min(1-width,center-width/2)),(1-height)/2,width,height];
  }
  function curtainBounds(aspect){
    if(aspect>=0.85)return bounds;
    const f=frame(aspect);
    const margin=f[2]*0.085;
    const w=Math.max(0.08,f[2]-margin*2);
    const h=Math.max(0.20,Math.min(0.32,0.38*(aspect/0.82)));
    return [f[0]+margin,bounds[1]+bounds[3]-h,w,h];
  }
  // Keep the original response below the knee. Compress only high peaks
  // into the available air above the sill, without clipping adjacent bands.
  function headroom(b,posterBottom){
    return Math.min(1,Math.max(.1,(b[1]+b[3]-posterBottom-.018)/(.94*b[3])-.025));
  }
  function safeLevel(value,cap){
    const knee=cap*.64;
    if(cap>=1||value<=knee)return value;
    const over=value-knee;
    return knee+over/(1+over*(1/(cap-knee)-1/(1-knee)));
  }
  function packCurtain(bytes,audio,aspect,posterBottom){
    const cap=headroom(curtainBounds(aspect),posterBottom);
    for(let i=0;i<audio.lightHeights.length;i++){
      bytes[4*i]=Math.round(255*safeLevel(audio.lightHeights[i],cap));
    }
  }
  const champagne='#E7AF70';
  let rearCanvas;
  function paintLights(ctx,x,y,width,height,settings,audio,cap){
    const count=Math.round(settings.curtainCount);
    ctx.strokeStyle=champagne;ctx.lineWidth=Math.max(1.1,width/count*.095);
    ctx.shadowColor=champagne;ctx.shadowBlur=3+settings.curtainSoftness*4;
    ctx.globalAlpha=Math.min(1,settings.spectrumBrightness);
    const bands=audio.lightHeights.length;
    for(let i=0;i<count;i++){
      const index=Math.min(bands-1,Math.floor((i+.5)/count*bands));
      const value=safeLevel(audio.lightHeights[index],cap);
      if(value<.005)continue;
      const px=x+(i+.5)/count*width,length=Math.min(1,value)*.94*height;
      ctx.beginPath();ctx.moveTo(px,y+height*.97);ctx.lineTo(px,y+height*.97-length);ctx.stroke();
    }
  }
  function drawFallback(ctx,w,h,settings,audio,posterBottom=0){
    if(!settings.showSpectrum)return;
    if(settings.spectrumStyle==='groove')return window.rainGroove.draw(ctx,w,h,settings,audio);
    if(settings.spectrumStyle==='wet-print')return window.rainWetPrint.draw(ctx,w,h,settings,audio);
    const f=frame(w/h),b=curtainBounds(w/h),cap=headroom(b,posterBottom);
    const x=(b[0]-f[0])/f[2]*w,y=(b[1]-f[1])/f[3]*h;
    const width=b[2]/f[2]*w,height=b[3]/f[3]*h,count=Math.round(settings.curtainCount);
    ctx.save();ctx.strokeStyle='rgba(122,112,91,.2)';ctx.lineWidth=Math.max(1,w/1600);
    for(let i=0;i<count;i++){
      const px=x+(i+.5)/count*width;
      ctx.beginPath();ctx.moveTo(px,y);ctx.lineTo(px,y+height);ctx.stroke();
    }
    ctx.globalCompositeOperation='screen';
    if(settings.spectrumPosition==='front'){
      paintLights(ctx,x,y,width,height,settings,audio,cap);
    }else{
      const W=Math.max(1,Math.ceil(width)),H=Math.max(1,Math.ceil(height));
      rearCanvas??=document.createElement('canvas');
      if(rearCanvas.width!==W||rearCanvas.height!==H){rearCanvas.width=W;rearCanvas.height=H;}
      const lights=rearCanvas.getContext('2d');
      lights.clearRect(0,0,W,H);lights.save();paintLights(lights,0,0,width,height,settings,audio,cap);lights.restore();
      ctx.beginPath();ctx.rect(x,y,width,height);ctx.clip();
      const radius=Math.max(1.5,height*.022);
      ctx.globalAlpha=.78;ctx.filter='blur('+radius+'px)';ctx.drawImage(rearCanvas,x,y);
      ctx.globalAlpha=.18;ctx.filter='blur('+(radius*2.35)+'px)';ctx.drawImage(rearCanvas,x,y);
      ctx.globalAlpha=.05;ctx.filter='none';ctx.drawImage(rearCanvas,x,y);
    }
    ctx.restore();
  }

  const shader=`
${window.rainWetPrint.shader}
uniform float uGroove;
${window.rainGroove.shader}
int curtainBand(float col){
  int bands=textureSize(uBands,0).x;
  return min(bands-1,int(floor((col+.5)/uCurtainCount*float(bands))));
}
float paneLine(float y,float top,float width){
  return max(0.,smoothstep(-2.2*width,2.2*width,y-.025)
               -smoothstep(-2.2*width,2.2*width,y-top));
}
float screenedCurtain(vec2 q){
  float count=uCurtainCount;
  float at=q.x*count-.5;
  float mid=floor(at+.5);
  float sx=clamp(count*(.0085+.004*uCurtainSoftness),.68,2.75);
  float sy=.018+.012*uCurtainSoftness;
  float extent=sx*1.85;
  float sum=0.;
  for(int i=-13;i<=13;i++){
    float col=mid+float(i);
    if(col<0.||col>=count)continue;
    int band=curtainBand(col);
    float a=texelFetch(uBands,ivec2(band,0),0).r;
    if(a<.003)continue;
    float top=.02+.94*a;
    float delta=at-col;
    float narrow=exp(-.5*delta*delta/(sx*sx))*(.39894228/sx);
    float wide=exp(-.5*delta*delta/(extent*extent))*(.39894228/extent);
    sum+=smoothstep(.003,.018,a)*(.86*narrow*paneLine(q.y,top,sy)
                                +.14*wide*paneLine(q.y,top,sy*2.35));
  }
  return sum*(.415+.12*uCurtainSoftness);
}

vec3 showroom(vec3 background,vec2 imageUV){
  if(uCurtainBrightness<=0.)return background;
  if(uGroove>.5)return grooveLight(background,imageUV);
  if(uWetPrint>.5)return wetPrint(background,imageUV);
  vec2 q=(imageUV-uCurtainRect.xy)/uCurtainRect.zw;
  q.y=1.0-q.y;
  float margin=.05;
  float visible=smoothstep(-margin,0.0,q.x)*(1.0-smoothstep(1.0,1.0+margin,q.x));
  visible*=smoothstep(-margin,0.0,q.y)*(1.0-smoothstep(1.0,1.0+margin,q.y));
  if(visible<.0001)return background;
  float count=uCurtainCount;
  float column=clamp(floor(q.x*count),0.0,count-1.0);
  float dx=(q.x-(column+.5)/count)*count;
  int band=curtainBand(column);
  float amount=texelFetch(uBands,ivec2(band,0),0).r;
  float height=clamp(amount,0.0,1.0)*.94;
  float presence=smoothstep(.003,.018,amount);
  float px=max(fwidth(q.y),.0015);
  float softness=.007+uCurtainSoftness*.022;
  float body=smoothstep(.015,.035,q.y)*(1.0-smoothstep(height+.02-softness,height+.02+softness,q.y));
  float ends=smoothstep(.006,.02,q.y)*(1.0-smoothstep(.98,.994,q.y));
  float sleeve=exp(-pow(dx/.075,2.0))*ends;
  float edge=exp(-pow((abs(dx)-.068)/.016,2.0))*ends;
  float rail=max(exp(-pow((q.y-.006)/(px*1.5),2.0)),exp(-pow((q.y-.994)/(px*1.3),2.0)));
  float clips=exp(-pow(dx/.13,2.0))*max(exp(-pow((q.y-.018)/.01,2.0)),exp(-pow((q.y-.982)/.01,2.0)));
  background*=1.0-clamp(sleeve*.13+rail*.22,0.0,.35)*visible;
  background+=(vec3(.006,.0068,.0078)*edge+vec3(.0045,.0031,.0015)*(rail+clips))*visible;
  float base=(1.0-smoothstep(.505,.515,abs(q.x-.5)))*smoothstep(-.043,-.035,q.y)*(1.0-smoothstep(.018,.025,q.y));
  float brushed=.94+.06*sin(imageUV.x*6400.0);
  vec3 bronze=vec3(.012,.008,.004)*brushed;
  bronze+=vec3(.025,.017,.008)*exp(-pow((q.y-.017)/.004,2.0));
  background=mix(background,bronze,base*.92);
  float core=exp(-pow(dx/(.065+uCurtainSoftness*.025),2.0));
  float glow=exp(-pow(dx/(.25+uCurtainSoftness*.12),2.0));
  float halo=exp(-pow(dx/.62,2.0));
  float transmission=.94+.06*sin(q.y*83.0+column*2.3);
  vec3 champagne=pow(vec3(231.,175.,112.)/255.,vec3(2.2));
  vec3 emission=champagne*(core*2.2+glow*.20+halo*.025)*body*presence*transmission;
  emission*=uCurtainBrightness*uBrightness;
  vec3 spill=champagne*halo*presence*height*.009*uReflectionGain*uCurtainBrightness;
  spill+=champagne*glow*presence*base*.06*uReflectionGain*uCurtainBrightness;
  if(uRearPane>.5){
    float scatter=screenedCurtain(q);
    vec2 side=smoothstep(vec2(-.004,-.025),vec2(.006,.012),q)
             *(1.-smoothstep(vec2(.994,.99),vec2(1.004,1.012),q));
    emission=(emission*.065+champagne*vec3(1.,.97,.92)*scatter*uCurtainBrightness*uBrightness)*side.x*side.y;
    spill*=.74;
  }
  return background+(emission+spill)*visible;
}
`;
  window.rainShowroom=Object.freeze({bounds,curtainBounds,frame,drawFallback,packCurtain,shader});
})();
