(() => {
  'use strict';

  const VS_SRC = `#version 300 es
precision highp float;
out vec2 vUv;
void main() {
  vec2 p = vec2((gl_VertexID == 1) ? 3.0 : -1.0, (gl_VertexID == 2) ? 3.0 : -1.0);
  gl_Position = vec4(p, 0.0, 1.0);
  vUv = vec2(p.x * 0.5 + 0.5, 0.5 - p.y * 0.5);
}
`;

  const FS_SRC = `#version 300 es
precision highp float;

in vec2 vUv;
out vec4 fragColor;

uniform sampler2D uSpecTex;
uniform vec2 uRes;
uniform float uTime;
uniform float uPresence;
uniform float uResting;
uniform float uEnergy;
uniform float uBeat;
uniform float uGlow;
uniform float uSunbeam;
uniform float uBokeh;
uniform int uStyle;       // 0 = iridescent-veil (3D Volumetric Silk), 1 = prism-caustics (Volumetric Aurora Curtain), 2 = sun-rays
uniform int uColorMode;   // 0 = sunlit, 1 = cloud, 2 = custom
uniform int uMirror;
uniform int uShowHalo;
uniform vec3 uAccent;
uniform vec4 uStageBox;   // left, top, width, height in normalized [0..1] screen coords
uniform vec4 uHalos[4];   // x=progress [0..1], y=strength, z=active (>0.5), w=seed
uniform vec2 uSunPos;     // normalized screen coords of sun behind the girl's crown
uniform float uGustPhase;
uniform float uGustStrength;

const float PI = 3.14159265359;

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

// Interleaved Gradient Noise for 10-bit smooth gradients with zero 8-bit banding
float ign(vec2 px) {
  vec3 magic = vec3(0.06711056, 0.00583715, 52.9829189);
  return fract(magic.z * fract(dot(px, magic.xy)));
}

float vnoise(vec2 p) {
  vec2 i = floor(p);
  vec2 f = fract(p);
  vec2 u = f * f * (3.0 - 2.0 * f);
  float a = hash21(i);
  float b = hash21(i + vec2(1.0, 0.0));
  float c = hash21(i + vec2(0.0, 1.0));
  float d = hash21(i + vec2(1.0, 1.0));
  return mix(mix(a, b, u.x), mix(c, d, u.x), u.y);
}

const mat2 ROT_NOISE = mat2(0.80, -0.60, 0.60, 0.80);

float fbm3(vec2 p) {
  float v = 0.0;
  float a = 0.52;
  for (int i = 0; i < 3; i++) {
    v += a * vnoise(p);
    p = ROT_NOISE * p * 2.08 + vec2(5.7, 13.2);
    a *= 0.48;
  }
  return v;
}

// Premultiplied Porter-Duff over compositing
vec4 pmOver(vec4 src, vec4 dst) {
  return src + dst * (1.0 - src.a);
}

// Screen-like luminous optical emission in premultiplied alpha space
vec4 pmLight(vec3 rgb, float screenWeight) {
  vec3 c = max(rgb, vec3(0.0));
  float lum = clamp(dot(c, vec3(0.28, 0.56, 0.16)) * screenWeight, 0.0, 0.88);
  return vec4(c, lum);
}

// Smooth 5-tap Gaussian audio spectrum sampler
float sampleSpecSmooth(float u) {
  float x = clamp(u, 0.0, 1.0);
  float d = 1.0 / 88.0;
  float s = texture(uSpecTex, vec2(x, 0.5)).r * 0.34;
  s += texture(uSpecTex, vec2(clamp(x - d, 0.0, 1.0), 0.5)).r * 0.22;
  s += texture(uSpecTex, vec2(clamp(x + d, 0.0, 1.0), 0.5)).r * 0.22;
  s += texture(uSpecTex, vec2(clamp(x - d * 2.2, 0.0, 1.0), 0.5)).r * 0.11;
  s += texture(uSpecTex, vec2(clamp(x + d * 2.2, 0.0, 1.0), 0.5)).r * 0.11;
  return s;
}

float sampleSpecCrisp(float u) {
  float x = clamp(u, 0.0, 1.0);
  float d = 1.0 / 200.0;
  return texture(uSpecTex, vec2(x, 0.5)).r * 0.56
       + texture(uSpecTex, vec2(clamp(x - d, 0.0, 1.0), 0.5)).r * 0.22
       + texture(uSpecTex, vec2(clamp(x + d, 0.0, 1.0), 0.5)).r * 0.22;
}

// Physical thin-film interference spectral palette tuned for Makoto Shinkai midday summer sky
// Rich sunlit honey-gold, mother-of-pearl coral-apricot, pastel prism lavender, and glacial sky-aqua
vec3 thinFilmPalette(float phase) {
  vec3 w = 0.5 + 0.5 * cos(6.28318 * (phase + vec3(0.00, 0.22, 0.48)));
  vec3 sunGold   = vec3(1.00, 0.85, 0.46);
  vec3 pearlRose = vec3(1.00, 0.74, 0.72);
  vec3 prismLav  = vec3(0.84, 0.80, 1.00);
  vec3 skyAqua   = vec3(0.46, 0.93, 1.00);
  vec3 c = mix(skyAqua, sunGold, w.r);
  c = mix(c, pearlRose, w.g * 0.46);
  c = mix(c, prismLav, w.b * 0.28);
  return mix(c, vec3(1.00, 0.99, 0.94), 0.18);
}

vec3 stylePalette(float u, float phase) {
  if (uColorMode == 1) {
    float t = uMirror == 1 ? abs(u * 2.0 - 1.0) : u;
    return mix(vec3(1.00, 0.995, 0.98), vec3(0.76, 0.94, 1.00), t * 0.55);
  }
  if (uColorMode == 2) {
    vec3 lift = mix(uAccent, vec3(1.0, 0.99, 0.96), 0.46);
    return mix(lift, uAccent, 0.42 + 0.36 * sin(phase * 6.28318));
  }
  return thinFilmPalette(phase);
}

// Sub-pixel sunlight-on-water diamond glint dust twinkling strictly inside bright silk folds
float diamondGlints(vec2 p, float t) {
  vec2 gv = floor(p);
  vec2 fv = fract(p) - 0.5;
  vec2 rnd = hash22(gv);
  vec2 pos = (rnd - 0.5) * 0.72;
  vec2 d = fv - pos;
  float tw = pow(0.5 + 0.5 * sin(t * (2.6 + rnd.x * 3.4) + rnd.y * 40.0), 6.0);
  // Crisp anisotropic 4-point optical star pinprick (sub-pixel fine)
  float core = exp(-dot(d, d) * 140.0);
  float crossH = exp(-abs(d.y) * 58.0 - abs(d.x) * 11.0) * 0.42;
  float crossV = exp(-abs(d.x) * 58.0 - abs(d.y) * 11.0) * 0.32;
  return (core + crossH + crossV) * tw * step(0.42, rnd.x);
}

// Volumetric Mie Tyndall sunbeams from behind the girl's crown + spherical-aberration lens bokeh
vec4 evalSunOpticsPM(vec2 uv) {
  float aspect = uRes.x / max(1.0, uRes.y);
  vec3 emit = vec3(0.0);

  if (uSunbeam > 0.01) {
    vec2 d = (uv - uSunPos) * vec2(aspect, 1.0);
    float dist = length(d);
    float ang = atan(d.y, d.x);

    float dirMask = smoothstep(0.68, 1.52, ang) * (1.0 - smoothstep(2.44, 2.98, ang));
    float radialFade = smoothstep(0.02, 0.26, dist) * exp(-dist * 1.48);

    float t = uTime * 0.14;
    float s1 = 0.5 + 0.5 * sin(ang * 12.0 + t * 1.1 + fbm3(vec2(ang * 2.6, dist * 1.5 - t)) * 2.1);
    float s2 = 0.5 + 0.5 * sin(ang * 22.0 - t * 0.8 + 1.4);
    float shaft = pow(s1 * 0.68 + s2 * 0.32, 2.3);
    float haze = fbm3(vec2(ang * 3.8 - t * 0.5, dist * 2.8 - t * 0.7));
    float rayInt = (shaft * 0.74 + haze * 0.26) * dirMask * radialFade;
    rayInt *= uSunbeam * (0.16 + uEnergy * 0.12 + uBeat * 0.07);

    float crownGlow = exp(-dist * dist * 16.0) * uSunbeam * (0.16 + uEnergy * 0.09);
    vec3 sunTint = mix(vec3(1.00, 0.92, 0.72), vec3(1.00, 0.98, 0.90), smoothstep(0.0, 0.85, dist));
    emit += sunTint * (rayInt + crownGlow);
  }

  if (uBokeh > 0.02) {
    int count = int(clamp(floor(5.0 + uBokeh * 4.0), 4.0, 12.0));
    for (int i = 0; i < 12; i++) {
      if (i >= count) break;
      float fi = float(i);
      float seed = hash21(vec2(fi * 3.17, 9.41));
      float seed2 = hash21(vec2(fi * 7.91, 2.33));
      float lifeT = fract(seed + uTime * (0.017 + seed2 * 0.013));
      float fade = smoothstep(0.0, 0.18, lifeT) * (1.0 - smoothstep(0.76, 1.0, lifeT));

      vec2 startPos = vec2(0.45 + seed * 0.44, 0.08 + seed2 * 0.34);
      vec2 drift = vec2(-0.34, 0.24) * lifeT;
      vec2 sway = vec2(sin(uTime * 0.42 + fi * 2.1), cos(uTime * 0.36 + fi * 1.7)) * 0.014;
      vec2 center = startPos + drift + sway;

      vec2 diff = (uv - center) * vec2(aspect, 1.0);
      float r = length(diff);
      float rad = 0.013 + seed * 0.026;

      if (r < rad * 1.45) {
        float q = r / rad;
        float disc = smoothstep(1.04, 0.86, q);
        float rim = smoothstep(0.60, 0.93, q) * smoothstep(1.05, 0.93, q);
        float softHalo = exp(-q * q * 2.5) * 0.22;
        float bInt = (disc * 0.10 + rim * 0.28 + softHalo) * fade * clamp(uBokeh, 0.0, 1.8) * (0.34 + uEnergy * 0.26);
        vec3 bCol = mix(vec3(1.00, 0.95, 0.80), vec3(0.82, 0.97, 1.00), fract(fi * 0.618));
        float rimR = smoothstep(0.64, 0.96, length((uv - center + vec2(0.0011, -0.0007)) * vec2(aspect, 1.0)) / rad) * smoothstep(1.05, 0.94, q);
        emit += (bCol + vec3(0.16, 0.05, -0.06) * rimR) * bInt;
      }
    }
  }

  return pmLight(emit, 0.72);
}

// Mode 0: 28-Layer 3D Volumetric Gossamer Iridescent Silk-Light Stream (Makoto Shinkai / Apple Silk VFX)
// Sweeps weightlessly from the sunlit wind near the girl's outstretched hand across the lifted left cerulean sky.
// Zero opaque blobs, zero hard edges, zero vector sticks — pure grazing-angle 3D caustic silk folds & prism light.
vec4 evalVolumetricSilkPM(vec2 uv) {
  bool isLandscape = (uRes.x / max(1.0, uRes.y)) >= 1.15;

  // Define sweeping sky corridor: in landscape, spans from left horizon (x=0.0) to just windward of her fingers (x=0.545)
  float xStart = isLandscape ? 0.00 : 0.02;
  float xEnd   = isLandscape ? 0.545 : 0.98;
  float u = (uv.x - xStart) / max(0.01, xEnd - xStart);
  if (u < -0.08 || u > 1.08) return vec4(0.0);

  // Graceful S-curve spine nestled cleanly in the lifted cerulean gallery below the clouds & above the lyrics
  float baseSpineY = isLandscape
    ? (0.548 - 0.018 * sin(u * PI * 1.15) - 0.056 * smoothstep(0.42, 1.0, u) + 0.012 * cos(u * PI * 2.0))
    : (uStageBox.y + uStageBox.w * 0.34 - 0.014 * sin(u * PI));

  float yRel = uv.y - baseSpineY; // negative = up toward clouds, positive = down toward lyrics
  if (abs(yRel) > 0.32) return vec4(0.0);

  // Spatial envelope: whispers into existence windward of her fingers, blooms across the left gallery, feathers cleanly off left
  float xEnv = smoothstep(0.0, 0.14, u) * smoothstep(1.0, 0.68, u);
  float restEnv = smoothstep(0.0, 0.18, u) * smoothstep(0.92, 0.58, u);

  vec4 acc = vec4(0.0);

  // --- Sub-layer A: Beat-triggered 22-degree atmospheric solar prism halo centered in the left sky dome ---
  if (uShowHalo == 1 && uPresence > 0.01) {
    float aspect = uRes.x / max(1.0, uRes.y);
    vec2 hCenter = isLandscape ? vec2(0.220, 0.545) : vec2(0.50, uStageBox.y + uStageBox.w * 0.36);
    vec2 hd = (uv - hCenter) * vec2(aspect, 1.0);
    float hr = length(hd);
    float hang = atan(-hd.y, hd.x);
    float arcMask = smoothstep(-0.40, 0.52, sin(hang)) * (0.62 + 0.38 * smoothstep(-0.6, 0.75, cos(hang)));

    vec3 haloLight = vec3(0.0);
    for (int i = 0; i < 4; i++) {
      vec4 h = uHalos[i];
      if (h.z < 0.5) continue;
      float prog = clamp(h.x, 0.0, 1.0);
      float eased = 1.0 - pow(1.0 - prog, 2.25);
      float rad = 0.055 + eased * 0.21;
      float fade = smoothstep(0.0, 0.15, prog) * pow(1.0 - prog, 1.65) * h.y * uPresence;

      float shimmer = 0.80 + 0.20 * fbm3(vec2(hang * 3.4 + h.w * 7.0, uTime * 0.42));
      float w = 0.0055 + 0.008 * eased;
      float sep = 0.0040 + 0.0036 * eased;

      float rR = exp(-pow((hr - (rad + sep)) / w, 2.0));
      float rG = exp(-pow((hr - rad) / (w * 0.90), 2.0));
      float rB = exp(-pow((hr - (rad - sep)) / w, 2.0));

      vec3 hRGB = vec3(1.00, 0.80, 0.42) * rR * 0.54
                + vec3(1.00, 0.98, 0.92) * rG * 0.56
                + vec3(0.46, 0.92, 1.00) * rB * 0.52;
      if (uColorMode != 0) {
        hRGB = stylePalette(0.5, prog) * (rG * 0.80 + (rR + rB) * 0.24);
      }
      haloLight += hRGB * fade * arcMask * shimmer * 0.85;
    }
    acc = pmOver(pmLight(haloLight, 0.56), acc);
  }

  // Active vs resting silk visibility (idle state keeps a delicate gossamer breeze silk above the clock)
  float vis = max(uPresence, uResting * 0.50);
  if (vis <= 0.004) return acc;

  float t = uTime;
  float windT = t * 0.58;

  float nField = fbm3(vec2(u * 2.5 + windT * 0.72, yRel * 5.0 + windT * 0.14));
  float nFine  = fbm3(vec2(u * 5.6 + windT * 1.15, yRel * 8.8 - windT * 0.22));

  float suBase = clamp((u - 0.06) / 0.76, 0.0, 1.0);
  float specBase = sampleSpecSmooth(suBase) * uPresence;
  float specCrisp = sampleSpecCrisp(suBase) * uPresence;

  // 3D Helical Ribbon Twist along the wind stream — adaptive thickness weaves seamless organza silk with razor caustic folds
  float twistBase = u * 5.0 + windT * 0.92 + (nField - 0.5) * 1.55;
  float halfBand = mix(0.016, 0.038 + specBase * 0.046, uPresence) * (0.45 + 0.55 * xEnv);

  vec3 silkLight = vec3(0.0);
  float silkDensity = 0.0;
  float causticFoldSum = 0.0;

  const int LAYERS = 44;
  float invL = 1.0 / float(LAYERS - 1);
  for (int i = 0; i < LAYERS; i++) {
    float f = float(i) * invL;
    float s = f * 2.0 - 1.0;

    float su = clamp(suBase + s * 0.034, 0.0, 1.0);
    float sp = sampleSpecSmooth(su) * uPresence;

    float phi = twistBase + s * 0.48;
    float foldZ = cos(phi);
    float billow = sin(u * 7.2 + windT * 1.55 + s * 1.75) * (0.006 + sp * 0.018);
    float audioLift = -(sp * (0.054 + 0.024 * cos(s * PI * 0.65))) * (0.35 + 0.65 * xEnv);
    float sheetY = audioLift + s * halfBand * foldZ + 0.34 * sin(s * 2.5 + phi * 1.2) * halfBand + billow + (nField - 0.5) * 0.016;

    float d = abs(yRel - sheetY);

    // Adaptive seamless organza thickness: overlaps smoothly when open, tightens to razor caustic crease when edge-on!
    float localGap = abs(foldZ) * (halfBand * 2.0 * invL);
    float thick = max(0.0022, localGap * 0.92 + sp * 0.0010);
    float core = exp(-pow(d / thick, 2.0));
    float veil = exp(-d / (0.015 + sp * 0.012)) * 0.075;

    float grazing = 1.0 + 1.55 * pow(1.0 - abs(foldZ), 1.4);
    float rimEdge = 0.65 + 1.05 * pow(abs(s), 2.6);

    float w = (core * 0.088 * grazing * rimEdge + veil * 0.052) * (0.42 + 0.88 * sp + uResting * 0.24);

    // Rich Makoto Shinkai thin-film iridescent shift across silk depth & sun-facing twist
    float filmPhase = f * 0.88 + u * 0.48 - t * 0.08 + 0.26 * sin(phi) + (nFine - 0.5) * 0.20;
    vec3 fiberCol = stylePalette(u, filmPhase);

    // Warm sunlit honey-gold kiss on upper/sun-facing silk edges (linking to the golden clouds & girl's hair)
    float sunKiss = smoothstep(0.04, -0.07, yRel) * 0.55 + smoothstep(0.25, 0.92, u) * 0.45;
    if (uColorMode == 0) {
      fiberCol = mix(fiberCol, vec3(1.00, 0.88, 0.56), sunKiss * (0.36 + 0.28 * pow(abs(s), 2.0)));
    }
    fiberCol = mix(fiberCol, vec3(1.00, 0.99, 0.95), clamp(core * (1.0 - abs(foldZ)) * 0.58, 0.0, 0.70));

    silkLight += fiberCol * w;
    silkDensity += core * 0.036 * grazing + veil * 0.020;
    causticFoldSum += core * (1.0 - abs(foldZ)) * 0.048;
  }

  float envMask = mix(restEnv, xEnv, clamp(uPresence, 0.0, 1.0));
  silkLight *= envMask * vis * (0.76 + uGlow * 0.42);
  silkDensity *= envMask * vis;
  causticFoldSum *= envMask * uPresence;

  // Backlit golden-cerulean atmospheric glow strictly hugging the silk itself
  float auraDist = abs(yRel + specBase * 0.036);
  float aura = exp(-pow(auraDist / (0.056 + specBase * 0.036), 2.0)) * xEnv * uPresence * (0.12 + specBase * 0.18);
  vec3 auraCol = mix(vec3(0.52, 0.90, 1.00), vec3(1.00, 0.88, 0.60), 0.42 + 0.42 * smoothstep(0.2, 0.85, u));
  acc = pmOver(pmLight(auraCol * aura * (0.50 + uGlow * 0.36), 0.42), acc);

  // Filmic soft shoulder preserves delicate pearl/gold chromatic saturation instead of blowing out to flat white
  vec3 silkToned = silkLight / (1.0 + silkLight * 0.52);
  if (uColorMode == 0 && uPresence > 0.05) {
    float foldGlow = clamp(causticFoldSum * (0.65 + specCrisp * 1.15), 0.0, 1.0);
    silkToned += vec3(0.24, 0.14, -0.05) * foldGlow * smoothstep(0.01, -0.04, yRel);
    silkToned += vec3(-0.04, 0.08, 0.18) * foldGlow * smoothstep(-0.01, 0.04, yRel);
  }

  // Anisotropic sunlight-on-water micro-diamond glints strictly inside luminous silk folds
  if (uPresence > 0.04 && silkDensity > 0.08) {
    float aspect = uRes.x / max(1.0, uRes.y);
    vec2 spUv = vec2(uv.x * aspect + windT * 0.095, uv.y + windT * 0.018);
    float gl1 = diamondGlints(spUv * 36.0, t);
    float gl2 = diamondGlints(spUv * 58.0 + vec2(17.3, 9.1), t * 1.25);
    float glintMask = smoothstep(0.14, 0.52, silkDensity) * xEnv * uPresence;
    float glintAmt = (gl1 * 0.88 + gl2 * 0.58) * glintMask * (0.45 + specCrisp * 0.85 + uBeat * 0.55);
    silkToned += vec3(1.00, 0.98, 0.90) * glintAmt;
  }

  // Warm-aware premultiplied alpha so sunlit champagne-gold & mother-of-pearl coral stay luminous over B=0.96 cerulean sky
  float silkMaxC = max(silkToned.r, max(silkToned.g, silkToned.b));
  float warmBias = clamp((silkToned.r - silkToned.b) * 1.45, 0.0, 0.55);
  float silkAlpha = clamp(silkMaxC * (0.76 + warmBias * 0.44), 0.0, 0.90);
  acc = pmOver(vec4(silkToned, silkAlpha), acc);

  return acc;
}

// Mode 1: Volumetric Sunlit Aurora Curtain (18-layer refracted atmospheric light-curtain, zero thick borders)
vec4 evalPrismCausticsPM(vec2 uv) {
  vec2 st = (uv - uStageBox.xy) / max(uStageBox.zw, vec2(0.001));
  if (st.x < -0.1 || st.x > 1.1 || st.y < -0.15 || st.y > 1.1) return vec4(0.0);

  float spanX = uStageBox.z > 0.32 ? 0.84 : 0.94;
  float u = (st.x - 0.03) / spanX;
  float xEnv = smoothstep(0.0, 0.12, u) * smoothstep(1.0, 0.88, u);
  float baseY = 0.82;
  float yUp = baseY - st.y;

  vec4 acc = vec4(0.0);

  // Soft whisper-thin horizon light thread
  float visLine = max(uPresence, uResting * 0.75);
  if (visLine > 0.005 && xEnv > 0.001) {
    float hLine = exp(-pow(yUp / 0.0055, 2.0)) * xEnv * visLine;
    vec3 lCol = mix(vec3(0.76, 0.96, 1.00), vec3(1.00, 0.97, 0.84), sin(clamp(u, 0.0, 1.0) * PI));
    acc = pmOver(pmLight(lCol * hLine * 0.78, 0.68), acc);
  }

  if (uPresence <= 0.004 || xEnv <= 0.001) return acc;

  float t = uTime * 0.65;
  float gustD = abs(u - (1.0 - uGustPhase));
  float gust = uShowHalo == 1 ? exp(-(gustD * gustD) / 0.009) * uGustStrength : 0.0;

  // 18-slice volumetric undulating daylight aurora curtain (crisp optical caustics, zero whiteout blowup)
  vec3 curtainLight = vec3(0.0);
  const int SLICES = 18;
  for (int i = 0; i < SLICES; i++) {
    float fi = float(i) / float(SLICES - 1);
    float su = clamp(u + (fi - 0.5) * 0.048, 0.0, 1.0);
    float sp = sampleSpecSmooth(su);
    float spCr = sampleSpecCrisp(su);

    float wave = fbm3(vec2(u * 10.5 + t * 0.78 + fi * 2.2, yUp * 4.2 - t * 0.58));
    float sheetH = (0.036 + sp * 0.36) * pow(xEnv, 0.60) * (0.76 + 0.48 * wave);

    if (yUp >= -0.005) {
      float hFrac = yUp / max(0.02, sheetH);
      // Translucent rising aurora rays: crisp optical shimmer strands with airy fade into cobalt sky
      float vEnv = smoothstep(-0.02, 0.09, hFrac) * exp(-pow(max(0.0, hFrac - 0.16) * 1.55, 2.0));
      float striation = pow(0.5 + 0.5 * sin(u * 92.0 + fi * 4.6 + wave * 6.0 - t * 1.55), 3.2);
      float baseVeil = 0.16 + 0.84 * striation;
      float w = vEnv * baseVeil * (0.032 + 0.052 * spCr) * (1.0 + gust * 0.42);
      vec3 c = stylePalette(u, fi * 0.78 + hFrac * 0.52 + u * 0.35 - t * 0.06);
      c = mix(c, vec3(1.00, 0.94, 0.72), smoothstep(0.18, 0.75, hFrac) * 0.38);
      curtainLight += c * w;
    } else {
      float depth = -yUp;
      float refH = max(0.015, sheetH * 0.28);
      float ripple = 0.5 + 0.5 * sin(u * 30.0 - uTime * 2.6 + depth * 64.0 + fi * 1.5);
      float rMask = smoothstep(refH, 0.0, depth) * ripple * 0.020 * (0.4 + sp);
      curtainLight += stylePalette(u, fi * 0.55 + u * 0.32) * rMask;
    }
  }

  curtainLight *= xEnv * uPresence * (0.82 + uGlow * 0.36);
  vec3 toned = curtainLight / (1.0 + curtainLight * 0.62);
  float cMax = max(toned.r, max(toned.g, toned.b));
  float cWarm = clamp((toned.r - toned.b) * 1.35, 0.0, 0.45);
  acc = pmOver(vec4(toned, clamp(cMax * (0.72 + cWarm * 0.42), 0.0, 0.88)), acc);
  return acc;
}

void main() {
  vec4 opticsPM = evalSunOpticsPM(vUv);
  vec4 specPM = vec4(0.0);
  if (uStyle == 0) {
    specPM = evalVolumetricSilkPM(vUv);
  } else if (uStyle == 1) {
    specPM = evalPrismCausticsPM(vUv);
  }

  vec4 outPM = pmOver(specPM, opticsPM);

  // IGN 10-bit dithering eliminates any 8-bit banding on smooth blue sky gradients
  float dither = (ign(gl_FragCoord.xy) - 0.5) / 255.0;
  float outA = clamp(outPM.a, 0.0, 0.96);
  vec3 outRGB = clamp(outPM.rgb + dither * outA, 0.0, 1.0);
  fragColor = vec4(outRGB, outA);
}
`;

  function createSkyShader(canvas) {
    const gl = canvas.getContext('webgl2', {
      alpha: true,
      antialias: false,
      premultipliedAlpha: true,
      powerPreference: 'high-performance'
    });
    if (!gl) return null;

    function compile(type, src) {
      const sh = gl.createShader(type);
      gl.shaderSource(sh, src);
      gl.compileShader(sh);
      if (!gl.getShaderParameter(sh, gl.COMPILE_STATUS)) {
        const log = gl.getShaderInfoLog(sh) || 'Shader compile error';
        gl.deleteShader(sh);
        throw new Error(log);
      }
      return sh;
    }

    const vs = compile(gl.VERTEX_SHADER, VS_SRC);
    const fs = compile(gl.FRAGMENT_SHADER, FS_SRC);
    const prog = gl.createProgram();
    gl.attachShader(prog, vs);
    gl.attachShader(prog, fs);
    gl.linkProgram(prog);
    if (!gl.getProgramParameter(prog, gl.LINK_STATUS)) {
      throw new Error(gl.getProgramInfoLog(prog) || 'Program link error');
    }
    gl.deleteShader(vs);
    gl.deleteShader(fs);
    gl.useProgram(prog);

    const specTex = gl.createTexture();
    const specBytes = new Uint8Array(256);
    gl.activeTexture(gl.TEXTURE0);
    gl.bindTexture(gl.TEXTURE_2D, specTex);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.LINEAR);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.LINEAR);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
    gl.pixelStorei(gl.UNPACK_ALIGNMENT, 1);
    gl.texImage2D(gl.TEXTURE_2D, 0, gl.R8, 256, 1, 0, gl.RED, gl.UNSIGNED_BYTE, specBytes);

    const loc = name => gl.getUniformLocation(prog, name);
    const U = {
      specTex: loc('uSpecTex'),
      res: loc('uRes'),
      time: loc('uTime'),
      presence: loc('uPresence'),
      resting: loc('uResting'),
      energy: loc('uEnergy'),
      beat: loc('uBeat'),
      glow: loc('uGlow'),
      sunbeam: loc('uSunbeam'),
      bokeh: loc('uBokeh'),
      style: loc('uStyle'),
      colorMode: loc('uColorMode'),
      mirror: loc('uMirror'),
      showHalo: loc('uShowHalo'),
      accent: loc('uAccent'),
      stageBox: loc('uStageBox'),
      halos: loc('uHalos'),
      sunPos: loc('uSunPos'),
      gustPhase: loc('uGustPhase'),
      gustStrength: loc('uGustStrength')
    };
    gl.uniform1i(U.specTex, 0);

    const haloFlat = new Float32Array(16);
    let width = 1;
    let height = 1;
    let framesRendered = 0;

    function resize(maxDpr = 1.5) {
      const dpr = Math.min(window.devicePixelRatio || 1, maxDpr);
      const w = Math.max(1, Math.round(window.innerWidth * dpr));
      const h = Math.max(1, Math.round(window.innerHeight * dpr));
      if (canvas.width !== w || canvas.height !== h) {
        canvas.width = w;
        canvas.height = h;
      }
      width = w;
      height = h;
    }

    function render(params) {
      if (width < 2 || height < 2) return;
      const src = params.heights;
      const n = src.length;
      if (n > 0) {
        for (let i = 0; i < 256; i++) {
          const fi = (i / 255) * (n - 1);
          const lo = Math.floor(fi);
          const hi = Math.min(n - 1, lo + 1);
          const v = src[lo] + (src[hi] - src[lo]) * (fi - lo);
          specBytes[i] = Math.max(0, Math.min(255, Math.round(v * 255)));
        }
      } else {
        specBytes.fill(0);
      }

      gl.viewport(0, 0, width, height);
      gl.clearColor(0, 0, 0, 0);
      gl.clear(gl.COLOR_BUFFER_BIT);
      gl.useProgram(prog);

      gl.activeTexture(gl.TEXTURE0);
      gl.bindTexture(gl.TEXTURE_2D, specTex);
      gl.texSubImage2D(gl.TEXTURE_2D, 0, 0, 0, 256, 1, gl.RED, gl.UNSIGNED_BYTE, specBytes);

      gl.uniform2f(U.res, width, height);
      gl.uniform1f(U.time, params.time);
      gl.uniform1f(U.presence, params.presence);
      gl.uniform1f(U.resting, params.resting);
      gl.uniform1f(U.energy, params.energy);
      gl.uniform1f(U.beat, params.beat);
      gl.uniform1f(U.glow, params.glow);
      gl.uniform1f(U.sunbeam, params.sunbeam);
      gl.uniform1f(U.bokeh, params.bokeh);
      gl.uniform1i(U.style, params.styleIdx);
      gl.uniform1i(U.colorMode, params.colorModeIdx);
      gl.uniform1i(U.mirror, params.mirror ? 1 : 0);
      gl.uniform1i(U.showHalo, params.showHalo ? 1 : 0);
      gl.uniform3f(U.accent, params.accentRgb[0] / 255, params.accentRgb[1] / 255, params.accentRgb[2] / 255);
      gl.uniform4f(U.stageBox, params.stageNorm.left, params.stageNorm.top, params.stageNorm.width, params.stageNorm.height);
      gl.uniform2f(U.sunPos, params.sunPos.x, params.sunPos.y);
      gl.uniform1f(U.gustPhase, params.gustPhase);
      gl.uniform1f(U.gustStrength, params.gustStrength);

      haloFlat.fill(0);
      const hl = params.halos || [];
      for (let i = 0; i < Math.min(4, hl.length); i++) {
        const h = hl[i];
        haloFlat[i * 4] = h.age / Math.max(0.001, h.life);
        haloFlat[i * 4 + 1] = h.strength;
        haloFlat[i * 4 + 2] = 1.0;
        haloFlat[i * 4 + 3] = h.seed || 0;
      }
      gl.uniform4fv(U.halos, haloFlat);

      gl.drawArrays(gl.TRIANGLES, 0, 3);
      framesRendered++;
    }

    function state() {
      return {
        webgl2: true,
        width,
        height,
        framesRendered
      };
    }

    return Object.freeze({resize, render, state});
  }

  window.museSummerShader = Object.freeze({createSkyShader});
})();
