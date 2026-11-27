(() => {
  const gpu=museWidgetRenderer, original={...settings}, results=[];
  const check=(passed,label)=>results.push({passed:Boolean(passed),label});
  const configure=(values,level=.72)=>{applySettings(values); levels.fill(level); paint();};
  const pixels=()=>gpu.readPixels().data;
  const energy=data=>data.reduce((sum,v)=>sum+v,0);
  const occupied=data=>{let n=0; for(let i=3;i<data.length;i+=4) if(data[i]>0)n++; return n;};
  const same=(a,b)=>a.length===b.length && a.every((v,i)=>v===b[i]);
  const outside=(base,glow)=>{let n=0;for(let i=3;i<base.length;i+=4)if(base[i]===0&&glow[i]>0)n++;return n;};
  check(gpu.info.ready && gpu.gl instanceof WebGL2RenderingContext,'actual WebGL2 renderer is active');
  check(gpu.info.hardware,'renderer uses hardware GPU');
  const effect=museWidgetSchema.filter(s=>s.key.startsWith('bloom') && s.group!=='性能');
  check(effect.length===2 && effect.some(s=>s.key==='bloomStrength') && effect.some(s=>s.key==='bloomRadius'),
    'glow exposes only strength and radius as visual controls');
  check(!museWidgetSchema.some(s=>['bloomEnabled','bloomThreshold','bloomKnee'].includes(s.key)),
    'threshold, soft knee and extra switch are removed');
  check(museWidgetDefaults.bloomResolution==='0.5' && ['bloomResolution','frameRate','pixelRatio'].every(key=>museWidgetSchema.some(s=>s.key===key && s.group==='性能')),
    'half resolution is default and performance controls remain available');
  configure({...museWidgetDefaults,spectrumLayout:'linear',linearDirection:'both',spectrumMode:'bars',barCount:16,
    spectrumPalette:'solid',spectrumColor:'#202020',spectrumOpacity:100,showBaseline:false,bloomStrength:0});
  const dim=pixels();
  check(gpu.info.glowAlgorithm==='froyok-cod-multiscale' && gpu.info.levels>=3,
    'Froyok downsample and progressive upsample pyramid is active');
  check(gpu.down.every((t,i)=>i===0 || (t.width<=gpu.down[i-1].width && t.height<=gpu.down[i-1].height))
    && gpu.up.length===gpu.down.length-1,'each downsample has a matching progressive reconstruction level');
  check(gpu.info.glowFormat==='rgba16f' || gpu.info.glowFormat==='rgba8','filter precision is explicitly reported');
  check(occupied(dim)>0 && gpu.info.passes===2,'zero strength preserves the sharp GPU body without postprocessing');
  configure({bloomStrength:100}); const glowing=pixels();
  check(outside(dim,glowing)>0 && gpu.info.passes===gpu.info.levels*2+2,'dim spectrum produces full-spectrum glow without brightness selection');
  check(glowing.every((v,i)=>i%4===3 || v<=glowing[i-i%4+3]+1),'glow produces valid premultiplied alpha');
  configure({bloomStrength:0});
  check(same(dim,pixels()),'turning glow off restores identical body pixels');
  for(const color of ['#301010','#103010','#101030']) {
    configure({spectrumColor:color,bloomStrength:0});const plain=pixels();configure({bloomStrength:100});
    check(outside(plain,pixels())>0,`dim ${color} contributes to glow irrespective of luminance`);
  }
  configure({spectrumColor:'#FFFFFF',bloomStrength:10});const weak=energy(pixels());
  configure({bloomStrength:100});
  check(energy(pixels())>weak,'strength increases mapped glow energy');
  configure({spectrumColor:'#30A0E0',bloomStrength:0}); const sharp=pixels();
  configure({bloomStrength:200}); const colored=pixels();
  check(sharp.some((v,i)=>i%4!==3 && sharp[i-i%4+3]===255 && colored[i]>v+1),
    'glow brightens opaque spectrum pixels instead of locking their original colors');
  const gl=gpu.gl;
  let normalized=true;
  for(const target of [...gpu.down,...gpu.up]) {
    const floating=target.format===gl.RGBA16F;
    const data=floating?new Float32Array(target.width*target.height*4):new Uint8Array(target.width*target.height*4);
    gl.bindFramebuffer(gl.FRAMEBUFFER,target.fbo);
    gl.readPixels(0,0,target.width,target.height,gl.RGBA,floating?gl.FLOAT:gl.UNSIGNED_BYTE,data);
    for(let i=0;i<data.length;i++) normalized &&= floating ? Number.isFinite(data[i]) && data[i]>=0 && data[i]<=1.001 : true;
  }
  gl.bindFramebuffer(gl.FRAMEBUFFER,null);
  check(normalized,'normalized mip reconstruction never accumulates unbounded color or alpha');
  configure({spectrumColor:'#FFFFFF'});
  configure({bloomRadius:4,spectrumMode:'dots',barWidth:15,spectrumHeight:10,linearDirection:'up',baseline:50});
  levels.fill(0);levels[8]=.72;paint();
  const narrow=pixels(),geometry=JSON.stringify(museWidgetGeometry);
  applySettings({bloomRadius:24});paint();
  check(occupied(pixels())>occupied(narrow),'larger radius produces a wider glow');
  check(JSON.stringify(museWidgetGeometry)===geometry,'glow radius does not shrink or move spectrum geometry');
  const retained=gpu.down[0].fbo, g=museWidgetGeometry;
  const cx=(g.x+8.5*g.span/levels.length)*ratio,cy=(g.base-g.amplitude*.72)*ratio;
  let previous=0,continuous=true;const widths=[];
  for(const radius of [2,4,8,12,16,24,32]) {
    applySettings({bloomRadius:radius});paint();const data=pixels();let mass=0,moment=0;
    for(let y=0;y<canvas.height;y++) for(let x=0;x<canvas.width;x++) {
      const alpha=data[(y*canvas.width+x)*4+3];mass+=alpha;
      moment+=alpha*((x+.5-cx)**2+(y+.5-cy)**2);
    }
    const width=Math.sqrt(moment/Math.max(1,mass));widths.push(width);
    continuous &&= width>=previous-.05;previous=width;
  }
  check(continuous && gpu.down[0].fbo===retained,'radius broadens an isolated source monotonically without reallocating the pyramid');

  const old=gpu.down[0].fbo;
  configure({bloomResolution:'1'});
  check(gpu.info.glowSize[0]===canvas.width && !gpu.gl.isFramebuffer(old),'full resolution recreates and frees GPU targets');
  configure({bloomResolution:'0.5'});
  check(gpu.info.glowSize[0]===Math.round(canvas.width/2) && gpu.targets.length===gpu.info.levels*2+1,'half resolution uses smaller mip targets without an extraction buffer');
  configure({showSpectrum:false});
  check(occupied(pixels())===0,'hidden spectrum clears glow without residual pixels');
  applySettings({showSpectrum:true});levels.fill(0);paint();
  check(occupied(pixels())===0,'zero spectrum remains fully transparent');
  configure({spectrumLayout:'radial',ringDirection:'in',ringRadius:40,bloomRadius:24},1);
  const center=(Math.floor(canvas.height/2)*canvas.width+Math.floor(canvas.width/2))*4+3;
  check(pixels()[center]>0,'inner glow spreads naturally instead of being hard-clipped at the source hole');
  configure({spectrumMode:'line',spectrumOpacity:50,bloomStrength:0});
  check(pixels().every((v,i)=>i%4!==3 || v<=128),'line joins retain chosen body opacity');
  const format=gpu.glowFormat;
  gpu.glowFormat=gl.RGBA8; gpu.size=''; configure({bloomStrength:100,spectrumColor:'#60C0F0'});
  check(gpu.info.glowFormat==='rgba8' && occupied(pixels())>0,'LDR fallback still renders without float targets');
  gpu.glowFormat=format; gpu.size=''; configure({bloomStrength:0});
  for(const layout of ['linear','radial']) for(const mode of ['bars','line','area','dots']) for(const mirror of [false,true]) {
    configure({...museWidgetDefaults,spectrumLayout:layout,spectrumMode:mode,spectrumMirror:mirror,
      linearDirection:'both',ringDirection:'both',showBaseline:false,bloomStrength:0});
    const body=energy(pixels());configure({bloomStrength:100});
    check(energy(pixels())>body,`${layout}/${mode}/mirror=${mirror}: full spectrum receives multiscale glow`);
  }
  check(gpu.gl.getError()===gpu.gl.NO_ERROR,'shaders and postprocessing produce no WebGL errors');
  applySettings(original);
  return results;
})();
