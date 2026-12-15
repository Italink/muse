(() => {
  'use strict';

  const BINS = 192;
  const clamp = (x, lo, hi) => Math.max(lo, Math.min(hi, x));
  const vertex = `#version 300 es
    out vec2 uv;
    void main() {
      vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
      uv = vec2(p.x, 1.0 - p.y);
      gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
    }`;

  const fragment = `#version 300 es
    precision highp float;
    uniform sampler2D image;
    uniform sampler2D bands;
    uniform vec4 region;
    uniform vec4 crop;
    uniform vec2 span;
    uniform float seconds;
    uniform float depth;
    uniform float glow;
    uniform float accent;
    uniform vec3 tint;
    uniform bool lightOnly;
    in vec2 uv;
    out vec4 color;

    float noise1(float x) {
      vec2 p = floor(x) + vec2(0.0, 1.0);
      p = fract(p * 0.1031);
      p *= p + 33.33;
      p = fract(p * (p + p));
      float f = fract(x);
      return mix(p.x, p.y, f*f*(3.0-2.0*f));
    }

    vec3 source(vec2 p) {
      if (lightOnly) return vec3(0.0);
      return texture(image, clamp((p - crop.xy) / crop.zw, vec2(0.0), vec2(1.0))).rgb;
    }

    // The existing folds lean east as they approach the cloud bank.
    void main() {
      vec2 p = region.xy + uv * region.zw;
      float y = p.y;
      float bend = 0.014*sin(p.x*18.0 + y*8.0 + seconds*0.33)
                 + 0.007*sin(p.x*30.0 - y*6.3 - seconds*0.42);
      float field = p.x - 0.046*y - 0.048*y*y + bend*smoothstep(0.382,0.535,p.x);
      float cover = smoothstep(0.347, 0.426, field) * (1.0 - smoothstep(0.79, 0.90, field));
      cover *= 1.0 - smoothstep(0.514, 0.572, y);
      cover *= 1.0 - smoothstep(0.178, 0.302, y) * (1.0-smoothstep(0.37, 0.412, field));
      cover *= 1.0 - smoothstep(0.235, 0.352, y) * smoothstep(0.524, 0.648, p.x);
      if (cover <= 0.0001) {
        color = vec4(0.0);
        return;
      }

      float freq = (field - span.x) / span.y;
      cover *= smoothstep(-0.06, 0.004, freq) * (1.0 - smoothstep(0.99, 1.055, freq));
      vec4 band = texture(bands, vec2(freq, 0.5));
      float drift = 0.0055 * sin(seconds*0.43 + field*19.0 + y*1.7);
      float twist = field + drift + 0.004*band.b * (y-0.4);
      float billow = noise1(twist*32.0 + seconds*0.14);
      float fine = noise1(twist*151.0 + billow*0.73);
      float grain = noise1(twist*512.0 + 0.75*fine);
      float fibers = fine * 0.31 + grain * 0.15 + billow * 0.54;
      float opening = smoothstep(0.18, 0.78, 0.61*billow + 0.39*noise1(twist*16.5-seconds*0.095));
      float lift = band.r * 0.53 + band.g * 0.47;
      float edge = band.a * 0.62 + accent * band.r * 0.38;
      float weight = lift + 0.34*edge;
      float pull = depth * weight * (0.73 + fibers*0.33 + opening*0.24);
      float fall = smoothstep(-0.09, 0.32, y);
      float farField = smoothstep(0.44, 0.77, field);
      float stretch = (0.128 + 0.05*farField)*pull;
      vec2 offset = vec2(stretch*0.068 + (billow-0.5)*0.011*lift, stretch) * fall;
      vec3 warped = source(p - offset);
      vec3 original = source(p);

      // Transport radiance from the inner folds, even in a dark video phase.
      float meridian = clamp(field - 0.423, 0.0, 0.46);
      float h = 0.452 - 0.215*(1.0-exp(-meridian*10.0)) - 0.481*meridian;
      h += region.y*0.58*farField;
      float q = y - h + 0.074 + (billow-0.5)*0.078 - stretch*(0.75 + 0.25*fall);
      float sx = 0.443 + meridian * 0.37;
      float sy = 0.438 - 0.234*(1.0-exp(-meridian*7.2)) - meridian*0.24;
      vec3 trace = source(vec2(sx, clamp(sy + q*0.59, 0.005, 0.503)));
      if (lightOnly) trace = vec3(0.24,0.43,0.58);
      float exposure = clamp(0.32 + 0.78*trace.r + 0.37*trace.g, 0.32, 1.0);
      float fringe = (q + (fine-0.5)*0.022) * (q > 0.0 ? 19.0 : 6.9);
      float column = exp(-fringe*fringe);
      float haze = exp(-pow(abs(q+0.045) * 6.0, 2.0));
      float trailing = q + 0.062 - depth*(band.b - lift)*0.135;
      float after = exp(-trailing*trailing*85.0) * band.b;
      float filament = fine * (0.46 + 0.45*grain) + 0.25*fibers;
      float charge = exposure * (weight*column*(0.5+1.36*filament)*(0.47+0.85*opening)
        + haze*0.27*lift + after*(0.12+0.24*billow));
      vec3 gas = mix(vec3(0.09, 1.0, 0.76), vec3(0.34, 0.69, 1.0), farField);
      gas = mix(gas, vec3(0.8, 0.35, 1.0), smoothstep(0.00, 0.20, -q+0.08*(billow-0.5)));
      gas = mix(gas, trace / max(0.18,max(trace.r,max(trace.g,trace.b))), 0.20);
      if (tint.r >= 0.0) gas = mix(tint, vec3(1.0), 0.18*column);
      gas = mix(gas, vec3(0.84, 1.0, 0.98), clamp(0.46*edge + 0.12*charge, 0.0, 0.76));
      vec3 light = gas*charge*(0.43 + 0.68*glow);
      vec3 base = mix(original, warped, min(1.0, 1.5*weight));
      base *= 1.0 + (fibers - 0.5)*weight*0.29 - (1.0-opening)*lift*0.13;
      vec3 outputRGB = base + (1.0-base)*(1.0-exp(-light));
      color = vec4(outputRGB*cover, cover);
    }`;

  function renderer(canvas) {
    const gl = canvas.getContext('webgl2', {alpha: true, antialias: false, depth: false, stencil: false});
    if (!gl) return null;
    const program = gl.createProgram();
    for (const [type, source] of [[gl.VERTEX_SHADER, vertex], [gl.FRAGMENT_SHADER, fragment]]) {
      const shader = gl.createShader(type);
      gl.shaderSource(shader, source);
      gl.compileShader(shader);
      if (!gl.getShaderParameter(shader, gl.COMPILE_STATUS)) throw new Error(gl.getShaderInfoLog(shader));
      gl.attachShader(program, shader);
      gl.deleteShader(shader);
    }
    gl.linkProgram(program);
    if (!gl.getProgramParameter(program, gl.LINK_STATUS)) throw new Error(gl.getProgramInfoLog(program));
    gl.useProgram(program);
    const loc = {};
    for (const name of ['image', 'bands', 'region', 'crop', 'span', 'seconds', 'depth', 'glow', 'accent', 'tint', 'lightOnly']) {
      loc[name] = gl.getUniformLocation(program, name);
    }
    for (const [i, name] of ['image', 'bands'].entries()) {
      gl.activeTexture(gl.TEXTURE0 + i);
      gl.bindTexture(gl.TEXTURE_2D, gl.createTexture());
      for (const key of [gl.TEXTURE_MIN_FILTER, gl.TEXTURE_MAG_FILTER]) gl.texParameteri(gl.TEXTURE_2D, key, gl.LINEAR);
      for (const key of [gl.TEXTURE_WRAP_S, gl.TEXTURE_WRAP_T]) gl.texParameteri(gl.TEXTURE_2D, key, gl.CLAMP_TO_EDGE);
      gl.uniform1i(loc[name], i);
    }
    gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA, BINS, 1, 0, gl.RGBA, gl.UNSIGNED_BYTE, null);
    let lastSource = null;
    let lastStamp = -1;
    let lightOnly = false;
    return (src, stamp, geo, levels, accent, time, settings) => {
      if (gl.isContextLost()) return false;
      if (!lightOnly && (src !== lastSource || stamp !== lastStamp)) {
        gl.activeTexture(gl.TEXTURE0);
        try {
          gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA, gl.RGBA, gl.UNSIGNED_BYTE, src);
        } catch (err) {
          if (err.name !== 'SecurityError') throw err;
          lightOnly = true;
          canvas.style.mixBlendMode = 'screen';
          gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA, 1, 1, 0, gl.RGBA, gl.UNSIGNED_BYTE, null);
        }
        lastSource = src;
        lastStamp = stamp;
      }
      gl.activeTexture(gl.TEXTURE1);
      gl.texSubImage2D(gl.TEXTURE_2D, 0, 0, 0, BINS, 1, gl.RGBA, gl.UNSIGNED_BYTE, levels);
      gl.viewport(0, 0, canvas.width, canvas.height);
      gl.uniform4fv(loc.region, geo.region);
      gl.uniform4fv(loc.crop, src.tagName === 'CANVAS' ? geo.crop : [0, 0, 1, 1]);
      gl.uniform2fv(loc.span, geo.span);
      gl.uniform1f(loc.seconds, time);
      gl.uniform1f(loc.depth, settings.auroraDepth);
      gl.uniform1f(loc.glow, settings.glowStrength);
      gl.uniform1f(loc.accent, accent);
      gl.uniform1i(loc.lightOnly, lightOnly ? 1 : 0);
      if (settings.spectrumColorMode === 'custom') {
        const hex = parseInt(settings.accentColor.slice(1), 16);
        gl.uniform3f(loc.tint, (hex >> 16) / 255, ((hex >> 8) & 255) / 255, (hex & 255) / 255);
      } else if (settings.spectrumColorMode === 'silver') {
        gl.uniform3f(loc.tint, 0.73, 0.87, 1);
      } else {
        gl.uniform3f(loc.tint, -1, -1, -1);
      }
      gl.drawArrays(gl.TRIANGLES, 0, 3);
      return lightOnly ? 'hybrid' : 'webgl2';
    };
  }

  function create(canvas) {
    const fast = new Float32Array(BINS);
    const slow = new Float32Array(BINS);
    const levels = new Uint8Array(BINS * 4);
    let paint = null;
    let fallback = null;
    let error = '';
    let accent = 0;
    let strength = 0;
    let geo;
    let drawn = 0;
    let active = false;
    let mode = 'idle';
    canvas.hidden = true;

    function resize(dpr, anchorX, anchorY) {
      const w = window.innerWidth;
      const h = window.innerHeight;
      const scale = Math.max(w / 3328, h / 1920);
      const sw = 3328 * scale;
      const sh = 1920 * scale;
      const sx = (sw - w)*anchorX;
      const sy = (sh - h)*anchorY;
      const left = Math.max(0, Math.floor(sw*0.34 - sx));
      const right = Math.min(w, Math.ceil(sw*0.94 - sx));
      const height = Math.max(1, Math.min(h, Math.ceil(sh*0.58 - sy)));
      const width = Math.max(1, right-left);
      const end = Math.min(0.823 - 0.37*sy/sh, (w+sx)/sw - 0.022);
      const start = Math.min(0.397, end-0.092);
      geo = {
        region: [(left+sx)/sw, sy/sh, width/sw, height/sh],
        crop: [sx/sw, sy/sh, w/sw, h/sh],
        span: [start, Math.max(0.08, end-start)]
      };
      for (const el of [canvas, fallback].filter(Boolean)) {
        el.style.left = left + 'px';
        el.style.top = '0';
        el.style.width = width + 'px';
        el.style.height = height + 'px';
        el.width = Math.max(1, Math.round(width*dpr));
        el.height = Math.max(1, Math.round(height*dpr));
      }
    }

    function update(values, gain, pulse, releaseMs, dt) {
      const attack = 1 - Math.exp(-dt / 22);
      const release = 1 - Math.exp(-dt / (103 + releaseMs*0.65));
      const delay = 1 - Math.exp(-dt / 148);
      const n = values.length;
      let max = 0;
      for (let i = 0; i < BINS; i++) {
        const pos = i * Math.max(0, n-1) / (BINS-1);
        const j = Math.floor(pos);
        const a = Number(values[j]) || 0;
        const b = Number(values[j+1]) || 0;
        let level = a + (b-a)*(pos-j);
        if (n > BINS) {
          for (let k = j; k < (i+1)*n/BINS; k++) level = Math.max(level, values[k] || 0);
        }
        const target = Math.tanh(Math.max(0, level)*gain*(0.86 + 0.57*i/BINS));
        fast[i] += (target-fast[i]) * (target > fast[i] ? attack : release);
        slow[i] += (fast[i]-slow[i])*delay;
        max = Math.max(max, fast[i], slow[i]);
      }
      strength = max;
      accent = Math.max(pulse, accent*Math.exp(-dt/128));
      for (let i = 0; i < BINS; i++) {
        let narrow = 0;
        let wide = 0;
        for (let j = -6; j <= 6; j++) {
          const v = fast[clamp(i+j, 0, BINS-1)];
          if (Math.abs(j) < 3) narrow += (3-Math.abs(j))*v;
          wide += (7-Math.abs(j))*v;
        }
        levels[i*4] = Math.round(255*narrow/9);
        levels[i*4+1] = Math.round(255*wide/49);
        levels[i*4+2] = Math.round(255*slow[i]);
        levels[i*4+3] = Math.round(255*clamp((narrow/9-slow[i])*1.7, 0, 1));
      }
    }

    function reset() {
      fast.fill(0);
      slow.fill(0);
      levels.fill(0);
      strength = accent = 0;
    }

    function hide() {
      canvas.hidden = true;
      if (fallback) fallback.hidden = true;
      active = false;
    }

    function draw(src, stamp, time, settings) {
      if (!src || strength < 0.004) {
        hide();
        return;
      }
      if (!paint && !error) {
        try {
          paint = renderer(canvas);
          if (!paint) error = 'WebGL2 unavailable';
        } catch (err) {
          error = String(err);
        }
      }
      if (paint) {
        try {
          mode = paint(src, stamp, geo, levels, accent, time, settings);
          if (mode === 'webgl2') {
            canvas.hidden = false;
            if (fallback) fallback.hidden = true;
            active = true;
            drawn++;
            return;
          }
        } catch (err) {
          error = String(err);
          paint = null;
        }
      }
      canvas.hidden = mode !== 'hybrid';
      if (!paint || !mode) mode = 'canvas2d';
      if (!fallback) {
        fallback = document.createElement('canvas');
        fallback.style.cssText = canvas.style.cssText;
        fallback.style.mixBlendMode = 'normal';
        fallback.style.position = 'absolute';
        fallback.style.filter = 'brightness(var(--video-brightness))';
        fallback.width = canvas.width;
        fallback.height = canvas.height;
        canvas.before(fallback);
      }
      fallback.hidden = false;
      warp2d(fallback, src, geo, levels, settings);
      active = true;
      drawn++;
    }

    canvas.addEventListener('webglcontextlost', event => event.preventDefault());
    canvas.addEventListener('webglcontextrestored', () => {
      error = '';
      canvas.style.mixBlendMode = 'normal';
      paint = null;
    });
    function state() {
      return {active, drawn, strength, renderer: mode, error};
    }
    return {resize, draw, hide, reset, update, state};
  }

  // Local file previews may render video while disallowing GPU texture access.
  function warp2d(el, src, geo, levels, settings) {
    const w = el.width;
    const h = el.height;
    const ctx = el.getContext('2d');
    const [x0, y0, wr, hr] = geo.region;
    const [cx, cy, cw, ch] = src.tagName === 'CANVAS' ? geo.crop : [0,0,1,1];
    const iw = src.videoWidth || src.naturalWidth || src.width;
    const ih = src.videoHeight || src.naturalHeight || src.height;
    const sy = (y0-cy)*ih/ch;
    ctx.clearRect(0, 0, w, h);
    ctx.save();
    const slices = Math.min(BINS, w);
    for (let i=0; i<slices; i++) {
      const x = Math.round(i*w/slices);
      const end = Math.round((i+1)*w/slices);
      const u = x0 + wr*x/w;
      const k = clamp(Math.round((u-geo.span[0])/geo.span[1]*(BINS-1)), 0, BINS-1);
      const level = levels[4*k+1]/255;
      if (level < 0.003 || u < 0.412 || u > 0.872) continue;
      const fade = clamp(Math.min((u-0.412)*22,(0.872-u)*16), 0, 1);
      ctx.globalAlpha = fade * Math.min(1,level*1.5);
      ctx.drawImage(src, (u-cx)*iw/cw, sy, wr*(end-x)*iw/(w*cw), hr*ih/(ch*(1+0.55*level*settings.auroraDepth)), x,0,end-x,h);
    }
    ctx.globalCompositeOperation = 'destination-in';
    const mask = ctx.createLinearGradient(0, 0, w*0.23, h);
    mask.addColorStop(0.58,'black');
    mask.addColorStop(0.99,'transparent');
    ctx.fillStyle = mask;
    ctx.fillRect(0,0,w,h);
    ctx.restore();
  }

  window.museNativeAurora = Object.freeze({create});
})();
