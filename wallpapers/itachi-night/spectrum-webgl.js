(() => {
  'use strict';

  window.museItachiPbrShaders = window.museItachiPbrShaders || {};

  const FULLSCREEN_VS = `#version 300 es
precision highp float;
out vec2 vUv;
void main() {
  vec2 p = vec2((gl_VertexID == 1) ? 3.0 : -1.0, (gl_VertexID == 2) ? 3.0 : -1.0);
  gl_Position = vec4(p, 0.0, 1.0);
  vUv = vec2(p.x * 0.5 + 0.5, 0.5 - p.y * 0.5);
}
`;

  const BRIGHT_PASS_FS = `#version 300 es
precision highp float;
in vec2 vUv;
out vec4 fragColor;
uniform sampler2D uScene;
uniform float uThreshold;
void main() {
  vec4 c = texture(uScene, vec2(vUv.x, 1.0 - vUv.y));
  float lum = max(dot(c.rgb, vec3(0.2126, 0.7152, 0.0722)), max(c.r, max(c.g, c.b)) * 0.72);
  float knee = max(0.08, uThreshold * 0.45);
  float soft = clamp((lum - uThreshold + knee) / (2.0 * knee), 0.0, 1.0);
  float contrib = max(lum - uThreshold, 0.0) + soft * soft * knee * 0.45;
  float weight = contrib / max(lum, 0.0001);
  vec3 outRgb = c.rgb * clamp(weight, 0.0, 2.2);
  fragColor = vec4(outRgb, clamp(c.a, 0.0, 1.0));
}
`;

  const KAWASE_BLUR_FS = `#version 300 es
precision highp float;
in vec2 vUv;
out vec4 fragColor;
uniform sampler2D uSrc;
uniform vec2 uTexel;
uniform vec2 uScale;
void main() {
  vec2 uv = vec2(vUv.x, 1.0 - vUv.y);
  vec2 o = uTexel * uScale;
  vec4 sum = texture(uSrc, uv) * 0.25;
  sum += texture(uSrc, uv + vec2( o.x,  o.y)) * 0.1875;
  sum += texture(uSrc, uv + vec2(-o.x,  o.y)) * 0.1875;
  sum += texture(uSrc, uv + vec2( o.x, -o.y)) * 0.1875;
  sum += texture(uSrc, uv + vec2(-o.x, -o.y)) * 0.1875;
  fragColor = sum;
}
`;

  const COMPOSITE_FS = `#version 300 es
precision highp float;
in vec2 vUv;
out vec4 fragColor;
uniform sampler2D uScene;
uniform sampler2D uBloom1;
uniform sampler2D uBloom2;
uniform float uBloomStrength;
uniform float uPresence;
uniform vec2 uRes;

float ign(vec2 px) {
  vec3 m = vec3(0.06711056, 0.00583715, 52.9829189);
  return fract(m.z * fract(dot(px, m.xy)));
}

vec3 acesFilm(vec3 x) {
  const float a = 2.51;
  const float b = 0.03;
  const float c = 2.43;
  const float d = 0.59;
  const float e = 0.14;
  return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
}

vec3 linearToSrgb(vec3 lin) {
  return pow(max(lin, vec3(0.0)), vec3(1.0 / 2.2));
}

void main() {
  vec2 uv = vec2(vUv.x, 1.0 - vUv.y);
  vec4 base = texture(uScene, uv);
  vec4 b1 = texture(uBloom1, uv);
  vec4 b2 = texture(uBloom2, uv);

  // Subtle horizontal anamorphic streak from the wider bloom mip.
  vec2 streakStep = vec2(12.0 / max(1.0, uRes.x), 0.0);
  vec3 streak = (
    texture(uBloom2, clamp(uv - streakStep * 2.0, 0.0, 1.0)).rgb * 0.20 +
    texture(uBloom2, clamp(uv - streakStep,       0.0, 1.0)).rgb * 0.30 +
    texture(uBloom2, clamp(uv + streakStep,       0.0, 1.0)).rgb * 0.30 +
    texture(uBloom2, clamp(uv + streakStep * 2.0, 0.0, 1.0)).rgb * 0.20
  );

  vec3 bloomLin = max((b1.rgb * 0.56 + b2.rgb * 0.42 + streak * 0.16) * uBloomStrength, vec3(0.0));

  // Add linear optical bloom BEFORE filmic tone map + sRGB so halation stays whisper-soft rather than chalky neon.
  float baseA = clamp(base.a, 0.0, 1.0);
  vec3 straightLin = baseA > 0.0005 ? max(base.rgb / baseA, vec3(0.0)) : vec3(0.0);
  vec3 surfLitLin = straightLin + bloomLin * 0.55;
  vec3 surfSrgb = linearToSrgb(acesFilm(surfLitLin * 1.06));
  vec3 surfPremul = surfSrgb * baseA;

  // Outside opaque surfaces, weight optical scatter linearly by HDR bloom energy so subtle halation fades silently.
  float bloomEnergy = max(bloomLin.r, max(bloomLin.g, bloomLin.b));
  vec3 haloStraight = bloomEnergy > 0.0005
    ? linearToSrgb(acesFilm((bloomLin / bloomEnergy) * min(bloomEnergy * 1.15, 1.65)))
    : vec3(0.0);
  float haloA = clamp(bloomEnergy * 0.88, 0.0, 0.72);
  vec3 haloPremul = haloStraight * haloA * (1.0 - baseA * 0.85);

  // Soft outer safety fade so reflections and caustics never clip on canvas bounds.
  float edgeX = smoothstep(0.0, 0.045, vUv.x) * smoothstep(0.0, 0.045, 1.0 - vUv.x);
  float edgeY = smoothstep(0.0, 0.055, vUv.y) * smoothstep(0.0, 0.085, 1.0 - vUv.y);
  float edgeMask = edgeX * edgeY * clamp(uPresence, 0.0, 1.0);

  vec3 combined = clamp(surfPremul + haloPremul, 0.0, 1.0) * edgeMask;
  float outA = clamp(max(baseA, haloA) * edgeMask, 0.0, 1.0);

  // Gentle dither removes 8-bit dark banding while preserving strict premultiplied alpha invariant (rgb <= a).
  float dither = (ign(gl_FragCoord.xy) - 0.5) / 255.0;
  vec3 premul = clamp(combined + dither * step(0.004, outA), 0.0, 1.0);
  float maxCh = max(premul.r, max(premul.g, premul.b));
  outA = clamp(max(outA, maxCh), 0.0, 1.0);
  fragColor = vec4(premul, outA);
}
`;

  function createWebGLSpectrum(canvas) {
    const gl = canvas.getContext('webgl2', {
      alpha: true,
      antialias: false,
      depth: false,
      stencil: false,
      premultipliedAlpha: true,
      preserveDrawingBuffer: true,
      powerPreference: 'high-performance'
    });

    if (!gl) {
      return Object.freeze({
        supported: false,
        hasStyle: () => false,
        resize: () => {},
        clear: () => {},
        render: () => false,
        state: () => ({supported: false, error: 'WebGL2 unavailable'})
      });
    }

    const hasHalfFloat = Boolean(gl.getExtension('EXT_color_buffer_float'));
    const hasFloatLinear = Boolean(gl.getExtension('OES_texture_float_linear'));
    const internalFmt = hasHalfFloat ? gl.RGBA16F : gl.RGBA8;
    const texType = hasHalfFloat ? gl.HALF_FLOAT : gl.UNSIGNED_BYTE;
    const filterMode = (!hasHalfFloat || hasFloatLinear) ? gl.LINEAR : gl.NEAREST;

    let width = 1;
    let height = 1;
    let contextLost = false;
    let lastError = '';
    let activeStyle = '';
    let drawCalls = 0;

    const vao = gl.createVertexArray();
    const compiledStyles = new Map();
    const failedStyles = new Set();

    function compileShader(type, src) {
      const sh = gl.createShader(type);
      gl.shaderSource(sh, src);
      gl.compileShader(sh);
      if (!gl.getShaderParameter(sh, gl.COMPILE_STATUS)) {
        const log = gl.getShaderInfoLog(sh) || 'shader compile error';
        gl.deleteShader(sh);
        throw new Error(log);
      }
      return sh;
    }

    function createProgram(fsSrc) {
      const vs = compileShader(gl.VERTEX_SHADER, FULLSCREEN_VS);
      const fs = compileShader(gl.FRAGMENT_SHADER, fsSrc);
      const prog = gl.createProgram();
      gl.attachShader(prog, vs);
      gl.attachShader(prog, fs);
      gl.linkProgram(prog);
      gl.deleteShader(vs);
      gl.deleteShader(fs);
      if (!gl.getProgramParameter(prog, gl.LINK_STATUS)) {
        const log = gl.getProgramInfoLog(prog) || 'program link error';
        gl.deleteProgram(prog);
        throw new Error(log);
      }
      return prog;
    }

    const brightProg = createProgram(BRIGHT_PASS_FS);
    const blurProg = createProgram(KAWASE_BLUR_FS);
    const compProg = createProgram(COMPOSITE_FS);

    const brightLoc = {
      uScene: gl.getUniformLocation(brightProg, 'uScene'),
      uThreshold: gl.getUniformLocation(brightProg, 'uThreshold')
    };
    const blurLoc = {
      uSrc: gl.getUniformLocation(blurProg, 'uSrc'),
      uTexel: gl.getUniformLocation(blurProg, 'uTexel'),
      uScale: gl.getUniformLocation(blurProg, 'uScale')
    };
    const compLoc = {
      uScene: gl.getUniformLocation(compProg, 'uScene'),
      uBloom1: gl.getUniformLocation(compProg, 'uBloom1'),
      uBloom2: gl.getUniformLocation(compProg, 'uBloom2'),
      uBloomStrength: gl.getUniformLocation(compProg, 'uBloomStrength'),
      uPresence: gl.getUniformLocation(compProg, 'uPresence'),
      uRes: gl.getUniformLocation(compProg, 'uRes')
    };

    // 256x1 RGBA8 spectrum texture: R=height, G=peak, B=rising transient, A=smoothed neighbor average
    const SPEC_BINS = 256;
    const specData = new Uint8Array(SPEC_BINS * 4);
    const specTex = gl.createTexture();
    gl.bindTexture(gl.TEXTURE_2D, specTex);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.LINEAR);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.LINEAR);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
    gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA8, SPEC_BINS, 1, 0, gl.RGBA, gl.UNSIGNED_BYTE, specData);

    function createTarget(w, h) {
      const tex = gl.createTexture();
      gl.bindTexture(gl.TEXTURE_2D, tex);
      gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, filterMode);
      gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, filterMode);
      gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE);
      gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
      gl.texImage2D(gl.TEXTURE_2D, 0, internalFmt, w, h, 0, gl.RGBA, texType, null);
      const fb = gl.createFramebuffer();
      gl.bindFramebuffer(gl.FRAMEBUFFER, fb);
      gl.framebufferTexture2D(gl.FRAMEBUFFER, gl.COLOR_ATTACHMENT0, gl.TEXTURE_2D, tex, 0);
      gl.bindFramebuffer(gl.FRAMEBUFFER, null);
      return {fb, tex, w, h};
    }

    function destroyTarget(t) {
      if (!t) return;
      gl.deleteFramebuffer(t.fb);
      gl.deleteTexture(t.tex);
    }

    let sceneTarget = null;
    let bloomHalfA = null;
    let bloomHalfB = null;
    let bloomQtrA = null;
    let bloomQtrB = null;

    function rebuildTargets(w, h) {
      destroyTarget(sceneTarget);
      destroyTarget(bloomHalfA);
      destroyTarget(bloomHalfB);
      destroyTarget(bloomQtrA);
      destroyTarget(bloomQtrB);

      const hw = Math.max(2, Math.round(w * 0.5));
      const hh = Math.max(2, Math.round(h * 0.5));
      const qw = Math.max(2, Math.round(w * 0.25));
      const qh = Math.max(2, Math.round(h * 0.25));

      sceneTarget = createTarget(w, h);
      bloomHalfA = createTarget(hw, hh);
      bloomHalfB = createTarget(hw, hh);
      bloomQtrA = createTarget(qw, qh);
      bloomQtrB = createTarget(qw, qh);
    }

    function getStyleEntry(styleKey) {
      if (failedStyles.has(styleKey)) return null;
      if (compiledStyles.has(styleKey)) return compiledStyles.get(styleKey);
      const spec = window.museItachiPbrShaders?.[styleKey];
      if (!spec || typeof spec.fragmentSource !== 'string') return null;
      try {
        const prog = createProgram(spec.fragmentSource);
        const entry = {
          prog,
          bloomThreshold: Number.isFinite(spec.bloomThreshold) ? spec.bloomThreshold : 0.62,
          bloomIntensity: Number.isFinite(spec.bloomIntensity) ? spec.bloomIntensity : 0.72,
          loc: {
            uSpecTex: gl.getUniformLocation(prog, 'uSpecTex'),
            uRes: gl.getUniformLocation(prog, 'uRes'),
            uTime: gl.getUniformLocation(prog, 'uTime'),
            uPresence: gl.getUniformLocation(prog, 'uPresence'),
            uAwaken: gl.getUniformLocation(prog, 'uAwaken'),
            uBeat: gl.getUniformLocation(prog, 'uBeat'),
            uEnergy: gl.getUniformLocation(prog, 'uEnergy'),
            uGlow: gl.getUniformLocation(prog, 'uGlow'),
            uBarCount: gl.getUniformLocation(prog, 'uBarCount'),
            uMirror: gl.getUniformLocation(prog, 'uMirror'),
            uPalette: gl.getUniformLocation(prog, 'uPalette'),
            uParticles: gl.getUniformLocation(prog, 'uParticles'),
            uAccent: gl.getUniformLocation(prog, 'uAccent')
          }
        };
        compiledStyles.set(styleKey, entry);
        return entry;
      } catch (err) {
        lastError = `${styleKey}: ${String(err?.message ?? err)}`;
        failedStyles.add(styleKey);
        return null;
      }
    }

    function hasStyle(styleKey) {
      if (contextLost || failedStyles.has(styleKey)) return false;
      return Boolean(window.museItachiPbrShaders?.[styleKey]?.fragmentSource);
    }

    function resize(cw, ch) {
      if (contextLost) return;
      const nw = Math.max(2, Math.round(cw));
      const nh = Math.max(2, Math.round(ch));
      if (nw === width && nh === height && sceneTarget) return;
      width = nw;
      height = nh;
      canvas.width = width;
      canvas.height = height;
      rebuildTargets(width, height);
    }

    function clear() {
      if (contextLost) return;
      gl.bindFramebuffer(gl.FRAMEBUFFER, null);
      gl.viewport(0, 0, width, height);
      gl.clearColor(0, 0, 0, 0);
      gl.clear(gl.COLOR_BUFFER_BIT);
    }

    function uploadSpectrum(heights, peaks, prevHeights, barCount) {
      const n = Math.max(1, barCount);
      for (let i = 0; i < SPEC_BINS; i++) {
        const pos = (i / (SPEC_BINS - 1)) * (n - 1);
        const lo = Math.floor(pos);
        const hi = Math.min(n - 1, lo + 1);
        const frac = pos - lo;

        const hVal = heights[lo] + (heights[hi] - heights[lo]) * frac;
        const pVal = peaks[lo] + (peaks[hi] - peaks[lo]) * frac;
        const prevVal = prevHeights[lo] + (prevHeights[hi] - prevHeights[lo]) * frac;
        const rise = Math.max(0, (hVal - prevVal) * 6.0);

        const hL = heights[Math.max(0, lo - 1)];
        const hR = heights[Math.min(n - 1, hi + 1)];
        const smooth = hL * 0.25 + hVal * 0.50 + hR * 0.25;

        const off = i * 4;
        specData[off] = Math.min(255, Math.max(0, Math.round(hVal * 255)));
        specData[off + 1] = Math.min(255, Math.max(0, Math.round(pVal * 255)));
        specData[off + 2] = Math.min(255, Math.max(0, Math.round(rise * 255)));
        specData[off + 3] = Math.min(255, Math.max(0, Math.round(smooth * 255)));
      }
      gl.activeTexture(gl.TEXTURE0);
      gl.bindTexture(gl.TEXTURE_2D, specTex);
      gl.texSubImage2D(gl.TEXTURE_2D, 0, 0, 0, SPEC_BINS, 1, gl.RGBA, gl.UNSIGNED_BYTE, specData);
    }

    function drawBlurPass(srcTarget, dstTarget, scaleX, scaleY) {
      gl.bindFramebuffer(gl.FRAMEBUFFER, dstTarget.fb);
      gl.viewport(0, 0, dstTarget.w, dstTarget.h);
      gl.useProgram(blurProg);
      gl.activeTexture(gl.TEXTURE0);
      gl.bindTexture(gl.TEXTURE_2D, srcTarget.tex);
      gl.uniform1i(blurLoc.uSrc, 0);
      gl.uniform2f(blurLoc.uTexel, 1 / srcTarget.w, 1 / srcTarget.h);
      gl.uniform2f(blurLoc.uScale, scaleX, scaleY);
      gl.drawArrays(gl.TRIANGLES, 0, 3);
    }

    function render(styleKey, params) {
      if (contextLost || !sceneTarget) return false;
      const entry = getStyleEntry(styleKey);
      if (!entry) return false;

      activeStyle = styleKey;
      uploadSpectrum(params.heights, params.peaks, params.prevHeights, params.barCount);

      gl.bindVertexArray(vao);
      gl.disable(gl.BLEND);

      // 1. Render main PBR / Volumetric shader into linear HDR FBO.
      gl.bindFramebuffer(gl.FRAMEBUFFER, sceneTarget.fb);
      gl.viewport(0, 0, sceneTarget.w, sceneTarget.h);
      gl.clearColor(0, 0, 0, 0);
      gl.clear(gl.COLOR_BUFFER_BIT);
      gl.useProgram(entry.prog);

      gl.activeTexture(gl.TEXTURE0);
      gl.bindTexture(gl.TEXTURE_2D, specTex);
      const L = entry.loc;
      if (L.uSpecTex) gl.uniform1i(L.uSpecTex, 0);
      if (L.uRes) gl.uniform2f(L.uRes, width, height);
      if (L.uTime) gl.uniform1f(L.uTime, params.timeSec);
      if (L.uPresence) gl.uniform1f(L.uPresence, params.presence);
      if (L.uAwaken) gl.uniform1f(L.uAwaken, params.awaken);
      if (L.uBeat) gl.uniform1f(L.uBeat, params.beat);
      if (L.uEnergy) gl.uniform1f(L.uEnergy, params.energy);
      if (L.uGlow) gl.uniform1f(L.uGlow, params.glowStrength);
      if (L.uBarCount) gl.uniform1f(L.uBarCount, params.barCount);
      if (L.uMirror) gl.uniform1i(L.uMirror, params.mirror ? 1 : 0);
      if (L.uPalette) gl.uniform1i(L.uPalette, params.paletteIndex);
      if (L.uParticles) gl.uniform1i(L.uParticles, params.particles ? 1 : 0);
      if (L.uAccent) gl.uniform3f(L.uAccent, params.accentRgb[0] / 255, params.accentRgb[1] / 255, params.accentRgb[2] / 255);
      gl.drawArrays(gl.TRIANGLES, 0, 3);

      // 2. HDR bright-pass extraction into half-res target.
      gl.bindFramebuffer(gl.FRAMEBUFFER, bloomHalfA.fb);
      gl.viewport(0, 0, bloomHalfA.w, bloomHalfA.h);
      gl.useProgram(brightProg);
      gl.activeTexture(gl.TEXTURE0);
      gl.bindTexture(gl.TEXTURE_2D, sceneTarget.tex);
      gl.uniform1i(brightLoc.uScene, 0);
      gl.uniform1f(brightLoc.uThreshold, entry.bloomThreshold);
      gl.drawArrays(gl.TRIANGLES, 0, 3);

      // 3. Multi-scale Dual-Kawase optical bloom passes.
      drawBlurPass(bloomHalfA, bloomHalfB, 1.35, 1.35);
      drawBlurPass(bloomHalfB, bloomQtrA, 1.65, 1.65);
      drawBlurPass(bloomQtrA, bloomQtrB, 2.35, 1.95);
      drawBlurPass(bloomQtrB, bloomQtrA, 3.20, 2.40);

      // 4. Composite HDR scene + dual-scale bloom + subtle anamorphic streak + ACES tone map.
      gl.bindFramebuffer(gl.FRAMEBUFFER, null);
      gl.viewport(0, 0, width, height);
      gl.clearColor(0, 0, 0, 0);
      gl.clear(gl.COLOR_BUFFER_BIT);
      gl.useProgram(compProg);

      gl.activeTexture(gl.TEXTURE0);
      gl.bindTexture(gl.TEXTURE_2D, sceneTarget.tex);
      gl.uniform1i(compLoc.uScene, 0);

      gl.activeTexture(gl.TEXTURE1);
      gl.bindTexture(gl.TEXTURE_2D, bloomHalfB.tex);
      gl.uniform1i(compLoc.uBloom1, 1);

      gl.activeTexture(gl.TEXTURE2);
      gl.bindTexture(gl.TEXTURE_2D, bloomQtrA.tex);
      gl.uniform1i(compLoc.uBloom2, 2);

      const bloomScale = Math.max(0, params.glowStrength) * entry.bloomIntensity;
      gl.uniform1f(compLoc.uBloomStrength, bloomScale);
      gl.uniform1f(compLoc.uPresence, params.presence);
      gl.uniform2f(compLoc.uRes, width, height);
      gl.drawArrays(gl.TRIANGLES, 0, 3);

      gl.bindVertexArray(null);
      drawCalls++;
      return true;
    }

    canvas.addEventListener('webglcontextlost', e => {
      e.preventDefault();
      contextLost = true;
    });
    canvas.addEventListener('webglcontextrestored', () => {
      contextLost = false;
      compiledStyles.clear();
      failedStyles.clear();
      rebuildTargets(width, height);
    });

    return Object.freeze({
      supported: true,
      hasStyle,
      resize,
      clear,
      render,
      state() {
        return {
          supported: true,
          halfFloat: hasHalfFloat,
          contextLost,
          activeStyle,
          drawCalls,
          compiled: [...compiledStyles.keys()],
          failed: [...failedStyles],
          lastError
        };
      }
    });
  }

  window.museItachiWebGL = Object.freeze({createWebGLSpectrum});
})();
