// Modified filtering kernels from pmndrs/postprocessing (zlib); see THIRD_PARTY_NOTICES.md.
(() => {
  const tau = Math.PI * 2;
  const vertex = `#version 300 es
    layout(location=0) in vec2 position;
    layout(location=1) in float opacity;
    uniform vec2 viewport;
    out vec2 point;
    out float alpha;
    void main() {
      point=position; alpha=opacity;
      gl_Position=vec4(position/viewport*vec2(2.,-2.)+vec2(-1.,1.),0.,1.);
    }`;
  const sceneFragment = `#version 300 es
    precision highp float;
    in vec2 point;
    in float alpha;
    uniform vec3 colorA, colorB;
    uniform vec4 plot;
    uniform float rotation, hole, opacity;
    uniform bool radial, mirror;
    out vec4 result;
    void main() {
      if(radial && distance(point,plot.zw)<hole) discard;
      float t=radial ? mod(atan(point.y-plot.w,point.x-plot.z)-rotation+6.28318530718,6.28318530718)/6.28318530718
        : clamp((point.x-plot.x)/max(plot.y,1.),0.,1.);
      if(mirror) t=radial ? 1.-abs(2.*t-1.) : abs(2.*t-1.);
      float a=alpha*opacity;
      result=vec4(mix(colorA,colorB,t)*a,a);
    }`;
  const screenVertex = `#version 300 es
    out vec2 uv;
    void main() {
      vec2 p=vec2(float((gl_VertexID<<1)&2),float(gl_VertexID&2));
      uv=p; gl_Position=vec4(p*2.-1.,0.,1.);
    }`;
  const colorFunctions = `
    vec3 toLinear(vec3 c) {
      return mix(pow((c+.055)/1.055,vec3(2.4)),c/12.92,lessThanEqual(c,vec3(.04045)));
    }
    vec3 toDisplay(vec3 c) {
      return mix(1.055*pow(max(c,vec3(0.)),vec3(1./2.4))-.055,c*12.92,lessThanEqual(c,vec3(.0031308)));
    }`;
  const downsampleFragment = `#version 300 es
    precision highp float;
    in vec2 uv;
    uniform sampler2D source;
    uniform bool decodeInput;
    out vec4 result;
    ${colorFunctions}
    vec4 tap(vec2 p) {
      vec2 size=vec2(textureSize(source,0));
      vec2 coverage=clamp(p*size+.5,0.,1.)*clamp((1.-p)*size+.5,0.,1.);
      vec4 c=texture(source,p);
      if(decodeInput && c.a>0.) c.rgb=toLinear(clamp(c.rgb/c.a,0.,1.))*c.a;
      return c*coverage.x*coverage.y;
    }
    void main() {
      vec2 t=1./vec2(textureSize(source,0));
      result=(tap(uv+t*vec2(-1.,1.))+tap(uv+t*vec2(1.,1.))
        +tap(uv+t*vec2(-1.,-1.))+tap(uv+t*vec2(1.,-1.)))*.125;
      for(int y=-1;y<=1;y++) for(int x=-1;x<=1;x++)
        result+=tap(uv+t*vec2(float(x),float(y))*2.)/18.;
    }`;
  const upsampleFragment = `#version 300 es
    precision highp float;
    in vec2 uv;
    uniform sampler2D source, support;
    uniform float scatter;
    out vec4 result;
    void main() {
      vec2 t=1./vec2(textureSize(source,0));
      vec4 filtered=vec4(0.);
      for(int y=-1;y<=1;y++) for(int x=-1;x<=1;x++) {
        float weight=float((x==0?2:1)*(y==0?2:1))/16.;
        filtered+=texture(source,uv+t*vec2(float(x),float(y)))*weight;
      }
      result=mix(texture(support,uv),filtered,scatter);
    }`;
  const compositeFragment = `#version 300 es
    precision highp float;
    in vec2 uv;
    uniform sampler2D source, glow;
    uniform float strength;
    out vec4 result;
    ${colorFunctions}
    void main() {
      vec4 base=texture(source,uv);
      vec3 original=base.a>0. ? toLinear(clamp(base.rgb/base.a,0.,1.))*base.a : vec3(0.);
      vec3 energy=texture(glow,uv).rgb*(4.*strength);
      float peak=max(energy.r,max(energy.g,energy.b));
      float haloAlpha=1.-exp(-peak);
      vec3 halo=vec3(1.)-exp(-energy);
      float alpha=base.a+haloAlpha*(1.-base.a);
      vec3 linearColor=original+halo*(vec3(1.)-original);
      vec3 color=alpha>0. ? toDisplay(clamp(linearColor/alpha,0.,1.))*alpha : vec3(0.);
      result=vec4(min(color,vec3(alpha)),alpha);
    }`;
  const copyFragment = `#version 300 es
    precision highp float;
    in vec2 uv;
    uniform sampler2D source;
    out vec4 result;
    void main() { result=texture(source,uv); }`;

  class SpectrumGpu {
    constructor(canvas, changed) {
      this.canvas=canvas; this.changed=changed;
      this.info={backend:'webgl2',ready:false,lost:false,error:'',renderer:'',hardware:false};
      this.vertices=new Float32Array(4096); this.used=0; this.targets=[];
      canvas.addEventListener('webglcontextlost',event=>{
        event.preventDefault(); this.info.ready=false; this.info.lost=true;
        canvas.dataset.renderer='lost'; changed();
      });
      canvas.addEventListener('webglcontextrestored',()=>{
        this.initialize(); changed();
      });
      this.initialize();
    }
    initialize() {
      try {
        const gl=this.gl=this.canvas.getContext('webgl2',{alpha:true,premultipliedAlpha:true,
          antialias:false,depth:false,stencil:false,powerPreference:'high-performance'});
        if (!gl) throw new Error('WebGL 2 is unavailable');
        const debug=gl.getExtension('WEBGL_debug_renderer_info');
        this.info.renderer=gl.getParameter(debug ? debug.UNMASKED_RENDERER_WEBGL : gl.RENDERER);
        this.info.vendor=gl.getParameter(debug ? debug.UNMASKED_VENDOR_WEBGL : gl.VENDOR);
        const software=/swiftshader|llvmpipe|softpipe|software|microsoft basic render/i.test(this.info.renderer);
        this.info.hardware=Boolean(debug) && !software;
        if (software) throw new Error('Hardware GPU rendering is unavailable: '+this.info.renderer);
        this.scene=this.program(vertex,sceneFragment);
        this.downsample=this.program(screenVertex,downsampleFragment);
        this.upsample=this.program(screenVertex,upsampleFragment);
        this.glowFormat=gl.getExtension('EXT_color_buffer_float') ? gl.RGBA16F : gl.RGBA8;
        this.composite=this.program(screenVertex,compositeFragment);
        this.copy=this.program(screenVertex,copyFragment);
        this.vao=gl.createVertexArray(); gl.bindVertexArray(this.vao);
        this.buffer=gl.createBuffer(); gl.bindBuffer(gl.ARRAY_BUFFER,this.buffer);
        gl.enableVertexAttribArray(0); gl.vertexAttribPointer(0,2,gl.FLOAT,false,12,0);
        gl.enableVertexAttribArray(1); gl.vertexAttribPointer(1,1,gl.FLOAT,false,12,8);
        this.targets=[]; this.msaa=null; this.size=''; this.lastTarget=null;
        this.info.ready=true; this.info.lost=false; this.info.error='';
        this.canvas.dataset.renderer='webgl2';
        document.documentElement.dataset.renderer='webgl2';
      } catch (error) {
        this.info.ready=false; this.info.error=String(error);
        this.canvas.dataset.renderer='unavailable'; this.canvas.title=String(error);
        document.documentElement.dataset.renderer='unavailable';
        document.documentElement.dataset.rendererError=String(error);
        console.error(error);
      }
    }
    program(vs,fs) {
      const gl=this.gl, shaders=[];
      try {
        for (const [kind,code] of [[gl.VERTEX_SHADER,vs],[gl.FRAGMENT_SHADER,fs]]) {
          const shader=gl.createShader(kind); shaders.push(shader);
          gl.shaderSource(shader,code); gl.compileShader(shader);
          if (!gl.getShaderParameter(shader,gl.COMPILE_STATUS)) throw new Error(gl.getShaderInfoLog(shader));
        }
        const handle=gl.createProgram(); shaders.forEach(shader=>gl.attachShader(handle,shader)); gl.linkProgram(handle);
        if (!gl.getProgramParameter(handle,gl.LINK_STATUS)) {const error=gl.getProgramInfoLog(handle); gl.deleteProgram(handle); throw new Error(error);}
        const uniforms={};
        for (let i=0;i<gl.getProgramParameter(handle,gl.ACTIVE_UNIFORMS);i++) {
          const name=gl.getActiveUniform(handle,i).name; uniforms[name]=gl.getUniformLocation(handle,name);
        }
        return {handle,uniforms};
      } finally {shaders.forEach(shader=>gl.deleteShader(shader));}
    }
    target(width,height,linear=false) {
      const gl=this.gl, texture=gl.createTexture(), fbo=gl.createFramebuffer();
      gl.bindTexture(gl.TEXTURE_2D,texture);
      gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_MIN_FILTER,gl.LINEAR); gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_MAG_FILTER,gl.LINEAR);
      gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_WRAP_S,gl.CLAMP_TO_EDGE); gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_WRAP_T,gl.CLAMP_TO_EDGE);
      let format=linear ? this.glowFormat : gl.RGBA8;
      gl.texImage2D(gl.TEXTURE_2D,0,format,width,height,0,gl.RGBA,format===gl.RGBA16F?gl.HALF_FLOAT:gl.UNSIGNED_BYTE,null);
      gl.bindFramebuffer(gl.FRAMEBUFFER,fbo); gl.framebufferTexture2D(gl.FRAMEBUFFER,gl.COLOR_ATTACHMENT0,gl.TEXTURE_2D,texture,0);
      if (gl.checkFramebufferStatus(gl.FRAMEBUFFER)!==gl.FRAMEBUFFER_COMPLETE && format===gl.RGBA16F) {
        format=this.glowFormat=gl.RGBA8;
        gl.texImage2D(gl.TEXTURE_2D,0,format,width,height,0,gl.RGBA,gl.UNSIGNED_BYTE,null);
      }
      if (gl.checkFramebufferStatus(gl.FRAMEBUFFER)!==gl.FRAMEBUFFER_COMPLETE) throw new Error('Incomplete GPU framebuffer');
      const target={texture,fbo,width,height,format}; this.targets.push(target); return target;
    }
    resize(scale,logicalWidth,logicalHeight) {
      const gl=this.gl, w=this.canvas.width,h=this.canvas.height, size=`${w}:${h}:${scale}:${logicalWidth}:${logicalHeight}:${this.glowFormat}`;
      if (this.size===size) return;
      for (const target of this.targets) {gl.deleteFramebuffer(target.fbo); gl.deleteTexture(target.texture);}
      if (this.msaa) {gl.deleteFramebuffer(this.msaa.fbo); gl.deleteRenderbuffer(this.msaa.color);}
      this.targets=[]; this.msaa=null; this.lastTarget=null; this.size='';
      this.base=this.target(w,h); this.final=this.target(w,h);
      let bw=Math.max(1,Math.round(w*scale)),bh=Math.max(1,Math.round(h*scale));
      this.down=[]; this.up=[];
      for(let i=0;i<7;i++) {
        this.down.push(this.target(bw,bh,true));
        if(Math.max(logicalWidth/bw,logicalHeight/bh)>=16 || bw<=2 || bh<=2) break;
        bw=Math.max(1,Math.ceil(bw/2)); bh=Math.max(1,Math.ceil(bh/2));
      }
      for(let i=0;i<this.down.length-1;i++) this.up.push(this.target(this.down[i].width,this.down[i].height,true));
      const samples=Math.min(4,gl.getParameter(gl.MAX_SAMPLES));
      if (samples>1) {
        const fbo=gl.createFramebuffer(),color=gl.createRenderbuffer();
        gl.bindRenderbuffer(gl.RENDERBUFFER,color); gl.renderbufferStorageMultisample(gl.RENDERBUFFER,samples,gl.RGBA8,w,h);
        gl.bindFramebuffer(gl.FRAMEBUFFER,fbo); gl.framebufferRenderbuffer(gl.FRAMEBUFFER,gl.COLOR_ATTACHMENT0,gl.RENDERBUFFER,color);
        if (gl.checkFramebufferStatus(gl.FRAMEBUFFER)===gl.FRAMEBUFFER_COMPLETE) this.msaa={fbo,color};
        else {gl.deleteFramebuffer(fbo); gl.deleteRenderbuffer(color);}
      }
      this.info.samples=this.msaa ? samples : 1;
      this.info.glowSize=[this.down[0].width,this.down[0].height];
      this.info.mipSizes=this.down.map(t=>[t.width,t.height]); this.info.levels=this.down.length;
      this.info.glowFormat=this.glowFormat===gl.RGBA16F?'rgba16f':'rgba8';
      this.info.glowAlgorithm='froyok-cod-multiscale';
      this.size=size;
    }
    vertex(x,y,a) {
      if (this.used+3>this.vertices.length) {
        const next=new Float32Array(this.vertices.length*2); next.set(this.vertices); this.vertices=next;
      }
      this.vertices[this.used++]=x; this.vertices[this.used++]=y; this.vertices[this.used++]=a;
    }
    triangle(a,b,c,alpha=1) {for (const p of [a,b,c]) this.vertex(p[0],p[1],alpha);}
    quad(a,b,c,d,alpha=1) {this.triangle(a,b,c,alpha); this.triangle(a,c,d,alpha);}
    circle(p,r,alpha=1) {
      const count=Math.max(8,Math.min(64,Math.ceil(tau*r)));
      for (let i=0;i<count;i++) this.triangle(p,[p[0]+Math.cos(i*tau/count)*r,p[1]+Math.sin(i*tau/count)*r],
        [p[0]+Math.cos((i+1)*tau/count)*r,p[1]+Math.sin((i+1)*tau/count)*r],alpha);
    }
    stroke(points,width,closed=false,alpha=1) {
      const count=points.length, radius=width/2;
      for (let i=0;i<count-(closed?0:1);i++) {
        const a=points[i],b=points[(i+1)%count],length=Math.hypot(b[0]-a[0],b[1]-a[1]);
        if (length<.00001) continue;
        const x=(b[1]-a[1])/length*radius,y=-(b[0]-a[0])/length*radius;
        this.quad([a[0]+x,a[1]+y],[b[0]+x,b[1]+y],[b[0]-x,b[1]-y],[a[0]-x,a[1]-y],alpha);
      }
      for (const p of points) this.circle(p,radius,alpha);
    }
    mesh(g,levels,s) {
      this.used=0;
      if (!s.showSpectrum) return;
      const n=levels.length,radial=g.layout==='radial',step=radial?tau/n:g.span/n;
      const polar=(angle,r)=>[g.cx+Math.cos(angle)*r,g.cy+Math.sin(angle)*r];
      const point=(i,value,sign)=>radial ? polar(g.rotation+(i+.5)*step,g.radius+sign*g.amplitude*value)
        : [g.x+(i+.5)*step,g.base+sign*g.amplitude*value];
      if (s.showBaseline && s.baselineOpacity) {
        const points=radial ? Array.from({length:Math.max(32,Math.ceil(tau*g.radius/3))},(_,i)=>i) : null;
        if (radial) {
          const count=points.length;
          this.stroke(points.map(i=>polar(i*tau/count,g.radius)),s.baselineWidth,true,s.baselineOpacity/100);
        } else this.stroke([[g.x,g.base],[g.x+g.span,g.base]],s.baselineWidth,false,s.baselineOpacity/100);
      }
      const signs=g.direction==='both'?[-1,1]:[g.direction==='up'||g.direction==='in'?-1:1];
      if (s.spectrumMode==='line' || s.spectrumMode==='area') {
        if (!levels.some(v=>v>0)) return;
        for (const sign of signs) {
          const points=Array.from(levels,(v,i)=>point(i,v,sign));
          if (s.spectrumMode==='line') this.stroke(points,s.lineWidth,radial);
          else for (let i=0;i<n-(radial?0:1);i++) {
            const j=(i+1)%n,a=points[i],b=points[j];
            if (!radial) this.quad(a,b,point(j,0,sign),point(i,0,sign));
            else {
              const count=Math.max(1,Math.ceil(step*g.radius/3));
              for (let k=0;k<count;k++) {
                const t=k/count,u=(k+1)/count,angle=g.rotation+(i+.5)*step;
                this.quad([a[0]+(b[0]-a[0])*t,a[1]+(b[1]-a[1])*t],
                  [a[0]+(b[0]-a[0])*u,a[1]+(b[1]-a[1])*u],polar(angle+u*step,g.radius),polar(angle+t*step,g.radius));
              }
            }
          }
        }
      } else for (let i=0;i<n;i++) {
        if (levels[i]<=0) continue;
        const h=g.amplitude*levels[i];
        if (s.spectrumMode==='dots') {
          for (const sign of signs) this.circle(point(i,levels[i],sign),Math.max(.25,(radial?step*g.radius:step)*s.barWidth/200));
        } else if (!radial) {
          const x=g.x+(i+.5)*step,w=Math.max(.25,step*s.barWidth/100)/2;
          const top=g.base-(g.direction==='down'?0:h),bottom=g.base+(g.direction==='up'?0:h);
          this.quad([x-w,top],[x+w,top],[x+w,bottom],[x-w,bottom]);
        } else {
          const angle=g.rotation+(i+.5)*step,half=step*s.barWidth/200;
          const inner=g.radius-(g.direction==='out'?0:h),outer=g.radius+(g.direction==='in'?0:h);
          const count=Math.max(1,Math.ceil(half*2*outer/2));
          for (let j=0;j<count;j++) {
            const a=angle-half+half*2*j/count,b=angle-half+half*2*(j+1)/count;
            this.quad(polar(a,inner),polar(a,outer),polar(b,outer),polar(b,inner));
          }
        }
      }
    }
    use(program,target) {
      const gl=this.gl; gl.useProgram(program.handle);
      gl.bindFramebuffer(gl.FRAMEBUFFER,target?.fbo??null);
      gl.viewport(0,0,target?.width??this.canvas.width,target?.height??this.canvas.height);
    }
    texture(program,name,target,unit=0) {
      const gl=this.gl; gl.activeTexture(gl.TEXTURE0+unit); gl.bindTexture(gl.TEXTURE_2D,target.texture);
      gl.uniform1i(program.uniforms[name],unit);
    }
    screen(program,target,source) {
      this.use(program,target); this.texture(program,'source',source);
    }
    draw(g,levels,s,colors) {
      if (!this.info.ready) return false;
      const gl=this.gl; this.resize(Number(s.bloomResolution),g.width,g.height); this.mesh(g,levels,s);
      const hole=g.layout==='radial'?Math.max(1,g.hole-Math.max(s.lineWidth,s.baselineWidth)/2):0;
      this.use(this.scene,this.msaa ? {...this.msaa,width:this.canvas.width,height:this.canvas.height}:this.base);
      gl.clearColor(0,0,0,0); gl.clear(gl.COLOR_BUFFER_BIT);
      gl.bindVertexArray(this.vao); gl.bindBuffer(gl.ARRAY_BUFFER,this.buffer);
      gl.bufferData(gl.ARRAY_BUFFER,this.vertices.subarray(0,this.used),gl.DYNAMIC_DRAW);
      const u=this.scene.uniforms;
      gl.uniform2f(u.viewport,g.width,g.height); gl.uniform4f(u.plot,g.x??0,g.span??1,g.cx??0,g.cy??0);
      gl.uniform1i(u.radial,g.layout==='radial'); gl.uniform1i(u.mirror,s.spectrumMirror);
      gl.uniform1f(u.rotation,g.rotation??0); gl.uniform1f(u.hole,hole); gl.uniform1f(u.opacity,s.spectrumOpacity/100);
      const rgb=color=>[1,3,5].map(i=>parseInt(color.slice(i,i+2),16)/255);
      gl.uniform3fv(u.colorA,rgb(colors[0])); gl.uniform3fv(u.colorB,rgb(colors[1]));
      gl.enable(gl.BLEND); gl.blendEquation(gl.MAX);
      gl.drawArrays(gl.TRIANGLES,0,this.used/3); gl.disable(gl.BLEND); gl.blendEquation(gl.FUNC_ADD);
      if (this.msaa) {
        gl.bindFramebuffer(gl.READ_FRAMEBUFFER,this.msaa.fbo); gl.bindFramebuffer(gl.DRAW_FRAMEBUFFER,this.base.fbo);
        gl.blitFramebuffer(0,0,this.canvas.width,this.canvas.height,0,0,this.canvas.width,this.canvas.height,gl.COLOR_BUFFER_BIT,gl.NEAREST);
      }
      this.lastTarget=this.base; this.info.passes=1;
      if (s.bloomStrength>0 && this.used>0) {
        let input=this.base;
        for(let i=0;i<this.down.length;i++) {
          this.screen(this.downsample,this.down[i],input);
          gl.uniform1i(this.downsample.uniforms.decodeInput,i===0);
          gl.drawArrays(gl.TRIANGLES,0,3); input=this.down[i]; this.info.passes++;
        }
        for(let i=this.down.length-2;i>=0;i--) {
          this.screen(this.upsample,this.up[i],input); this.texture(this.upsample,'support',this.down[i],1);
          const spacing=Math.max(g.width/this.down[i].width,g.height/this.down[i].height);
          gl.uniform1f(this.upsample.uniforms.scatter,s.bloomRadius/(s.bloomRadius+spacing*4));
          gl.drawArrays(gl.TRIANGLES,0,3); input=this.up[i]; this.info.passes++;
        }
        this.screen(this.composite,this.final,this.base); this.texture(this.composite,'glow',input,1);
        gl.uniform1f(this.composite.uniforms.strength,s.bloomStrength/100);
        gl.drawArrays(gl.TRIANGLES,0,3); this.lastTarget=this.final; this.info.passes++;
      }
      this.screen(this.copy,null,this.lastTarget); gl.drawArrays(gl.TRIANGLES,0,3); this.info.passes++;
      this.info.vertices=this.used/3;
      return true;
    }
    readPixels() {
      if (!this.info.ready || !this.lastTarget) return {data:new Uint8Array(),width:0,height:0};
      const gl=this.gl,{width,height}=this.lastTarget, raw=new Uint8Array(width*height*4),data=new Uint8Array(raw.length);
      gl.bindFramebuffer(gl.FRAMEBUFFER,this.lastTarget.fbo); gl.readPixels(0,0,width,height,gl.RGBA,gl.UNSIGNED_BYTE,raw);
      for (let y=0;y<height;y++) data.set(raw.subarray(y*width*4,(y+1)*width*4),(height-1-y)*width*4);
      gl.bindFramebuffer(gl.FRAMEBUFFER,null);
      return {data,width,height};
    }
  }
  window.MuseSpectrumGpu=SpectrumGpu;
})();
