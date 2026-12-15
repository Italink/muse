(() => {
  'use strict';

  const N = 256;
  const TW = 384;
  const TH = 192;
  const sat = v => Math.max(0, Math.min(1, v));
  const ease = t => t * t * (3 - 2 * t);
  const mix = (a, b, t) => a + (b - a) * t;
  let grain;

  // A tile of cloudy inclusions, tilted cleavage faces and internal caustics.
  // Build it once; both renderers sample the same optical material.
  function iceGrain() {
    if (grain) return grain;
    let seed = 15971653;
    const lut = Float32Array.from({length: 256 * 256}, () => {
      seed = (Math.imul(1664525, seed) + 1013904223) >>> 0;
      return seed / 4294967296;
    });
    function noise(x, y, nx, ny, planar = false) {
      const u = x * nx, v = y * ny;
      const i = Math.floor(u), j = Math.floor(v);
      const a = ease(u - i), b = ease(v - j);
      const x0 = i & (nx - 1), x1 = (i + 1) & (nx - 1);
      const row = (j & (ny - 1)) << 8, next = ((j + 1) & (ny - 1)) << 8;
      if (planar) {
        const tx = u-i, ty = v-j;
        return tx + ty < 1
          ? lut[row+x0]*(1-tx-ty) + lut[row+x1]*tx + lut[next+x0]*ty
          : lut[next+x1]*(tx+ty-1) + lut[next+x0]*(1-tx) + lut[row+x1]*(1-ty);
      }
      return mix(mix(lut[row+x0], lut[row+x1], a), mix(lut[next+x0], lut[next+x1], a), b);
    }
    const tile = new Uint8Array(TW * TH * 4);
    for (let y = 0; y < TH; y++) {
      for (let x = 0; x < TW; x++) {
        const k = 4 * (y * TW + x);
        const u = x / TW, v = y / TH;
        const mist = noise(u, v, 8, 8)*0.46 + noise(u, v, 16, 16)*0.29 +
          noise(u, v, 32, 32)*0.14 + noise(u, v, 64, 64)*0.07 + noise(u, v, 128, 128)*0.04;
        const p = u + 0.024*(noise(u, v, 4, 4)-0.5) + 0.008*(mist-0.5);
        const q = v + 0.044*(noise(v, u, 8, 4)-0.5) + 0.017*(mist-0.5);
        const a = noise(p+q*0.25, q, 16, 4, true);
        const b = noise(p-q*0.5, q, 8, 8, true);
        const c = noise(p+q*0.25, q, 32, 8, true);
        const prism = a*0.62+b*0.29+c*0.09;
        const cut = Math.abs(0.53-prism);
        const facet = sat(0.5 + 0.22*Math.tanh(36*(prism-0.53)) + (b - a)*0.45);
        const caustic = Math.exp(-28*cut) * (0.35 + 0.65*c) + 0.30*Math.exp(-28*Math.abs(c-0.65));
        tile[k] = Math.round(255*facet);
        tile[k+1] = Math.round(255*mist);
        tile[k+2] = Math.round(255*sat(caustic));
        tile[k+3] = Math.round(255*noise(u+v, v, 128, 64));
      }
    }
    grain = tile;
    return grain;
  }

  // Integrate actual peaks across adjacent frequencies, not across time.
  function spectrum(data, levels, tails) {
    let maxLevel = 0;
    for (let i = 0; i < N; i++) {
      let tight = 0, wide = 0, tip = 0, tail = 0;
      for (let j = -12; j <= 12; j++) {
        const idx = Math.min(N-1, Math.max(0, i+j));
        const z = Math.abs(j);
        const v = levels[idx] || 0;
        if (z < 4) tight += (4-z)*v;
        if (z < 7) tip = Math.max(tip, v * (1 - z*z / 49));
        wide += (13-z)*v;
        tail += (13-z)*(tails[idx] || 0);
      }
      const edge = ease(sat(Math.min(i, N-1-i) / 19));
      const peak = (0.48*tight/16 + 0.38*tip + 0.14*wide/169) * edge;
      maxLevel = Math.max(maxLevel, peak, tail/169);
      data[4*i] = Math.round(255*sat(peak));
      data[4*i+1] = Math.round(255*sat(wide / 169 * edge));
      data[4*i+2] = Math.round(255*sat(tail / 169 * edge));
      data[4*i+3] = Math.round(255*sat((levels[i] || 0) * edge));
    }
    return maxLevel > 0.002;
  }

  const vertex = `#version 300 es
    out vec2 uv;
    void main() {
      vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
      uv = vec2(p.x, 1.0-p.y);
      gl_Position = vec4(p*2.0-1.0, 0.0, 1.0);
    }`;

  const fragment = `#version 300 es
    precision highp float;
    in vec2 uv;
    uniform sampler2D signal;
    uniform sampler2D ice;
    uniform float accent;
    uniform float glow;
    uniform float phase;
    out vec4 color;

    vec4 energy(float u) {
      return texture(signal, vec2(u, 0.5));
    }

    float gaussian(float x) { return exp(-x*x); }

    void main() {
      vec2 p = uv;
      float center = p.x-0.5;
      vec4 cloud = texture(ice, vec2(p.x*1.2, p.y*0.93) + vec2(0.0, phase*0.008));
      float z = 0.795-p.y;
      float x = p.x - z * (center*0.16+0.027*sin(15.0*p.x+0.8)) + (cloud.g-0.5)*0.013;
      vec4 band = energy(x);
      vec4 lhs = energy(x-0.012);
      vec4 rhs = energy(x+0.012);
      float power = 0.62*band.r + 0.21*band.g + 0.085*(lhs.r+rhs.r);
      float level = smoothstep(0.004,0.145,power);
      float height = min(0.728,pow(power,0.90)*(0.655+0.066*accent));
      float fade = smoothstep(0.0,0.10,p.x)*smoothstep(0.0,0.10,1.0-p.x);
      float remnant = pow(band.b,1.4)*gaussian((z-0.024)/(0.068+0.061*band.b));
      if (power < 0.003 && remnant < 0.002) {
        color = vec4(0.0);
        return;
      }

      // A cut of blue ice. Warp the material through the thickness of the
      // crest so it travels with the local frequency and never forms a grid.
      float t = clamp(z/(height+0.073),-0.5,1.25);
      float slope = (rhs.r-lhs.r)*0.64 + (rhs.g-lhs.g)*0.36;
      vec2 lens = vec2(1.03*x+0.029*t*t+0.012*slope,0.50-0.22*z-0.13*t);
      vec4 cut = texture(ice, lens*vec2(0.85,0.85) + vec2(phase*0.003,0.0));
      vec4 grains = texture(ice, lens*vec2(2.3,1.7) + vec2(0.20,0.65));
      vec4 frost = texture(ice, vec2(p.x*3.7+0.085*t, p.y*3.3+0.031*phase));
      float ripple = 0.028*(cut.g-0.5) + 0.062*(cloud.g-0.5) + 0.022*(frost.g-0.5);
      float depth = height-z+ripple*level;
      float lip = smoothstep(-0.034,0.054,depth);
      float underside = 0.111*power + 0.025*band.g + 0.032*(cut.g-0.5)*level;
      float body = lip*smoothstep(-0.034,0.044,z+underside);
      float front = 0.84+0.16*smoothstep(-0.08,0.28,z);
      float edge = gaussian((depth-0.053)/(0.050+0.029*band.g));
      float side = smoothstep(-0.27,0.30,slope+0.28*(cut.r-0.50));
      float face = clamp(0.14+0.68*side+0.71*(cut.r-0.5)+0.21*(grains.r-0.5),0.0,1.0);
      float shaft = (0.69*cut.b+0.24*grains.b+0.07*frost.b) * (0.62+0.54*face);
      float core = (0.22+0.78*power) * level;
      float back = gaussian((z-0.54*height)/(0.10+0.31*height));
      float refraction = (0.15+0.85*face)*(0.35+0.65*front) + 0.30*shaft;
      vec3 glass = mix(vec3(0.21,0.40,0.60),vec3(0.70,0.85,0.92),face);
      float speckle = (frost.g-0.5)*0.28 + (cloud.a-0.5)*0.08;
      glass = mix(glass,vec3(0.89,0.98,1.0),clamp(shaft*0.74+edge*0.16+0.06*accent,0.0,1.0));
      float fog = 0.5 + 0.58*(cloud.g-0.5) + 0.25*(grains.g-0.5);
      float density = body * level * (0.32+0.33*power);
      float specular = core * (0.12*edge*face*face + 0.66*shaft) * body;
      float halo = core * (0.14*back + 0.075*gaussian(depth/0.145));
      float afterglow = remnant*(0.05+0.11*cloud.g);
      vec3 emission = (vec3(0.88,0.97,1.0)*specular + vec3(0.61,0.78,0.96)*halo
        + vec3(0.55,0.79,0.98)*afterglow) * (0.55+0.66*glow);
      float veil = 0.71 + 0.59*fog;
      vec3 rgb = glass*density*(0.68+0.49*refraction+speckle)*veil+emission;
      float alpha = max(density,max(rgb.r,max(rgb.g,rgb.b)));
      float trim = fade*smoothstep(0.0,0.07,p.y)*smoothstep(0.0,0.09,1.0-p.y);
      color = vec4(rgb,alpha)*trim;
    }`;

  function gpu(gl) {
    const program = gl.createProgram();
    for (const [type, source] of [[gl.VERTEX_SHADER,vertex],[gl.FRAGMENT_SHADER,fragment]]) {
      const shader = gl.createShader(type);
      gl.shaderSource(shader, source);
      gl.compileShader(shader);
      if (!gl.getShaderParameter(shader,gl.COMPILE_STATUS)) throw new Error(gl.getShaderInfoLog(shader));
      gl.attachShader(program,shader);
      gl.deleteShader(shader);
    }
    gl.linkProgram(program);
    if (!gl.getProgramParameter(program,gl.LINK_STATUS)) throw new Error(gl.getProgramInfoLog(program));
    gl.useProgram(program);
    for (const [unit,name] of ['signal','ice'].entries()) {
      gl.activeTexture(gl.TEXTURE0+unit);
      gl.bindTexture(gl.TEXTURE_2D,gl.createTexture());
      gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_MIN_FILTER,gl.LINEAR);
      gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_MAG_FILTER,gl.LINEAR);
      gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_WRAP_S,unit ? gl.REPEAT : gl.CLAMP_TO_EDGE);
      gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_WRAP_T,unit ? gl.REPEAT : gl.CLAMP_TO_EDGE);
      gl.texImage2D(gl.TEXTURE_2D,0,gl.RGBA,unit ? TW : N,unit ? TH : 1,0,gl.RGBA,gl.UNSIGNED_BYTE,unit ? iceGrain() : null);
      gl.uniform1i(gl.getUniformLocation(program,name),unit);
    }
    const beat = gl.getUniformLocation(program,'accent');
    const light = gl.getUniformLocation(program,'glow');
    const clock = gl.getUniformLocation(program,'phase');
    gl.activeTexture(gl.TEXTURE0);
    return (w,h,data,accent,glow,time) => {
      gl.viewport(0,0,w,h);
      gl.texSubImage2D(gl.TEXTURE_2D,0,0,0,N,1,gl.RGBA,gl.UNSIGNED_BYTE,data);
      gl.uniform1f(beat,accent);
      gl.uniform1f(light,glow);
      gl.uniform1f(clock,time);
      gl.drawArrays(gl.TRIANGLES,0,3);
    };
  }

  // Software fallback shades a small translucent volume, not a separate symbol.
  function software(ctx) {
    const tile = iceGrain();
    let pixels;
    function at(data, coordinate) {
      const index = sat(coordinate)*(N-1);
      const low = Math.floor(index);
      const a = 4*low;
      const b = Math.min(N*4-4,a+4);
      const t = index-low;
      return (mix(data[a],data[b],t)*0.74 + mix(data[a+1],data[b+1],t)*0.26)/255;
    }
    return (w,h,data,accent,glow,time) => {
      if (!pixels || pixels.width !== w || pixels.height !== h) pixels = ctx.createImageData(w,h);
      const image = pixels.data;
      image.fill(0);
      const drift = time*0.003;
      for (let x=0; x<w; x++) {
        const u = (x+0.5)/w;
        const k = Math.floor(u*N)*4;
        const left = at(data,u-0.012), right = at(data,u+0.012);
        const e = at(data,u)*0.83+(left+right)*0.085;
        const tail = data[k+2]/255;
        if (e<0.003 && tail<0.005) continue;
        const slope = right-left;
        const foot = 0.795;
        const height = Math.pow(e,0.90)*(0.655+0.066*accent);
        const strength = ease(sat((e-0.004)/0.141))*ease(sat(Math.min(u,1-u)*10));
        const tailWidth = 0.068+0.061*tail;
        const residual = Math.pow(tail,1.4)*0.10;
        for (let y=Math.max(0,Math.floor((foot-Math.max(height+0.1,tailWidth*2.4))*h)); y<h; y++) {
          const z = foot-(y+0.5)/h;
          const t = sat(z/(height+0.073));
          const row = Math.floor((0.5-0.22*z-0.13*t)*0.85*TH);
          const column = Math.floor(TW*(1+(1.03*u+0.029*t*t+0.012*slope)*0.85+drift))%TW;
          const j = 4*(row*TW+column);
          const depth = height-z+0.048*(tile[j+1]/255-0.5);
          const face = sat(0.5+1.1*slope+0.83*(tile[j]/255-0.5));
          const caustic = tile[j+2]/255;
          const silver = sat((caustic*0.80+0.07*accent)*(0.65+0.46*glow));
          const underside = 0.111*e+0.025*(data[k+1]/255)+0.032*(tile[j+1]/255-0.5)*strength;
          const mass = ease(sat((depth+0.034)/0.088))*ease(sat((z+underside+0.034)/0.078))*strength;
          const light = residual*Math.exp(-((z-0.024)**2)/(tailWidth*tailWidth));
          const i = 4*(y*w+x);
          image[i] = 64+122*face+144*silver;
          image[i+1] = 106+111*face+122*silver;
          image[i+2] = 145+92*face+97*silver;
          image[i+3] = 255*sat(mass*(0.28+0.31*e+0.43*silver)+light)*ease(sat(Math.min(y+0.5,h-y-0.5)/(h*0.07)));
        }
      }
      ctx.putImageData(pixels,0,0);
    };
  }

  function create(canvas) {
    const data = new Uint8Array(4*N);
    let gl, paint, fallback, softCtx;
    let visible = false;
    function hide() {
      if (!visible) return;
      if (softCtx) softCtx.clearRect(0,0,fallback.width,fallback.height);
      if (gl && !gl.isContextLost()) gl.clear(gl.COLOR_BUFFER_BIT);
      canvas.style.display = 'none';
      if (fallback) fallback.style.display = 'none';
      visible = false;
    }
    function init() {
      try {
        gl = canvas.getContext('webgl2',{alpha:true,antialias:false,depth:false,stencil:false});
        if (gl && !gl.isContextLost()) paint = gpu(gl);
      } catch (err) {
        console.warn('Ice shader unavailable:',String(err));
      }
      if (paint) return;
      if (!fallback) {
        fallback = gl ? document.createElement('canvas') : canvas;
        if (fallback !== canvas) {
          fallback.style.cssText = 'position:fixed;z-index:1;pointer-events:none;display:none';
          canvas.after(fallback);
        }
      }
      softCtx = fallback.getContext('2d');
      paint = software(softCtx);
    }
    canvas.addEventListener('webglcontextlost', event => {
      event.preventDefault();
      hide();
      paint = null;
    });
    canvas.addEventListener('webglcontextrestored', () => {
      hide();
      if (fallback && fallback !== canvas) fallback.remove();
      fallback = null;
      softCtx = null;
      paint = null;
    });
    function draw(levels,tails,accent,glow,geo) {
      if (!spectrum(data,levels,tails)) {
        hide();
        return;
      }
      if (!paint) init();
      const target = fallback || canvas;
      const {dpr,zone,time} = geo;
      // Use the same lyric-relative slot as the classic spectrum in every crop.
      const {x:left,y:top,width:cw,height:ch} = zone;
      const ratio = Math.min(dpr || 1, fallback ? 640/cw : 1.65);
      const bw = Math.max(1,Math.round(cw*ratio)), bh = Math.max(1,Math.round(ch*ratio));
      if (target.width !== bw || target.height !== bh) {
        target.width = bw;
        target.height = bh;
      }
      target.style.left = left+'px';
      target.style.top = top+'px';
      target.style.width = cw+'px';
      target.style.height = ch+'px';
      target.style.display = 'block';
      paint(bw,bh,data,accent,glow,time);
      visible = true;
    }
    return Object.freeze({draw,hide});
  }

  window.museCloudIce = Object.freeze({create});
})();
