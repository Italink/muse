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
  const flipCopyFragment = `#version 300 es
    precision highp float;
    in vec2 uv;
    uniform sampler2D source;
    uniform float opacity;
    out vec4 result;
    void main() {
      vec4 c = texture(source, vec2(uv.x, 1.0 - uv.y));
      result = c * opacity;
    }`;

  // Volumetric shader for iridescent-veil and prism-caustics widget styles
  const volumetricFragment = `#version 300 es
    precision highp float;
    in vec2 uv;
    out vec4 result;

    uniform sampler2D uSpecTex;
    uniform vec4 uBox;        // x, y, w, h in normalized [0..1] screen coords (top-down)
    uniform vec2 uRes;
    uniform float uTime;
    uniform float uPresence;
    uniform float uEnergy;
    uniform float uBeat;
    uniform float uOpacity;
    uniform int uMode;        // 0 = iridescent-veil, 1 = prism-caustics
    uniform int uPalette;     // 0 = sunlit/preset, 1 = aurora, 2 = crimson-ink, 3 = custom
    uniform int uShowHalo;
    uniform vec3 uAccent;
    uniform vec4 uHalos[4];

    const float PI = 3.14159265359;
    const mat2 ROT = mat2(0.80, -0.60, 0.60, 0.80);

    float hash21(vec2 p) {
      p = fract(p * vec2(234.34, 435.345));
      p += dot(p, p + 34.23);
      return fract(p.x * p.y);
    }
    vec2 hash22(vec2 p) {
      vec3 p3 = fract(vec3(p.xyx) * vec3(0.1031, 0.1030, 0.0973));
      p3 += dot(p3, p3.yzx + 33.33);
      return fract((p3.xx + p3.yz) * p3.zy);
    }
    float vnoise(vec2 p) {
      vec2 i = floor(p);
      vec2 f = fract(p);
      vec2 u = f * f * (3.0 - 2.0 * f);
      return mix(mix(hash21(i), hash21(i + vec2(1.0, 0.0)), u.x),
                 mix(hash21(i + vec2(0.0, 1.0)), hash21(i + vec2(1.0, 1.0)), u.x), u.y);
    }
    float fbm3(vec2 p) {
      float v = 0.0;
      float a = 0.52;
      for (int i = 0; i < 3; i++) {
        v += a * vnoise(p);
        p = ROT * p * 2.08 + vec2(5.7, 13.2);
        a *= 0.48;
      }
      return v;
    }
    float sampleSpecSmooth(float u) {
      float x = clamp(u, 0.0, 1.0);
      float d = 1.0 / 96.0;
      return texture(uSpecTex, vec2(x, 0.5)).r * 0.36
           + texture(uSpecTex, vec2(clamp(x - d, 0.0, 1.0), 0.5)).r * 0.22
           + texture(uSpecTex, vec2(clamp(x + d, 0.0, 1.0), 0.5)).r * 0.22
           + texture(uSpecTex, vec2(clamp(x - d * 2.1, 0.0, 1.0), 0.5)).r * 0.10
           + texture(uSpecTex, vec2(clamp(x + d * 2.1, 0.0, 1.0), 0.5)).r * 0.10;
    }
    vec3 evalPalette(float phase) {
      vec3 w = 0.5 + 0.5 * cos(6.28318 * (phase + vec3(0.00, 0.24, 0.50)));
      if (uPalette == 1) {
        vec3 c = mix(vec3(0.45, 0.96, 0.86), vec3(0.56, 0.72, 1.00), w.r);
        return mix(c, vec3(0.80, 0.62, 1.00), w.b * 0.55);
      }
      if (uPalette == 2) {
        vec3 c = mix(vec3(0.86, 0.90, 0.95), vec3(0.76, 0.18, 0.24), w.g * 0.65);
        return mix(c, vec3(1.00, 0.96, 0.96), w.r * 0.25);
      }
      if (uPalette == 3) {
        vec3 lift = mix(uAccent, vec3(1.0, 0.99, 0.96), 0.45);
        return mix(lift, uAccent, 0.40 + 0.36 * sin(phase * 6.28318));
      }
      vec3 c = mix(vec3(0.46, 0.93, 1.00), vec3(1.00, 0.85, 0.46), w.r);
      c = mix(c, vec3(1.00, 0.74, 0.72), w.g * 0.46);
      c = mix(c, vec3(0.84, 0.80, 1.00), w.b * 0.28);
      return mix(c, vec3(1.00, 0.99, 0.94), 0.16);
    }
    vec4 pmOver(vec4 src, vec4 dst) { return src + dst * (1.0 - src.a); }
    vec4 pmLight(vec3 rgb, float sw) {
      vec3 c = max(rgb, vec3(0.0));
      float a = clamp(dot(c, vec3(0.28, 0.56, 0.16)) * sw, 0.0, 0.92);
      return vec4(c, a);
    }
    float diamondGlint(vec2 p, float t) {
      vec2 gv = floor(p);
      vec2 fv = fract(p) - 0.5;
      vec2 rnd = hash22(gv);
      vec2 d = fv - (rnd - 0.5) * 0.70;
      float tw = pow(0.5 + 0.5 * sin(t * (2.6 + rnd.x * 3.4) + rnd.y * 40.0), 6.0);
      float core = exp(-dot(d, d) * 120.0);
      float ch = exp(-abs(d.y) * 52.0 - abs(d.x) * 10.0) * 0.42;
      float cv = exp(-abs(d.x) * 52.0 - abs(d.y) * 10.0) * 0.32;
      return (core + ch + cv) * tw * step(0.45, rnd.x);
    }
    void main() {
      vec2 screenUv = vec2(uv.x, 1.0 - uv.y);
      vec2 st = (screenUv - uBox.xy) / max(uBox.zw, vec2(0.001));
      if (st.x < -0.15 || st.x > 1.15 || st.y < -0.25 || st.y > 1.25 || uPresence <= 0.002) {
        result = vec4(0.0);
        return;
      }
      float u = clamp(st.x, 0.0, 1.0);
      float xEnv = smoothstep(0.0, 0.12, st.x) * smoothstep(1.0, 0.88, st.x);
      float yEdge = smoothstep(-0.18, 0.06, st.y) * smoothstep(1.18, 0.94, st.y);
      vec4 acc = vec4(0.0);

      if (uMode == 0) {
        // Volumetric 3D silk ribbons + optional 22-degree prism halo
        if (uShowHalo == 1) {
          float boxAspect = (uBox.z * uRes.x) / max(1.0, uBox.w * uRes.y);
          vec2 hd = (st - vec2(0.5, 0.58)) * vec2(boxAspect, 1.0);
          float hr = length(hd);
          vec3 haloRGB = vec3(0.0);
          for (int i = 0; i < 4; i++) {
            vec4 h = uHalos[i];
            if (h.z < 0.5) continue;
            float prog = clamp(h.x, 0.0, 1.0);
            float eased = 1.0 - pow(1.0 - prog, 2.2);
            float rad = 0.12 + eased * 0.48;
            float fade = smoothstep(0.0, 0.16, prog) * pow(1.0 - prog, 1.7) * h.y * uPresence;
            float w = 0.018 + 0.022 * eased;
            float sep = 0.012 + 0.010 * eased;
            float rR = exp(-pow((hr - (rad + sep)) / w, 2.0));
            float rG = exp(-pow((hr - rad) / (w * 0.9), 2.0));
            float rB = exp(-pow((hr - (rad - sep)) / w, 2.0));
            vec3 hc = uPalette == 0
              ? (vec3(1.00, 0.80, 0.42) * rR * 0.55 + vec3(1.00, 0.98, 0.92) * rG * 0.58 + vec3(0.46, 0.92, 1.00) * rB * 0.52)
              : evalPalette(prog) * (rG * 0.80 + (rR + rB) * 0.26);
            haloRGB += hc * fade * 0.82;
          }
          acc = pmOver(pmLight(haloRGB * yEdge, 0.65), acc);
        }

        float spineY = 0.64 - 0.06 * sin(u * PI);
        float yRel = st.y - spineY;
        float t = uTime;
        float windT = t * 0.64;
        float nField = fbm3(vec2(u * 2.8 + windT * 0.72, yRel * 3.8 + windT * 0.14));
        float nFine = fbm3(vec2(u * 5.8 + windT * 1.12, yRel * 6.5 - windT * 0.20));
        float specBase = sampleSpecSmooth(u) * uPresence;
        float twistBase = u * 5.2 + windT * 0.95 + (nField - 0.5) * 1.45;
        float halfBand = (0.055 + specBase * 0.17) * (0.45 + 0.55 * xEnv);

        vec3 silkLight = vec3(0.0);
        float silkDensity = 0.0;
        const int LAYERS = 28;
        float invL = 1.0 / float(LAYERS - 1);
        for (int i = 0; i < LAYERS; i++) {
          float f = float(i) * invL;
          float s = f * 2.0 - 1.0;
          float su = clamp(u + s * 0.036, 0.0, 1.0);
          float sp = sampleSpecSmooth(su) * uPresence;
          float phi = twistBase + s * 0.52;
          float foldZ = cos(phi);
          float billow = sin(u * 7.2 + windT * 1.55 + s * 1.75) * (0.02 + sp * 0.065);
          float audioLift = -(sp * (0.28 + 0.10 * cos(s * PI * 0.65))) * (0.35 + 0.65 * xEnv);
          float sheetY = audioLift + s * halfBand * foldZ + 0.30 * sin(s * 2.4 + phi * 1.2) * halfBand + billow + (nField - 0.5) * 0.045;
          float d = abs(yRel - sheetY);
          float localGap = abs(foldZ) * (halfBand * 2.0 * invL);
          float thick = max(0.011, localGap * 0.95 + sp * 0.008);
          float core = exp(-pow(d / thick, 2.0));
          float veil = exp(-d / (0.065 + sp * 0.05)) * 0.095;
          float grazing = 1.0 + 1.45 * pow(1.0 - abs(foldZ), 1.35);
          float rimEdge = 0.68 + 0.95 * pow(abs(s), 2.4);
          float w = (core * 0.105 * grazing * rimEdge + veil * 0.058) * (0.42 + 0.92 * sp);
          vec3 col = evalPalette(f * 0.85 + u * 0.45 - t * 0.08 + 0.25 * sin(phi) + (nFine - 0.5) * 0.18);
          col = mix(col, vec3(1.00, 0.99, 0.96), clamp(core * (1.0 - abs(foldZ)) * 0.56, 0.0, 0.70));
          silkLight += col * w;
          silkDensity += core * 0.044 * grazing + veil * 0.022;
        }
        silkLight *= xEnv * yEdge * uPresence;
        silkDensity *= xEnv * yEdge * uPresence;
        vec3 toned = silkLight / (1.0 + silkLight * 0.48);
        if (silkDensity > 0.08) {
          vec2 spUv = vec2(st.x * 3.0 + windT * 0.12, st.y + windT * 0.02);
          float gl = diamondGlint(spUv * 12.0, t) * smoothstep(0.12, 0.50, silkDensity);
          toned += vec3(1.00, 0.98, 0.92) * gl * (0.55 + uBeat * 0.55);
        }
        float maxC = max(toned.r, max(toned.g, toned.b));
        float a = clamp(maxC * 0.88, 0.0, 0.94);
        acc = pmOver(vec4(min(toned, vec3(a)), a), acc);
      } else {
        // Volumetric sunlit aurora curtain / prism caustics
        float baseY = 0.82;
        float yUp = baseY - st.y;
        float hLine = exp(-pow(yUp / 0.014, 2.0)) * xEnv * uPresence;
        acc = pmOver(pmLight(evalPalette(u * 0.65) * hLine * 0.85, 0.72), acc);

        vec3 curtain = vec3(0.0);
        float t = uTime * 0.68;
        const int SLICES = 16;
        for (int i = 0; i < SLICES; i++) {
          float fi = float(i) / float(SLICES - 1);
          float su = clamp(u + (fi - 0.5) * 0.048, 0.0, 1.0);
          float sp = sampleSpecSmooth(su) * uPresence;
          float wave = fbm3(vec2(u * 9.5 + t * 0.78 + fi * 2.1, yUp * 3.8 - t * 0.55));
          float sheetH = (0.06 + sp * 0.68) * pow(max(xEnv, 0.001), 0.55) * (0.76 + 0.46 * wave);
          if (yUp >= -0.01) {
            float hFrac = yUp / max(0.03, sheetH);
            float vEnv = smoothstep(-0.02, 0.09, hFrac) * exp(-pow(max(0.0, hFrac - 0.15) * 1.48, 2.0));
            float stria = pow(0.5 + 0.5 * sin(u * 82.0 + fi * 4.4 + wave * 5.8 - t * 1.5), 3.0);
            float w = vEnv * (0.18 + 0.82 * stria) * (0.042 + 0.068 * sp);
            vec3 c = evalPalette(fi * 0.76 + hFrac * 0.52 + u * 0.35 - t * 0.06);
            c = mix(c, vec3(1.00, 0.96, 0.82), smoothstep(0.20, 0.75, hFrac) * 0.35);
            curtain += c * w;
          } else {
            float depth = -yUp;
            float refH = max(0.02, sheetH * 0.28);
            float ripple = 0.5 + 0.5 * sin(u * 28.0 - uTime * 2.6 + depth * 56.0 + fi * 1.5);
            float rMask = smoothstep(refH, 0.0, depth) * ripple * 0.028 * (0.4 + sp);
            curtain += evalPalette(fi * 0.55 + u * 0.32) * rMask;
          }
        }
        curtain *= xEnv * yEdge * uPresence * 1.15;
        vec3 toned = curtain / (1.0 + curtain * 0.55);
        float cMax = max(toned.r, max(toned.g, toned.b));
        float a = clamp(cMax * 0.86, 0.0, 0.92);
        acc = pmOver(vec4(min(toned, vec3(a)), a), acc);
      }

      result = acc * uOpacity;
    }`;

  class SpectrumGpu {
    constructor(canvas, changed) {
      this.canvas=canvas; this.changed=changed;
      this.info={backend:'webgl2',ready:false,lost:false,error:'',renderer:'',hardware:false};
      this.vertices=new Float32Array(4096); this.used=0; this.targets=[];
      this.uploadTex=null; this.specTex=null; this.specBytes=new Uint8Array(256); this.haloFlat=new Float32Array(16);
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
        this.flipCopy=this.program(screenVertex,flipCopyFragment);
        this.volumetric=this.program(screenVertex,volumetricFragment);

        this.uploadTex=gl.createTexture();
        gl.bindTexture(gl.TEXTURE_2D,this.uploadTex);
        gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_MIN_FILTER,gl.LINEAR);
        gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_MAG_FILTER,gl.LINEAR);
        gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_WRAP_S,gl.CLAMP_TO_EDGE);
        gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_WRAP_T,gl.CLAMP_TO_EDGE);

        this.specTex=gl.createTexture();
        gl.bindTexture(gl.TEXTURE_2D,this.specTex);
        gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_MIN_FILTER,gl.LINEAR);
        gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_MAG_FILTER,gl.LINEAR);
        gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_WRAP_S,gl.CLAMP_TO_EDGE);
        gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_WRAP_T,gl.CLAMP_TO_EDGE);
        gl.pixelStorei(gl.UNPACK_ALIGNMENT,1);
        gl.texImage2D(gl.TEXTURE_2D,0,gl.R8,256,1,0,gl.RED,gl.UNSIGNED_BYTE,this.specBytes);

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
    finishBloom(g,s,hasContent) {
      const gl=this.gl;
      this.lastTarget=this.base; this.info.passes=1;
      if (s.bloomStrength>0 && hasContent) {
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
      this.finishBloom(g,s,this.used>0);
      this.info.vertices=this.used/3;
      return true;
    }
    drawCanvasSource(canvas2d,g,s,hasContent) {
      if (!this.info.ready) return false;
      const gl=this.gl; this.resize(Number(s.bloomResolution),g.width,g.height);
      gl.bindTexture(gl.TEXTURE_2D,this.uploadTex);
      gl.pixelStorei(gl.UNPACK_PREMULTIPLY_ALPHA_WEBGL,true);
      gl.texImage2D(gl.TEXTURE_2D,0,gl.RGBA,gl.RGBA,gl.UNSIGNED_BYTE,canvas2d);
      gl.pixelStorei(gl.UNPACK_PREMULTIPLY_ALPHA_WEBGL,false);
      this.use(this.flipCopy,this.base);
      gl.clearColor(0,0,0,0); gl.clear(gl.COLOR_BUFFER_BIT);
      gl.activeTexture(gl.TEXTURE0);
      gl.bindTexture(gl.TEXTURE_2D,this.uploadTex);
      gl.uniform1i(this.flipCopy.uniforms.source,0);
      gl.uniform1f(this.flipCopy.uniforms.opacity,s.spectrumOpacity/100);
      gl.drawArrays(gl.TRIANGLES,0,3);
      this.finishBloom(g,s,hasContent);
      this.info.vertices=3;
      return true;
    }
    drawVolumetric(g,levels,s,extras) {
      if (!this.info.ready) return false;
      const gl=this.gl; this.resize(Number(s.bloomResolution),g.width,g.height);
      const n=levels.length;
      if (n>0 && s.showSpectrum) {
        for (let i=0;i<256;i++) {
          const fi=(i/255)*(n-1), lo=Math.floor(fi), hi=Math.min(n-1,lo+1);
          const v=levels[lo]+(levels[hi]-levels[lo])*(fi-lo);
          this.specBytes[i]=Math.max(0,Math.min(255,Math.round(v*255)));
        }
      } else {
        this.specBytes.fill(0);
      }
      gl.activeTexture(gl.TEXTURE0);
      gl.bindTexture(gl.TEXTURE_2D,this.specTex);
      gl.texSubImage2D(gl.TEXTURE_2D,0,0,0,256,1,gl.RED,gl.UNSIGNED_BYTE,this.specBytes);

      this.use(this.volumetric,this.base);
      gl.clearColor(0,0,0,0); gl.clear(gl.COLOR_BUFFER_BIT);
      const u=this.volumetric.uniforms;
      gl.uniform1i(u.uSpecTex,0);
      gl.uniform4f(u.uBox,g.boxX/Math.max(1,g.width),g.boxY/Math.max(1,g.height),
        g.boxW/Math.max(1,g.width),g.boxH/Math.max(1,g.height));
      gl.uniform2f(u.uRes,this.canvas.width,this.canvas.height);
      gl.uniform1f(u.uTime,extras.time||0);
      gl.uniform1f(u.uPresence,s.showSpectrum?extras.presence:0);
      gl.uniform1f(u.uEnergy,extras.energy||0);
      gl.uniform1f(u.uBeat,extras.beat||0);
      gl.uniform1f(u.uOpacity,s.spectrumOpacity/100);
      gl.uniform1i(u.uMode,s.visualStyle==='prism-caustics'?1:0);
      const palMap={preset:0,sunlit:0,aurora:1,'crimson-ink':2,custom:3};
      gl.uniform1i(u.uPalette,palMap[s.stylePalette]??0);
      gl.uniform1i(u.uShowHalo,s.solarHalo?1:0);
      const accHex=s.styleAccentColor||'#7CF3D6';
      const acc=[1,3,5].map(i=>parseInt(accHex.slice(i,i+2),16)/255);
      gl.uniform3fv(u.uAccent,acc);
      this.haloFlat.fill(0);
      const hl=extras.halos||[];
      for(let i=0;i<Math.min(4,hl.length);i++) {
        this.haloFlat[i*4]=hl[i].age/Math.max(0.001,hl[i].life);
        this.haloFlat[i*4+1]=hl[i].strength;
        this.haloFlat[i*4+2]=1.0;
        this.haloFlat[i*4+3]=hl[i].seed||0;
      }
      gl.uniform4fv(u['uHalos[0]']??u.uHalos,this.haloFlat);
      gl.drawArrays(gl.TRIANGLES,0,3);
      this.finishBloom(g,s,s.showSpectrum && extras.presence>0.004);
      this.info.vertices=3;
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
