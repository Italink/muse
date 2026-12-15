(() => {
  'use strict';

  function bounds(aspect) {
    const frame = window.rainShowroom.frame(aspect);
    const {mist, sleeve} = window.rainShopMedia.layout(frame);
    const left = Math.max(.506, frame[0] + .065 * frame[2]);
    const right = Math.min(.844, sleeve[0] + .005 * frame[2]);
    const top = Math.max(.364, mist[1] + mist[3] + .005);
    return [left, top, Math.max(.01, right-left), .632-top];
  }

  const shader = `
float grooveSquare(float x) { return x*x; }

// A small off-axis crop of the record, with the spindle well below the sill.
vec3 grooveLight(vec3 background, vec2 imageUV) {
  vec2 p = (imageUV-uCurtainRect.xy)/uCurtainRect.zw;
  float dx = 2.*p.x - 1.;
  float sag = 2.03 - p.y;
  float r = length(vec2(.418*(dx-.24),sag));
  float y = r - 1.275;
  float x = .5 + (p.x-.5)*1.08 + (.012-.014*dx)*y;
  float cut = 69.*y + 6.*y*y;
  float footprint = fwidth(cut);
  if (min(p.x,p.y)<0. || max(p.x,p.y)>1.) return background;

  float softness = .58*uCurtainSoftness+.42*uRearPane;
  float offset = (.90+softness*1.68)/256.;
  vec4 bands = texture(uBands,vec2(x,.5));
  vec4 nearPair = .5*(texture(uBands,vec2(x-offset,.5))+
                      texture(uBands,vec2(x+offset,.5)));
  float width = mix(bands.r,bands.a,.17+.35*softness);
  float level = mix(width,nearPair.r,.12+.30*softness);
  float tail = mix(bands.g,nearPair.g,.56);
  if (max(max(level,tail),bands.a)<.001) return background;

  // The acoustic axis crosses the grain. Distance along a groove selects a
  // frequency; energy controls the exposed radial width of the lacquer.
  float edge = smoothstep(0.,.045,min(p.x,1.-p.x));
  edge *= smoothstep(-.018,.002,min(x,1.-x));
  edge *= smoothstep(0.,.065,p.y)*smoothstep(0.,.095,1.-p.y);
  float flash = bands.b*smoothstep(.015,.30,level);
  float reach = .89*level*(1.+.57*grooveSquare(1.-level))*(1.+.08*flash);
  float t = max(0.,y)/(.016+reach);
  float roll = .16+.19*softness;
  float exposed = (1.-smoothstep(.79-roll,1.+.36*roll,t))*
                  smoothstep(-.033-.12*reach,.028,y)*smoothstep(.006,.068,level);

  // V cuts return the shop lintel on one face and cool street fill on the
  // other. Integrate unresolved grooves instead of aliasing at reduced DPR.
  float pitch = cut + .088*sin(2.53*cut)+.027*sin(4.73*cut+.12*dx);
  float phase = 6.2831853*pitch;
  float contrast = exp(-1.6*footprint*footprint)*(1.-.57*softness);
  float facet = .5+.5*cos(phase);
  float ridges = mix(.19,pow(facet,6.),contrast);
  float land = mix(.32,grooveSquare(.5-.5*cos(phase+.82)),contrast);
  float radialPhase = cut + .035*sin(56.*dx);
  float track = .55+.23*cos(1.13*radialPhase+.39*dx)+.21*cos(2.84*cut);
  float gap = 1.-.94*exp(-grooveSquare((fract((cut+5.)/11.72)-.5)*11.));
  float grain = mix(.36,track*gap,1.-.44*softness);

  // The photographed lintel is the key. The reflection lobe moves across
  // the curved cut as its incidence changes, rather than along a timer.
  vec3 lintel = texture(uCity,vec2(clamp(imageUV.x-.038*y,.5,.92),.171)).rgb;
  vec3 key = mix(vec3(1.,.72,.418),lintel,.31);
  vec3 fill = vec3(.22,.279,.36);
  float incidence = dx-.34*y+.042;
  float broad = exp(-grooveSquare(incidence*4.1));
  float polish = exp(-grooveSquare((incidence+.056)*18.));
  float second = exp(-grooveSquare((incidence-.56)*10.));
  float tilt = .52+.23*broad+.83*polish+.29*second;
  float strength = (.18+.85*sqrt(level))*(1.+.21*flash);
  float grazing = .44+.56*exp(-grooveSquare((t-.61)*1.93));
  vec3 cutLight = key*(.037+1.96*ridges)*tilt*grazing +
                  fill*land*(.19+.76*t)*(.49+.74*broad);
  vec3 reflected = cutLight*(strength*exposed*grain);
  // A shallow, polished land reflects a second, grazing source even where
  // individual cuts fall into shadow. It carries no temporal envelope.
  float landAngle = dx+.15*y-.33*(bands.r-bands.a);
  float fresnel = .12+.88*exp(-grooveSquare((landAngle-.13)*10.));
  float sheen = exp(-grooveSquare((t-.704)*3.24));
  reflected += mix(fill,key,.35)*exposed*strength*sheen*
               (.084+.24*fresnel)*(.51+.49*track);

  // A narrow highlight catches the bevel of the newly exposed grooves.
  // It breaks at the groove gaps, so no drawn line traces the skyline.
  float lift = max(0., bands.r - nearPair.r);
  float crest = exp(-grooveSquare((t-.825)/(.122+.065*softness)));
  float glint = crest * smoothstep(.038,.31,level) * (.23+.52*flash+1.18*lift);
  reflected += vec3(.93,.80,.60) * glint * (.26+1.67*ridges) * grain;

  // A weak return on the opposing wall is the only layer with memory.
  float foot = max(tail,.001);
  float bounce = exp(-grooveSquare((y+.062)/(.035+.146*foot)));
  float contact = exp(-grooveSquare(y/(.026+.146*bands.a)));
  reflected += key*(.17*contact*bands.a+.134*bounce*tail*tail*uReflectionGain)*
               (.17+land)*grain;
  float shade = smoothstep(.012,.23,bands.a)*(1.-smoothstep(.06,.27,abs(y)));
  return background*(1.-.43*edge*shade) +
         reflected*(edge*uBrightness*uCurtainBrightness*(1.-.18*uRearPane));
}
`;

  let tile, pixels;
  const sample = (values,x) => {
    const k = Math.max(0,Math.min(values.length-1,x*values.length-.5));
    const i = Math.floor(k);
    return values[i]+((values[i+1] ?? values[i])-values[i])*(k-i);
  };
  function draw(ctx,w,h,settings,audio) {
    const levels = audio.lightHeights, tails = audio.afterglow;
    if (!levels.some(v=>v>.001) && !tails.some(v=>v>.001)) return;
    const [fx,fy,fw,fh] = window.rainShowroom.frame(w/h);
    const [x,y,width,height] = bounds(w/h);
    const W=512, H=192;
    if (!tile) {
      tile=document.createElement('canvas');
      tile.width=W; tile.height=H;
      pixels=tile.getContext('2d').createImageData(W,H);
    }
    const light=settings.spectrumBrightness*settings.sceneBrightness;
    for(let j=0;j<H;j++){
      const v=(j+.5)/H, sag=1.75-v;
      for(let i=0;i<W;i++){
        const u=(i+.5)/W, dx=2*u-1;
        const r=Math.sqrt(.174724*(dx-.24)**2+(sag+.28)**2);
        const a=r-1.275, s=.5+(u-.5)*1.08+(.012-.014*dx)*a;
        const level=sample(levels,s), tail=sample(tails,s);
        const span=.89*level*(1+.57*(1-level)**2);
        const t=Math.max(0,a)/(.016+span);
        const mask=Math.max(0,Math.min(1,(1-t)*3,(a+.033+.12*span)/.061,level*16));
        const cut=69*a+6*a*a;
        const facet=.5+.5*Math.cos(6.2831853*(cut+.088*Math.sin(2.53*cut)));
        const ridge=(.26+.74*facet*facet)*(.84+.16*Math.cos(1.13*cut));
        const tilt=.61+.34*Math.exp(-16*(dx-.34*a+.042)**2)+.43*Math.exp(-225*(dx-.34*a+.098)**2);
        const body=mask*(.37+.89*Math.sqrt(level))*tilt;
        const returnLight=.17*tail*tail*settings.cityReflection*Math.exp(-(((a+.062)/(.035+.146*tail))**2));
        const edge=Math.max(0,Math.min(1,22*u,22*(1-u),14*v,10*(1-v),(s+.018)*50,(1.018-s)*50));
        const k=4*(j*W+i);
        pixels.data[k]=206+47*facet;
        pixels.data[k+1]=203+35*facet;
        pixels.data[k+2]=201+8*facet;
        pixels.data[k+3]=255*light*edge*ridge*(body+returnLight);
      }
    }
    tile.getContext('2d').putImageData(pixels,0,0);
    ctx.save();
    ctx.globalCompositeOperation='screen';
    ctx.filter='blur('+(settings.curtainSoftness+(settings.spectrumPosition==='back'?1.15:0))+'px)';
    ctx.drawImage(tile,(x-fx)*w/fw,(y-fy)*h/fh,width*w/fw,height*h/fh);
    ctx.restore();
  }
  window.rainGroove=Object.freeze({shader,draw,bounds});
})();
