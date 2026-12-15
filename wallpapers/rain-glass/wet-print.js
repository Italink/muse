(() => {
  'use strict';

  function bounds(aspect) {
    const frame=window.rainShowroom.frame(aspect);
    const [x,,w]=frame;
    const {mist,sleeve}=window.rainShopMedia.layout(frame);
    const left=Math.max(.505,x+.058*w);
    const right=sleeve[0]+Math.min(.009,w*.012);
    const top=Math.max(.354,mist[1]+mist[3]-.009);
    return [left,top,right-left,.605-top];
  }

  // Different diffusion lengths on the same frequency axis. Keep R exact for the legacy rods.
  const sum=new Float64Array(257);
  // Lift quiet detail before quantization. The curve stays monotone through
  // strong accents and has no bias at silence.
  const expose=v=>v*(1+1.27*(1-v)*(1-v));
  function pack(bytes,audio,wet) {
    const values=audio.lightHeights;
    for(let i=0;i<values.length;i++){
      const value=wet?expose(values[i]):values[i];
      bytes[4*i]=Math.round(value*255);
      sum[i+1]=sum[i]+value*value;
    }
    if(!wet)return;
    const rms=(i,r)=>{
      const a=Math.max(0,i-r), b=Math.min(i+r+1,values.length);
      return Math.sqrt((sum[b]-sum[a])/(b-a));
    };
    for(let i=0;i<values.length;i++){
      bytes[4*i+1]=Math.round(255*(.58*rms(i,1)+.42*rms(i,4)));
      bytes[4*i+2]=Math.round(255*(.48*rms(i,6)+.52*rms(i,16)));
      bytes[4*i+3]=Math.round(255*expose(audio.afterglow[i]));
    }
  }

  const shader=`
uniform float uWetPrint;
uniform float uWetTime;
uniform float uWetPulse;
uniform float uMistTime;

float filmSeed(vec2 p){
  vec3 f=fract(p.xyx*vec3(.1031,.1030,.0973));
  f+=dot(f,f.yzx+33.33);
  return fract((f.x+f.y)*f.z);
}
float filmNoise(vec2 p){
  vec2 i=floor(p),f=fract(p);
  f=f*f*(3.-2.*f);
  return mix(mix(filmSeed(i),filmSeed(i+vec2(1,0)),f.x),
             mix(filmSeed(i+vec2(0,1)),filmSeed(i+vec2(1)),f.x),f.y);
}

// Trace the vapor back through two offset updrafts. Orthogonal shears
// roll each parcel around its neighbours without translating the pane.
float wetVapor(vec2 q,float time){
  vec2 p=vec2(2.36*q.x,q.y-.172*time);
  vec2 current=vec2(
    filmNoise(p*vec2(3.8,3.2)+vec2(.14,.19)*time),
    filmNoise(p*vec2(4.7,2.8)-vec2(.11,.16)*time+8.7))-.5;
  float spread=.44+.56*smoothstep(.02,.54,q.y);
  vec2 flow=p+vec2(.18,.22)*current*spread;
  float turn=sin(flow.x*16.7+.68*time);
  flow.x+=.047*spread*sin(flow.y*24.3+turn-.61*time);
  flow.y+=.045*spread*sin(flow.x*27.1+.73*time);
  float roll=filmNoise(flow*vec2(11.,8.));
  vec2 fold=flow+vec2(.053,-.069)*(roll-.5);
  float curl=filmNoise(fold*vec2(25.,16.)+vec2(-.21,.25)*time);
  float veil=filmNoise(fold*vec2(49.,27.)+vec2(curl*.63,-time*.43));
  return .48*roll+.35*curl+.17*veil;
}

vec3 wetPrint(vec3 background,vec2 imageUV) {
  vec2 q=(imageUV-uCurtainRect.xy)/uCurtainRect.zw;
  q.y=1.-q.y;
  if(q.x<-.04||q.x>1.04||q.y<-.205||q.y>1.)return background;
  float aperture=smoothstep(-.035,.052,min(q.x,1.-q.x));
  aperture*=smoothstep(-.205,-.15,q.y)*(1.-smoothstep(.81,1.,q.y));
  float rear=uRearPane;
  float diffusion=.13+.60*uCurtainSoftness+.27*rear;

  // Downward streaks shear the transmitted scene, not the position of the spectrum.
  vec2 p=vec2(q.x,q.y+.026*uWetTime);
  float wave=filmNoise(p*vec2(18.,6.));
  float wash=filmNoise(p*vec2(65.,11.)+wave*1.7);
  float micro=filmNoise(p*vec2(203.,42.)+vec2(wash,2.*wave));
  float print=filmNoise(p*vec2(378.,211.));
  float wetness=.57*wash+.26*micro+.17*print;
  float spread=.002+.006*diffusion;
  float ripple=filmNoise(p*vec2(21.,152.)+vec2(micro,wave));
  float refraction=(wash-.5)*.008+(wave-.5)*.014+(micro-.5)*.004;
  float x=q.x+refraction+(ripple-.5)*max(0.,-q.y)*.56;
  vec4 f=texture(uBands,vec2(x,.5));
  vec4 left=texture(uBands,vec2(x-spread,.5));
  vec4 right=texture(uBands,vec2(x+spread,.5));
  vec4 b=mix(f,.5*(left+right),.16+.44*diffusion);
  if(rear>.5){
    vec4 halo=texture(uBands,vec2(x-.014,.5))+texture(uBands,vec2(x+.014,.5));
    b=mix(b,halo*.5,.28);
    b.rg=mix(b.rg,b.gb,.55);
  }
  if(max(max(b.r,b.g),max(b.b,b.a))<.001)return background;

  // The focused exposure, the scattered light, and the trailing reflection decay independently.
  float broad=b.b;
  float local=mix(b.r,b.g,.22+.51*diffusion);
  float a=clamp(local+.29*max(0.,b.a-local),0.,1.);
  float rise=1.+.16*uWetPulse*smoothstep(.13,.6,local);
  float h=pow(a,.80)*1.12*rise;
  float ground=q.y+.018*(wave-.5)+.015*(ripple-.5);
  float y=max(0.,ground);
  float drift=1.+(wetness-.5)*(.44-.23*rear);
  float fogWidth=.026+.09*diffusion+.055*rear;
  float column=1.-smoothstep(.46*h-fogWidth,h+fogWidth,y/drift);
  float pool=exp(-y/(.044+.41*broad));
  float plume=1.-smoothstep(.12*broad-.08,1.18*broad+.12,y/(.76+.50*wave));
  // Keep spectral height and the fine rain refraction independent of the
  // vapor. Local sound changes optical thickness, not the noise phase.
  float vapor=wetVapor(q,uMistTime);
  float weight=smoothstep(-.012,.087,ground)*(.80+.20*smoothstep(.02,.36,broad));
  float density=smoothstep(.24,.76,vapor);
  float veil=mix(1.,.24+1.52*density,weight);
  float exposure=column*pow(a,.75);
  float transmission=mix(.51,1.51,smoothstep(.18,.81,wetness));
  float groove=filmNoise(vec2(x*329.+micro*.47,ground*9.+.17*uWetTime));
  float wrinkle=pow(.14+.86*groove,3.)*(.42+1.16*print);
  float intensity=exposure*mix((.40+.66*wrinkle+.74*pool)*transmission,.65+.33*wave+.39*pool,rear*.88)*veil;
  float mist=plume*broad*(.08+.16*wetness)*veil+broad*pool*.21;
  float catchLight=pow(smoothstep(.66,.97,print)*micro,3.)*exposure;

  // Borrow the photographed lintel's amber and bring out the blue night in half tones.
  vec3 rail=texture(uCity,vec2(imageUV.x,.171+.007*(wash-.5))).rgb;
  vec3 copper=vec3(.88,.22,.044)*(.67+.63*rail.r);
  vec3 champagne=vec3(1.,.63,.255)+.26*rail;
  vec3 sky=vec3(.104,.226,.314);
  float cool=smoothstep(.12,.59,y+.14*(wash-.5)+.10*abs(q.x-.5));
  float rim=pow(1.-abs(mix(wetness,vapor,.72*weight)-.46),9.)*y*column;
  vec3 color=copper*mist*.42+sky*(plume*.49*veil+pool*.23)*broad;
  color+=mix(mix(copper,champagne,smoothstep(.04,.79,intensity)),sky*2.2,cool)*intensity*.57;
  color+=vec3(.52,.74,.89)*rim*a*.45;
  color+=mix(champagne,vec3(.65,.84,1.),cool)*catchLight*(1.24+1.7*uWetPulse)*(1.-rear*.84);

  float beam=smoothstep(-.016,.059,ground);
  float shelf=exp(-abs(ground)*41.);
  float echo=exp(-abs(ground)*11.)*mix(.11+2.8*ripple*ripple,.9,rear*.64);
  vec3 reflected=champagne*(shelf*(.1*broad+.28*a)+echo*(.33*b.a+.068*broad));
  reflected+=copper*broad*(.035+.10*wetness);
  color=color*beam+reflected*uReflectionGain*(1.-beam);
  return background+color*(uCurtainBrightness*uBrightness*aperture);
}
`;

  let tile,image,film,vaporSeeds;
  const field=new Uint8Array(256*4);
  const ease=t=>t*t*(3-2*t);
  const smooth=t=>ease(Math.max(0,Math.min(1,t)));
  function noise(x,y){
    const i=Math.floor(x), j=Math.floor(y), fx=ease(x-i), fy=ease(y-j);
    const a=(j&127)*128, b=((j+1)&127)*128, x0=i&127, x1=(i+1)&127;
    const lo=vaporSeeds[a+x0]*(1-fx)+vaporSeeds[a+x1]*fx;
    const hi=vaporSeeds[b+x0]*(1-fx)+vaporSeeds[b+x1]*fx;
    return lo+(hi-lo)*fy;
  }
  // Same advection and density curve as wetVapor, with a cached lattice.
  function vaporAt(u,v,time){
    const px=2.36*u, py=v-.172*time;
    const spread=.44+.56*smooth((v-.02)/.52);
    let x=px+.18*spread*(noise(px*3.8+.14*time,py*3.2+.19*time)-.5);
    let y=py+.22*spread*(noise(px*4.7-.11*time+8.7,py*2.8-.16*time+8.7)-.5);
    x+=.047*spread*Math.sin(y*24.3+Math.sin(x*16.7+.68*time)-.61*time);
    y+=.045*spread*Math.sin(x*27.1+.73*time);
    const roll=noise(11*x,8*y);
    x+=.053*(roll-.5);
    y-=.069*(roll-.5);
    const curl=noise(x*25-.21*time,y*16+.25*time);
    const veil=noise(x*49+curl*.63,y*27-.43*time);
    return smooth((.48*roll+.35*curl+.17*veil-.24)/.52);
  }
  function draw(ctx,w,h,settings,audio) {
    if(!audio.afterglow.some(a=>a>=.001))return;
    const [x,y,fw,fh]=window.rainShowroom.frame(w/h);
    const [left,top,width,height]=bounds(w/h);
    const W=256,H=112;
    if(!tile){
      tile=document.createElement('canvas');
      tile.width=W;tile.height=H;
      image=tile.getContext('2d').createImageData(W,H);
      film=new Float32Array(W*H);
      let seed=186;
      const grit=()=>((seed=(Math.imul(seed,1664525)+1013904223)>>>0)/4294967296)-.5;
      for(let i=0;i<W;i++){
        let groove=grit();
        for(let j=0;j<H;j++){
          groove=.925*groove+.30*grit();
          film[j*W+i]=groove+.76*grit();
        }
      }
      vaporSeeds=Float32Array.from({length:128*128},()=>grit()+.5);
    }
    const light=settings.spectrumBrightness*settings.sceneBrightness;
    const rear=settings.spectrumPosition==='back';
    pack(field,audio,true);
    for(let i=0;i<W;i++){
      const a=(field[4*i]+field[4*i+1])/510,b=field[4*i+2]/255;
      const reach=Math.pow(a,.8)*(1+.16*audio.pulse);
      const soft=Math.pow(b,.8);
      const mask=Math.min(1,i/14,(W-1-i)/14);
      const force=.80+.20*smooth((b-.02)/.34);
      for(let j=0;j<H;j++){
        const q=1-j/93, k=(j*W+i)*4;
        const grain=film[j*W+i];
        const noise=.97+.39*grain;
        const body=Math.max(0,Math.min(1,(reach*noise-q+.036)/(.07+.46*reach)));
        const scatter=Math.max(0,1-q/(soft+.12));
        const reflection=field[4*i+3]/255*Math.exp(Math.min(q,0)*9)*(.64+.34*Math.sin(j*5+i*.08));
        let l=q>0?body*Math.sqrt(a)*noise*(1+.58*grain)+.49*scatter*b:settings.cityReflection*reflection;
        if(q>0&&l>.001){
          const density=vaporAt((i+.5)/W,q,audio.mistTime??0);
          l*=1+1.52*(density-.5)*smooth((q+.012)/.099)*force;
        }
        const cool=Math.min(1,Math.max(0,(q-.14)*2.2));
        image.data[k]=250-119*cool;
        image.data[k+1]=146+41*cool+l*47;
        image.data[k+2]=88+152*cool+l*54;
        image.data[k+3]=255*l*mask*light;
      }
    }
    tile.getContext('2d').putImageData(image,0,0);
    ctx.save();
    ctx.globalCompositeOperation='screen';
    ctx.filter='blur('+(height/fh*h*(.001+.006*settings.curtainSoftness+(rear?.019:0)))+'px)';
    ctx.drawImage(tile,(left-x)/fw*w,(top-y)/fh*h,width/fw*w,height/fh*h*H/93);
    ctx.restore();
  }
  window.rainWetPrint=Object.freeze({pack,bounds,draw,shader});
})();
