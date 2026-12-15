window.rainGlassShaders = {
  vertex: `#version 300 es
precision highp float;
out vec2 vUV;
void main() {
  vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
  vUV = p;
  gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}`,
  scene: `#version 300 es
precision highp float;
in vec2 vUV;
out vec4 fragColor;
uniform sampler2D uCity;
uniform float uFullFilm;
uniform float uFilmExposure;
uniform sampler2D uBands;
uniform float uBrightness;
uniform float uCurtainBrightness;
uniform float uRearPane;
uniform float uReflectionGain;
uniform vec4 uPhotoFrame;
uniform float uCurtainCount;
uniform float uCurtainSoftness;
uniform vec4 uCurtainRect;
uniform float uSceneTime;
${window.rainShowroom.shader}
${window.rainSceneLighting.shader}
void main() {
  vec2 photographUV=vec2(vUV.x,1.0-vUV.y);
  vec2 sceneUV=uFullFilm>.5?uPhotoFrame.xy+photographUV*uPhotoFrame.zw:photographUV;
  vec3 photograph=texture(uCity,sceneUV).rgb;
  if(uFullFilm>.5){
    float bright=clamp((max(photograph.r,max(photograph.g,photograph.b))-.12)/.88,0.,1.);
    photograph=clamp(photograph*(1.+(uFilmExposure-1.)*bright),0.,1.);
  }
  vec3 color = (pow(photograph,vec3(2.2))*.85+vec3(.0007,.0009,.0015))*uBrightness;
  vec2 imageUV=uPhotoFrame.xy+photographUV*uPhotoFrame.zw;
  color+=streetReflections(imageUV,pow(photograph,vec3(2.2))*.85)*uBrightness;
  color=showroom(color,imageUV);
  fragColor = vec4(color,1.0);
}`,
  depth: `#version 300 es
precision highp float;
in vec2 vUV;
out vec4 fragColor;
uniform sampler2D uScene;
uniform sampler2D uDefocused;
uniform vec4 uPhotoFrame;
uniform float uDepth;
void main(){
  vec2 imageUV=uPhotoFrame.xy+vec2(vUV.x,1.0-vUV.y)*uPhotoFrame.zw;
  float street=1.0-smoothstep(.36,.54,imageUV.x);
  float nearGround=1.0-.85*smoothstep(.66,1.0,imageUV.y);
  float distance=street*nearGround;
  float amount=distance*clamp(uDepth,0.0,1.0);
  fragColor=vec4(mix(texture(uScene,vUV).rgb,texture(uDefocused,vUV).rgb,amount),1.0);
}`,
  defocus: `#version 300 es
precision highp float;
in vec2 vUV;
out vec4 fragColor;
uniform sampler2D uImage;
uniform vec2 uStep;
uniform float uWeights[9];
void main(){
  vec3 color=texture(uImage,vUV).rgb*uWeights[0];
  for(int i=1;i<9;i++){
    vec2 offset=uStep*float(i);
    color+=(texture(uImage,vUV+offset).rgb+texture(uImage,vUV-offset).rgb)*uWeights[i];
  }
  fragColor=vec4(color,1.0);
}`,
  glass: `#version 300 es
precision highp float;
in vec2 vUV;
out vec4 fragColor;
uniform sampler2D uScene;
uniform sampler2D uSoft;
uniform sampler2D uEnvironment;
uniform sampler2D uMistBefore;
uniform sampler2D uMistAfter;
uniform vec4 uMistViewport;
uniform float uMistOn;
uniform float uMistPhase;
uniform float uRailV;
uniform vec2 uResolution;
uniform float uTime;
uniform float uDensity;
uniform float uRefraction;
uniform float uFrost;
uniform float uVignette;
uniform float uGrain;
uniform float uAttachedOnly;
uniform highp sampler2D uSleeve;
uniform vec4 uSleeveViewport;
uniform vec2 uSleeveState;
vec2 sleeveUV(vec2 screen){
  return (vec2(screen.x,1.-screen.y)-uSleeveViewport.xy)/uSleeveViewport.zw;
}
bool insideSleeve(vec2 q){return all(greaterThanEqual(q,vec2(0)))&&all(lessThanEqual(q,vec2(1)));}
vec3 layPaper(vec3 scene,vec4 ink){
  return scene*(1.-ink.a*uSleeveState.x)+ink.rgb*(uSleeveState.x*uSleeveState.y);
}
void sampleSleeve(vec2 screen,inout vec3 sharp){
  if(uSleeveState.x<=0.)return;
  vec2 q=sleeveUV(screen),gx=dFdx(q),gy=dFdy(q);
  if(insideSleeve(q))sharp=layPaper(sharp,textureGrad(uSleeve,q,gx,gy));
}
float hash(vec2 p) {
  vec3 q = fract(vec3(p.xyx)*vec3(.1031,.1030,.0973));
  q += dot(q,q.yzx+33.33);
  return fract((q.x+q.y)*q.z);
}
float surfaceNoise(vec2 p){
  vec2 cell=floor(p),f=fract(p);
  f=f*f*(3.0-2.0*f);
  return mix(mix(hash(cell),hash(cell+vec2(1,0)),f.x),mix(hash(cell+vec2(0,1)),hash(cell+vec2(1,1)),f.x),f.y);
}
float condensation(vec2 p,vec2 uv){
  float warp=surfaceNoise(p*1.9+vec2(4.7,9.2));
  float patches=surfaceNoise(p*4.1+vec2(warp*.7,warp*.4))*.58;
  patches+=surfaceNoise(p*10.7+vec2(7.1,2.8))*.27;
  patches+=surfaceNoise(p*33.0+vec2(1.4,6.2))*.15;
  float edge=pow(clamp(length((uv-.5)*vec2(1.0,.85))*1.55,0.0,1.0),1.8);
  float thickness=smoothstep(.26,.74,patches+edge*.10);
  return clamp(uFrost,0.0,1.0)*mix(.18,.94,thickness);
}
vec4 pinned(vec2 p, float scale, float maximum, vec2 offset, float density) {
  vec2 q=(p+offset)*scale;
  vec2 base=floor(q),local=fract(q)-.5;
  vec4 result=vec4(0);
  for(int row=0;row<2;row++){
    vec2 id=base+vec2(0,float(row)),f=local-vec2(0,float(row));
    float seed=hash(id+offset);
    float cycle=mix(7.0,13.0,hash(id+12.3));
    float phase=fract(uTime/cycle+hash(id+17.7)*7.0);
    float growth=.14+.86*smoothstep(.0,.78,phase);
    float radius=mix(.028,maximum,pow(hash(id+7.2),3.0))*growth;
    vec2 center=vec2(hash(id+2.7),hash(id+19.1))*(.92-2.0*radius)-(.46-radius);
    float fall=pow(smoothstep(.78,.98,phase),2.0)*1.05;
    center.y-=fall;
    vec2 d=(f-center)/vec2(radius*mix(.78,1.0,seed),radius*mix(.96,1.17,hash(id+9.2)));
    d.x/=1.0-.10*clamp(d.y,0.0,1.0);
    float r=length(d),aa=clamp(fwidth(r)*.65,.012,.25);
    float available=(1.0-smoothstep(uDensity*density,uDensity*density+.075,seed))*smoothstep(0.0,.06,uDensity);
    available*=smoothstep(.0,.06,phase)*(1.0-smoothstep(.96,1.0,phase));
    float mask=(1.0-smoothstep(1.0-aa,1.0+aa,r))*available;
    if(mask>result.z)result=vec4(d,mask,radius/scale);
  }
  return result;
}
vec4 running(vec2 p, float scale, vec2 offset, out vec3 track) {
  vec2 q=(p+offset)*vec2(8.4,1.8)*scale;
  float columnSpeed=.55+hash(vec2(floor(q.x),42.7))*.85;
  q.y+=uTime*.17*scale*columnSpeed;
  vec2 id=floor(q),f=fract(q)-.5;
  float seed=hash(id+31.9);
  float available=(1.0-smoothstep(uDensity*.45,uDensity*.45+.12,seed))*smoothstep(0.0,.06,uDensity);
  float headY=-.22+(hash(id+8.4)-.5)*.25;
  float x=(hash(id+3.1)-.5)*.6;
  x+=sin(f.y*11.0+seed*39.0)*.008+sin(f.y*23.0+seed*17.0)*.003;
  float size=mix(.052,.105,pow(hash(id+5.7),2.0));
  vec2 delta=f-vec2(x,headY);
  vec2 d=delta/vec2(size,size*.27);
  d.x/=1.0-.16*clamp(d.y,0.0,1.0);
  float r=length(d), aa=clamp(fwidth(r)*.65,.012,.25);
  float mask=(1.0-smoothstep(1.0-aa,1.0+aa,r))*available;
  float tail=smoothstep(headY,headY+.045,f.y)*(1.0-smoothstep(headY+.35,.5,f.y));
  float width=size*.30*(.65+.35*sin(f.y*37.0+seed));
  float tx=(f.x-x)/max(width,.001);
  float film=(1.0-smoothstep(.7,1.25,abs(tx)))*tail*available;
  track=vec3(tx*film,film*.08,film);
  return vec4(d,mask,size/(8.4*scale));
}
float airborne(vec2 p) {
  vec2 q=p*vec2(43.0,5.0);
  q.y+=uTime*1.9;
  vec2 id=floor(q),f=fract(q)-.5;
  float seed=hash(id+93.2);
  float x=(hash(id+7.1)-.5)*.7;
  float streak=exp(-pow((f.x-x)/.042,2.0))*exp(-pow(f.y*5.0,2.0));
  return streak*(1.0-smoothstep(uDensity*.18,uDensity*.18+.05,seed));
}
void main() {
  float aspect = uResolution.x/uResolution.y;
  vec2 p = (vUV-.5)*vec2(aspect,1.0);
  vec4 drop=vec4(0);
  vec3 trackA=vec3(0),trackB=vec3(0);
  if(uDensity>.0001){
    drop=pinned(p,9.6,.23,vec2(0),.57);
    vec4 medium=pinned(p,30.0,.16,vec2(8.3,2.7),.43);
    vec4 micro=pinned(p,83.0,.12,vec2(3.1,9.7),.22);
    if(medium.z>drop.z)drop=medium;
    if(micro.z>drop.z)drop=micro;
    vec4 movingA=running(p,1.0,vec2(.2,.0),trackA);
    vec4 movingB=running(p,1.39,vec2(5.71,1.91),trackB);
    if(uAttachedOnly>.5){movingA.z=0.0;movingB.z=0.0;trackA=vec3(0);trackB=vec3(0);}
    if(movingA.z>drop.z)drop=movingA;
    if(movingB.z>drop.z)drop=movingB;
  }
  vec3 film=trackA+trackB*.6;
  vec2 filmOffset=film.xy*vec2(1.0/aspect,1.0)*.017*uRefraction;
  vec2 uv=clamp(vUV+filmOffset,vec2(.002),vec2(.998));
  vec3 soft=texture(uSoft,uv).rgb;
  vec3 sharp=texture(uScene,uv).rgb;
  sampleSleeve(uv,sharp);
  float fogCoverage=condensation(p,vUV)*(1.0-clamp(film.z*.94,0.0,.94));
  float microFilm=.94+.12*surfaceNoise(p*260.0+vec2(8.1,3.7));
  vec3 scattered=(vec3(.0055,.0080,.0105)+soft*.10)*microFilm;
  vec3 dewLight=vec3(0);
  if(uMistOn>.5){
    // Ink is on the near pane. The short optical path bends the strokes
    // inside a drop without throwing them as far as the distant street.
    vec2 bend=drop.xy*drop.z*vec2(1./aspect,1.)*.0052*uRefraction;
    vec2 printUV=vUV+bend+filmOffset*.20;
    vec2 q=(vec2(printUV.x,1.-printUV.y)-uMistViewport.xy)/uMistViewport.zw;
    if(all(greaterThanEqual(q,vec2(0)))&&all(lessThanEqual(q,vec2(1)))){
      vec3 mark=texture(uMistAfter,q).rgb;
      float vapour=0.;
      if(uMistPhase<1.){
        vec3 old=texture(uMistBefore,q).rgb;
        float wet=surfaceNoise(p*27.+vec2(2.6,4.1))-.5;
        wet+=.48*(.5-q.x);
        float t=uMistPhase+wet*.72*uMistPhase*(1.-uMistPhase);
        // Only the soft optical footprint survives the change of focus.
        float outFocus=1.-smoothstep(.01,.36,t);
        float inFocus=smoothstep(.41,.92,t);
        vapour=old.b*(1.-smoothstep(.14,.44,t))*(1.-outFocus)
               +mark.b*smoothstep(.41,.69,t)*(1.-inFocus);
        mark=old*outFocus+mark*inFocus;
      }
      if(max(max(mark.r,mark.b),vapour)>.001){
        float wash=1.-clamp(film.z*.18,0.,.18);
        float ink=pow(mark.r,1.33);
        float lip=max(mark.r-mark.g,0.);
        float tooth=surfaceNoise(p*342.+vec2(2.6,4.1));
        float stipple=hash(floor(p*1050.+.51));
        float paper=surfaceNoise(p*63.+vec2(.91,2.83));
        float ivory=(.67+.22*tooth+.12*paper+.22*(stipple-.5))*wash;
        ivory*=1.-.26*smoothstep(.84,.98,stipple)*smoothstep(.46,.75,paper);
        fogCoverage*=1.-.82*ink;
        vec3 rail=texture(uSoft,vec2(uv.x,clamp(uRailV,.002,.998))).rgb;
        rail*=step(0.,uRailV)*step(uRailV,1.);
        vec3 edge=vec3(.095,.053,.021)+min(rail,vec3(.52))*.32;
        vec3 pigment=mix(vec3(1.02,.837,.58),vec3(.71,.44,.215),smoothstep(.06,.79,q.y));
        pigment+=min(rail,vec3(.38))*.26;
        dewLight=pigment*ink*ivory+edge*lip*(.45+.55*uFrost);
        dewLight+=vec3(.68,.48,.31)*(mark.b*.019+vapour*.45)*ivory;
      }
    }
  }
  vec3 color=mix(sharp,soft,fogCoverage*.92)*(1.0-fogCoverage*.10)+scattered*fogCoverage+dewLight;
  color=mix(color,sharp,clamp(film.z*.40,0.0,.4));
  color+=vec3(.12,.15,.20)*airborne(p)*.045*smoothstep(0.0,.04,uDensity)*(1.0-uAttachedOnly);
  color+=sharp*clamp(abs(film.x),0.0,1.0)*.055;
  vec2 d=clamp(drop.xy,vec2(-1.2),vec2(1.2));
  float r2=clamp(dot(d,d),0.0,.9999);
  vec3 normal=normalize(vec3(d*.92,sqrt(max(.001,1.0-r2*.8464))));
  float nz=normal.z;
  vec3 ray=refract(vec3(0.0,0.0,-1.0),normal,1.0/1.333);
  vec2 displacement=ray.xy/max(.25,-ray.z)*.32*uRefraction;
  displacement.x/=aspect;
  vec2 lensUV=clamp(vUV+displacement,vec2(.002),vec2(.998));
  vec3 transmitted=texture(uScene,lensUV).rgb;
  if(uSleeveState.x>0.){
    vec2 q=sleeveUV(lensUV),gx=dFdx(q),gy=dFdy(q);
    if(drop.z>0.&&insideSleeve(q))transmitted=layPaper(transmitted,textureGrad(uSleeve,q,gx,gy));
  }
  vec2 environmentUV=vec2(fract(vUV.x*.28+.34-d.x*.23),clamp(.59-d.y*.31,.01,.99));
  vec3 environment=pow(texture(uEnvironment,environmentUV,-.5).rgb,vec3(2.2));
  float fresnel=.0204+.9796*pow(1.0-nz,5.0);
  vec3 lens=(transmitted*.97+dewLight*.78)*(1.0-fresnel)+environment*fresnel*.4;
  float darkEdge=smoothstep(.955,1.0,sqrt(r2));
  lens*=1.0-darkEdge*.23;
  float glint=exp(-dot(d-vec2(-.47,.71),d-vec2(-.47,.71))*850.0);
  lens+=vec3(.56,.68,.80)*glint*.35;
  color=mix(color,lens,drop.z);
  float vignette = 1.0 - uVignette*clamp(dot(p*vec2(.55,.8),p*vec2(.55,.8)),0.0,1.0);
  color *= vignette;
  color*=1.08;
  color=(color*(2.51*color+.03))/(color*(2.43*color+.59)+.14);
  color=pow(max(color,vec3(0)),vec3(1.0/2.2));
  color += (hash(gl_FragCoord.xy)-.5)*uGrain*.012;
  fragColor = vec4(clamp(color,0.0,1.0),1.0);
}`
};
