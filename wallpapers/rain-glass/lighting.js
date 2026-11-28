(() => {
  'use strict';
  const receiver=[[0.055,0.649],[0.269,0.603],[0.285,0.698],[0.288,0.795],[0.307,0.829],[0.416,0.868],[0.986,0.868],[0.986,0.995],[0.055,0.995]];
  const vanishingPoint=[0.279,0.56];
  const points=receiver.map(p=>`vec2(${p[0].toFixed(6)},${p[1].toFixed(6)})`).join(',');
  const shader=`
float groundReceiver(vec2 uv){
  if(uv.x<.055||uv.x>.986||uv.y<.603||uv.y>.995)return 0.0;
  vec2 polygon[${receiver.length}]=vec2[${receiver.length}](${points});
  bool inside=false;
  float edgeDistance=1.0;
  for(int i=0;i<${receiver.length};i++){
    vec2 a=polygon[i],b=polygon[(i+1)%${receiver.length}];
    if((a.y>uv.y)!=(b.y>uv.y)){
      if(uv.x<(b.x-a.x)*(uv.y-a.y)/(b.y-a.y)+a.x)inside=!inside;
    }
    vec2 direction=b-a;
    float along=clamp(dot(uv-a,direction)/max(dot(direction,direction),.000001),0.0,1.0);
    edgeDistance=min(edgeDistance,length(uv-a-direction*along));
  }
  return inside?smoothstep(.001,.007,edgeDistance):0.0;
}
vec3 streetFlowPulse(vec2 uv,float index,vec3 photograph){
  if(uv.x>.31||uv.y<.625||uv.y>.973)return vec3(0);
  bool red=index>2.5;
  float localIndex=red?index-3.0:index;
  float period=red?28.0+localIndex*2.1:21.0+localIndex*1.6;
  float offset=red?(localIndex+.36)/2.0:(localIndex+.54)/3.0;
  float phase=fract(uSceneTime/period+offset);
  float travel=red?1.0-phase:phase;
  float center=mix(1.0/.070,1.0/.390,travel);
  float distance=max(.045,uv.y-${vanishingPoint[1].toFixed(6)});
  float across=(uv.x-${vanishingPoint[0].toFixed(6)})/distance;
  float along=1.0/distance;
  float slope=red?-.25:-.48;
  float width=.027+.004*sin(index*2.7);
  float length=1.00+.16*cos(index*1.9);
  float ribbon=exp(-pow((across-slope)/width,2.0)-pow((along-center)/length,2.0));
  float halo=exp(-pow((across-slope)/.075,2.0)-pow((along-center)/(length*1.7),2.0));
  float fade=smoothstep(.02,.13,phase)*(1.0-smoothstep(.85,.99,phase));
  fade*=smoothstep(.625,.651,uv.y)*(1.0-smoothstep(.920,.973,uv.y));
  float luminance=dot(photograph,vec3(.2126,.7152,.0722));
  float wet=.30+.70*smoothstep(.002,.060,luminance);
  vec3 tint=red?vec3(.68,.075,.035):vec3(.84,.60,.29);
  vec3 glow=tint*(ribbon*.032+halo*.0065);
  glow+=photograph*.12*(ribbon+halo*.20);
  return glow*wet*fade;
}
vec3 streetFlow(vec2 uv,vec3 photograph){
  if(uv.x>.31||uv.y<.625||uv.y>.973)return vec3(0);
  vec3 glow=vec3(0);
  for(int i=0;i<5;i++)glow+=streetFlowPulse(uv,float(i),photograph);
  return glow;
}
vec3 streetReflections(vec2 uv,vec3 photograph){
  float receiver=groundReceiver(uv);
  if(receiver<=0.0)return vec3(0);
  float distance=max(.045,uv.y-${vanishingPoint[1].toFixed(6)});
  vec2 ground=vec2((uv.x-${vanishingPoint[0].toFixed(6)})/distance,1.0/distance);
  float phase=fract(uSceneTime/23.0+.11);
  float center=mix(-2.5,2.7,phase);
  float beam=exp(-pow((ground.x+ground.y*.10-center)/.55,2.0));
  float envelope=smoothstep(.02,.14,phase)*(1.0-smoothstep(.82,.99,phase));
  float luminance=dot(photograph,vec3(.2126,.7152,.0722));
  float wet=smoothstep(.002,.09,luminance);
  vec3 reflected=photograph*.58+vec3(.010,.008,.005)*wet;
  vec3 ambient=reflected*beam*envelope*(.20+.80*wet)*.18;
  return (ambient+streetFlow(uv,photograph))*receiver;
}
`;
  window.rainSceneLighting=Object.freeze({receiver,vanishingPoint,flowCount:5,shader});
})();
