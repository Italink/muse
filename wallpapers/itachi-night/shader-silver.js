(() => {
  'use strict';

  window.museItachiPbrShaders = window.museItachiPbrShaders || {};

  const fragmentSource = `#version 300 es
precision highp float;

in vec2 vUv;
out vec4 fragColor;

uniform sampler2D uSpecTex;
uniform vec2 uRes;
uniform float uTime;
uniform float uPresence;
uniform float uAwaken;
uniform float uBeat;
uniform float uEnergy;
uniform float uGlow;
uniform float uBarCount;
uniform int uMirror;
uniform int uPalette;
uniform int uParticles;
uniform vec3 uAccent;

const float PI = 3.14159265;
const float HALF_PI = 1.57079633;
const float HORIZON_Y = 0.685;
const float PAD_X = 0.036;
const float SPAN_X = 0.928;
const float MAX_RISE = 0.425;

const vec3 MONO_SHADOW = vec3(0.76, 0.81, 0.89);
const vec3 MONO_MID = vec3(0.89, 0.92, 0.97);
const vec3 MONO_TIP = vec3(0.95, 0.97, 1.00);
const vec3 CAUSTIC_COOL = vec3(0.82, 0.89, 0.99);
const vec3 OXBLOOD = vec3(0.42, 0.014, 0.020);
const vec3 CRIMSON_TIP = vec3(0.90, 0.068, 0.088);

float hash11(float p) {
  p = fract(p * 0.1031);
  p *= p + 33.33;
  p *= p + p;
  return fract(p);
}

float hash21(vec2 p) {
  vec3 p3 = fract(vec3(p.xyx) * 0.1031);
  p3 += dot(p3, p3.yzx + 33.33);
  return fract((p3.x + p3.y) * p3.z);
}

vec2 hash22(vec2 p) {
  vec3 p3 = fract(vec3(p.xyx) * vec3(0.1031, 0.1030, 0.0973));
  p3 += dot(p3, p3.yzx + 33.33);
  return fract((p3.xx + p3.yz) * p3.zy);
}

// Pool across each filament's exact sub-range of the 256-bin FFT texture.
vec4 sampleFilamentSpec(float idx, float count) {
  float invCount = 1.0 / max(count, 1.0);
  float u0 = idx * invCount;
  float du = invCount;

  vec4 s0 = texture(uSpecTex, vec2(clamp(u0 + du * 0.12, 0.00195, 0.99805), 0.5));
  vec4 s1 = texture(uSpecTex, vec2(clamp(u0 + du * 0.31, 0.00195, 0.99805), 0.5));
  vec4 s2 = texture(uSpecTex, vec2(clamp(u0 + du * 0.50, 0.00195, 0.99805), 0.5));
  vec4 s3 = texture(uSpecTex, vec2(clamp(u0 + du * 0.69, 0.00195, 0.99805), 0.5));
  vec4 s4 = texture(uSpecTex, vec2(clamp(u0 + du * 0.88, 0.00195, 0.99805), 0.5));

  float avgR = s0.r * 0.14 + s1.r * 0.22 + s2.r * 0.28 + s3.r * 0.22 + s4.r * 0.14;
  float maxR = max(max(max(s0.r, s1.r), max(s2.r, s3.r)), s4.r);
  float maxG = max(max(max(s0.g, s1.g), max(s2.g, s3.g)), s4.g);
  float maxB = max(max(max(s0.b, s1.b), max(s2.b, s3.b)), s4.b);
  float avgA = s0.a * 0.14 + s1.a * 0.22 + s2.a * 0.28 + s3.a * 0.22 + s4.a * 0.14;

  return vec4(mix(avgR, maxR, 0.68), maxG, maxB, avgA);
}

float lateralEnvelope(float uCenter) {
  return smoothstep(0.036, 0.098, uCenter) * smoothstep(0.036, 0.098, 1.0 - uCenter);
}

float bassCoreWeight(float uCenter) {
  if (uMirror == 1) {
    float d = (uCenter - 0.5) * 3.2;
    return exp(-d * d);
  }
  float d = clamp((uCenter - PAD_X) / SPAN_X, 0.0, 1.0) * 2.15;
  return exp(-d * d);
}

float shapeHeight(float rawVal, float edgeEnv) {
  float v = clamp(rawVal, 0.0, 1.0);
  return pow(max(v, 0.0001), 1.08) * step(0.0005, v) * (0.28 + 0.72 * edgeEnv);
}

vec3 getAccentLinear() {
  return pow(max(uAccent, vec3(0.0001)), vec3(2.2));
}

// Color tinting discipline for silver-gelatin filaments.
vec3 evalFilamentTint(float relY, float hNorm, float uCenter, float tipFactor) {
  vec3 monoBody = mix(MONO_SHADOW, MONO_MID, smoothstep(0.0, 0.78, relY));
  vec3 monoCol = mix(monoBody, MONO_TIP, tipFactor);

  if (uPalette == 1) {
    return monoCol;
  }

  float coreW = bassCoreWeight(uCenter);
  float rootZone = pow(max(1.0 - relY, 0.0001), 1.95);
  float bassHit = smoothstep(0.42, 0.92, hNorm) * (0.42 + 0.58 * clamp(uBeat, 0.0, 1.0));
  float awaken = clamp(uAwaken, 0.0, 1.0);

  if (uPalette == 2) {
    vec3 crimRoot = OXBLOOD * 1.15;
    vec3 crimMid = mix(MONO_MID * 0.48, CRIMSON_TIP * 0.72, 0.64);
    vec3 crimCrown = mix(CRIMSON_TIP, MONO_TIP, 0.44 - awaken * 0.14);
    vec3 baseCol = mix(crimRoot, crimMid, smoothstep(0.0, 0.80, relY));
    return mix(baseCol, crimCrown, tipFactor);
  }

  if (uPalette == 3) {
    vec3 accLin = getAccentLinear();
    vec3 accRoot = accLin * 0.62;
    vec3 accTip = mix(accLin, MONO_TIP, 0.46);
    float rootMix = clamp(rootZone * (0.42 + 0.34 * coreW + 0.24 * awaken), 0.0, 0.78);
    float tipMix = clamp(tipFactor * (0.24 + 0.28 * coreW + 0.28 * awaken), 0.0, 0.62);
    vec3 col = mix(monoCol, accRoot, rootMix);
    return mix(col, accTip, tipMix);
  }

  // Palette 0 (crimson-silver): 92% pure silver-gelatin monochrome at rest,
  // with subtle deep oxblood halation whisper near the lower-center core on strong bass peaks,
  // intensifying gently along roots and central tips when uAwaken rises.
  float restWhisper = rootZone * coreW * bassHit * 0.28;
  float awakenRoot = rootZone * awaken * (0.30 + 0.42 * coreW);
  float rootCrimson = clamp(restWhisper + awakenRoot, 0.0, 0.72);
  vec3 rootTarget = mix(OXBLOOD * 1.05, OXBLOOD * 1.35, awaken);
  vec3 col = mix(monoCol, rootTarget, rootCrimson);

  float tipCrimson = clamp(tipFactor * awaken * (0.14 + 0.40 * coreW), 0.0, 0.52);
  col = mix(col, mix(MONO_TIP, CRIMSON_TIP, 0.78), tipCrimson);
  return col;
}

vec3 evalTickTint(float uCenter) {
  if (uPalette == 1) {
    return MONO_TIP;
  }
  float coreW = bassCoreWeight(uCenter);
  float awaken = clamp(uAwaken, 0.0, 1.0);
  if (uPalette == 2) {
    return mix(CRIMSON_TIP, MONO_TIP, 0.56 - awaken * 0.12);
  }
  if (uPalette == 3) {
    return mix(MONO_TIP, getAccentLinear(), 0.28 + 0.22 * awaken);
  }
  return mix(MONO_TIP, CRIMSON_TIP, awaken * coreW * 0.34);
}

vec3 evalWaterCausticTint(float uCenter) {
  if (uPalette == 1) {
    return CAUSTIC_COOL;
  }
  float coreW = bassCoreWeight(uCenter);
  float awaken = clamp(uAwaken, 0.0, 1.0);
  if (uPalette == 2) {
    return mix(CAUSTIC_COOL * 0.85, CRIMSON_TIP, 0.28 + awaken * 0.14);
  }
  if (uPalette == 3) {
    return mix(CAUSTIC_COOL, getAccentLinear(), 0.32 + awaken * 0.14);
  }
  return mix(CAUSTIC_COOL, mix(OXBLOOD * 1.5, CRIMSON_TIP, 0.45), awaken * coreW * 0.26);
}

// Exact Euclidean distance to the nearest Voronoi ridge line in screen pixels,
// using the full analytical 2x2 Jacobian jac = (dWx/dx, dWx/dy, dWz/dy) (zero fwidth artifacts).
vec2 voronoiEdgePx(vec2 x, vec3 jac, float phaseT, float seedOffset) {
  vec2 n = floor(x);
  vec2 f = fract(x);

  vec2 mg = vec2(0.0);
  vec2 mr = vec2(0.0);
  float md = 8.0;

  for (int j = -1; j <= 1; j++) {
    for (int i = -1; i <= 1; i++) {
      vec2 g = vec2(float(i), float(j));
      vec2 o = hash22(n + g + vec2(seedOffset, seedOffset * 1.37));
      o = 0.5 + 0.42 * sin(phaseT + 6.2831853 * o);
      vec2 r = g + o - f;
      float d = dot(r, r);
      if (d < md) {
        md = d;
        mr = r;
        mg = g;
      }
    }
  }

  float minPxDist = 32.0;
  float minGrad = 0.05;
  for (int j = -1; j <= 1; j++) {
    for (int i = -1; i <= 1; i++) {
      vec2 g = mg + vec2(float(i), float(j));
      vec2 o = hash22(n + g + vec2(seedOffset, seedOffset * 1.37));
      o = 0.5 + 0.42 * sin(phaseT + 6.2831853 * o);
      vec2 r = g + o - f;
      vec2 diff = r - mr;
      float lenSq = dot(diff, diff);
      if (lenSq > 0.00001) {
        vec2 norm = diff * inversesqrt(lenSq);
        float dWorld = max(dot(0.5 * (mr + r), norm), 0.0);
        float gx = norm.x * jac.x;
        float gy = norm.x * jac.y + norm.y * jac.z;
        float dPerPx = max(length(vec2(gx, gy)), 0.0005);
        float dPx = dWorld / dPerPx;
        if (dPx < minPxDist) {
          minPxDist = dPx;
          minGrad = dPerPx;
        }
      }
    }
  }

  return vec2(minPxDist, minGrad);
}

// Sparse, poetic rising moonlight pinpoint dust motes above active transient peaks.
vec4 evalDustMotes(float glowLift) {
  if (uParticles != 1) {
    return vec4(0.0);
  }

  float cols = 28.0;
  float spanU = (vUv.x - PAD_X) / SPAN_X;
  float baseCol = floor(spanU * cols);
  vec3 premulSum = vec3(0.0);
  float alphaSum = 0.0;

  for (int dc = -1; dc <= 1; dc++) {
    float colIdx = baseCol + float(dc);
    if (colIdx < 0.0 || colIdx >= cols) continue;

    for (int layer = 0; layer < 2; layer++) {
      float fLayer = float(layer);
      float seedBase = colIdx * 19.37 + fLayer * 73.13;
      float period = mix(2.6, 4.1, hash11(seedBase + 1.7));
      float phaseOff = hash11(seedBase + 5.3);
      float cycleTime = uTime / period + phaseOff;
      float cycleId = floor(cycleTime);
      float age = fract(cycleTime);

      // Strict sparsity gate: keep motes poetic and minimal, never noisy snow.
      float spawnRoll = hash21(vec2(colIdx + fLayer * 31.0, cycleId + 11.0));
      if (spawnRoll < 0.62) continue;

      float jitterX = (hash21(vec2(colIdx * 3.1, cycleId * 7.3 + fLayer)) - 0.5) * 0.72;
      float uMoteNorm = clamp((colIdx + 0.5 + jitterX) / cols, 0.01, 0.99);
      float uMote = PAD_X + uMoteNorm * SPAN_X;
      float env = lateralEnvelope(uMote);
      if (env < 0.05) continue;

      vec4 ms = texture(uSpecTex, vec2(uMoteNorm, 0.5));
      float peakE = shapeHeight(ms.g, env);
      float transE = clamp(ms.b, 0.0, 1.0);
      float activeGate = smoothstep(0.18, 0.52, peakE + transE * 0.32);
      if (activeGate < 0.01) continue;

      // Anchor rise smoothly above active peak contour with gentle upward buoyancy.
      float riseSeed = hash21(vec2(colIdx * 5.7, cycleId * 3.9 + fLayer * 13.0));
      float launchH = mix(0.10, 0.30, riseSeed) * (0.55 + 0.45 * clamp(peakE * 1.4, 0.0, 1.0));
      float peakFloor = max(launchH, peakE * MAX_RISE + 0.016);
      float riseDist = mix(0.055, 0.125, hash11(seedBase + cycleId * 2.1));
      float easeAge = 1.0 - pow(max(1.0 - age, 0.0001), 1.75);
      float sway = sin(age * 4.4 + riseSeed * 6.2831853) * 0.0042;

      vec2 motePos = vec2(
        uMote + sway,
        HORIZON_Y - peakFloor - riseDist * easeAge
      );
      if (motePos.y < 0.065 || motePos.y > HORIZON_Y - 0.025) continue;

      vec2 dPxVec = (vUv - motePos) * uRes;
      float rPx = mix(1.15, 1.85, hash11(seedBase + cycleId * 4.9));
      float d2 = dot(dPxVec, dPxVec);
      if (d2 > rPx * rPx * 9.0) continue;

      float lifeEnv = smoothstep(0.0, 0.16, age) * (1.0 - smoothstep(0.42, 1.0, age));
      float glint = exp(-d2 / max(rPx * rPx * 0.44, 0.25));
      float strength = lifeEnv * activeGate * (0.48 + 0.52 * smoothstep(0.05, 0.35, transE)) * env;
      float mAlpha = clamp(glint * strength * 0.52, 0.0, 0.56);
      if (mAlpha < 0.002) continue;

      vec3 mTint = evalTickTint(uMote);
      float mLum = mix(0.42, 0.78, clamp(peakE + transE * 0.45, 0.0, 1.0)) * glowLift;
      premulSum += (mTint * mLum) * mAlpha;
      alphaSum = alphaSum + mAlpha * (1.0 - alphaSum);
    }
  }

  return vec4(premulSum, clamp(alphaSum, 0.0, 0.65));
}

void main() {
  vec2 res = max(uRes, vec2(2.0));
  float pxY = 1.0 / res.y;
  float aspect = res.x / res.y;

  // Map uBarCount (40..256) cleanly into 112..168 ultra-slender precision vertical filaments,
  // guarded by pixel pitch so filaments stay ~2.5-4.5px with crisp breathing gaps.
  float usablePx = max(64.0, res.x * SPAN_X);
  float tBars = clamp((uBarCount - 40.0) / 216.0, 0.0, 1.0);
  float desiredCount = mix(112.0, 168.0, tBars);
  float maxSafeCount = max(64.0, floor(usablePx / 5.2));
  float rawCount = min(desiredCount, maxSafeCount);
  float numFilaments = (uMirror == 1)
    ? max(64.0, floor(rawCount * 0.5) * 2.0)
    : max(64.0, floor(rawCount + 0.5));

  float cellPx = usablePx / numFilaments;
  float dprScale = clamp(res.x / 1000.0, 0.78, 1.55);
  float barPx = clamp(cellPx * 0.48, 2.35 * min(dprScale, 1.0), 4.45 * dprScale);
  barPx = min(barPx, cellPx * 0.54);
  float halfWPx = barPx * 0.5;
  float glowLift = mix(0.90, 1.10, clamp(uGlow / 1.5, 0.0, 1.0));
  float awaken = clamp(uAwaken, 0.0, 1.0);

  vec3 accumPremul = vec3(0.0);
  float accumA = 0.0;

  // -------------------------------------------------------------------------
  // 1. UPPER AIR PLANE: Dust motes, borderless silver-halide filaments, ticks
  // -------------------------------------------------------------------------
  if (vUv.y <= HORIZON_Y + 3.0 * pxY) {
    // Sparse rising moonlight dust motes behind filaments.
    vec4 motes = evalDustMotes(glowLift);
    accumPremul = motes.rgb;
    accumA = motes.a;

    float spanU = (vUv.x - PAD_X) / SPAN_X;
    if (spanU >= 0.0 && spanU < 1.0) {
      float cellPos = spanU * numFilaments;
      float idx = clamp(floor(cellPos), 0.0, numFilaments - 1.0);
      float cellFrac = cellPos - idx;
      float uCenter = PAD_X + ((idx + 0.5) / numFilaments) * SPAN_X;
      float edgeEnv = lateralEnvelope(uCenter);

      vec4 spec = sampleFilamentSpec(idx, numFilaments);
      float hNorm = shapeHeight(spec.r, edgeEnv);
      float pNorm = shapeHeight(spec.g, edgeEnv);
      float pxDistX = abs(cellFrac - 0.5) * cellPx;

      // Borderless solid vertical filament with rounded top cap and cosine cylinder curvature.
      if (hNorm > 0.003 && pxDistX <= halfWPx + 1.25) {
        float barH = hNorm * MAX_RISE;
        float barHPx = max(barH * res.y, 1.2);
        float yFromBasePx = (HORIZON_Y - vUv.y) * res.y;

        if (yFromBasePx >= -1.2 && yFromBasePx <= barHPx + 1.5) {
          float capR = min(halfWPx * 0.85, barHPx * 0.45);
          float qx = pxDistX - (halfWPx - capR);
          float qy = yFromBasePx - (barHPx - capR);
          float topSdf = length(max(vec2(qx, qy), vec2(0.0))) + min(max(qx, qy), 0.0) - capR;
          float baseMask = smoothstep(-0.65, 0.70, yFromBasePx);
          float filCov = (1.0 - smoothstep(-0.55, 0.55, topSdf)) * baseMask;

          if (filCov > 0.001) {
            float relY = clamp(yFromBasePx / max(barHPx, 1.0), 0.0, 1.0);
            float latT = clamp(pxDistX / max(halfWPx, 0.5), 0.0, 1.0);

            // Subtle lateral optical curvature: brightest along center spine, softly darkening at edges.
            float cylShade = 0.58 + 0.42 * cos(latT * HALF_PI);
            float tipAxisFocus = 0.72 + 0.28 * cos(latT * HALF_PI);

            // Silver-halide darkroom exposure: charcoal-slate root -> brushed silver mid -> focused tip gleam.
            float rootLum = mix(0.026, 0.056, hNorm);
            float midLum = mix(0.115, 0.335, pow(max(hNorm, 0.0001), 0.78));
            float bodyCurve = smoothstep(0.0, 0.90, pow(max(relY, 0.0001), 0.88));
            float bodyLum = mix(rootLum, midLum, bodyCurve);

            // Subtle ~2% photographic silver-halide grain.
            float gStatic = hash21(vec2(idx * 1.37 + 3.1, floor(yFromBasePx * 0.55)));
            float gFilm = hash21(floor(gl_FragCoord.xy * 0.75) + vec2(floor(uTime * 24.0) * 1.13, 7.9));
            float halideGrain = 1.0 + ((gStatic * 0.65 + gFilm * 0.35) - 0.5) * 0.044;

            // Focused photographic tip gleam strictly at the very top cap (never along vertical edges).
            float tipSpanPx = clamp(2.8 + barHPx * 0.095, 2.8, 9.5);
            float distFromTopPx = max(0.0, barHPx - yFromBasePx);
            float tipCrown = exp(-pow(max(distFromTopPx / tipSpanPx, 0.0001), 1.65)) * smoothstep(0.45, 0.98, relY);

            float awakenLift = (uPalette == 1) ? (1.0 + awaken * 0.06) : (1.0 + awaken * 0.04);
            float tipTargetLum = mix(0.24, 0.90, pow(max(hNorm, 0.0001), 0.72)) * glowLift * awakenLift
              + spec.b * 0.10 + clamp(uBeat, 0.0, 1.0) * 0.04 * hNorm;
            tipTargetLum = clamp(tipTargetLum, 0.18, 0.96);

            float litBody = bodyLum * cylShade * halideGrain;
            float litTip = max(0.0, tipTargetLum - bodyLum) * tipCrown * tipAxisFocus;
            float totalLum = litBody + litTip;

            vec3 filTint = evalFilamentTint(relY, hNorm, uCenter, tipCrown);
            vec3 filRgb = filTint * totalLum;

            float heightFade = smoothstep(0.003, 0.022, hNorm);
            float rootSeat = mix(0.76, 0.95, smoothstep(0.0, 0.14, relY));
            float filA = clamp(filCov * heightFade * rootSeat, 0.0, 0.96);

            accumPremul = filRgb * filA + accumPremul * (1.0 - filA);
            accumA = filA + accumA * (1.0 - filA);
          }
        }
      }

      // Floating razor-thin silver peak micro-tick matching filament width.
      float sep = pNorm - hNorm;
      if (pNorm > 0.042 && sep > 0.010 && pxDistX <= halfWPx + 1.15) {
        float tickYPx = (HORIZON_Y - pNorm * MAX_RISE) * res.y - 2.6;
        float curYPx = vUv.y * res.y;
        float tickHalfHPx = clamp(0.58 + res.y * 0.0017, 0.65, 1.00);
        float tickHalfWPx = halfWPx * 0.96;

        vec2 td = vec2(pxDistX - tickHalfWPx, abs(curYPx - tickYPx) - tickHalfHPx);
        float tickSdf = length(max(td, vec2(0.0))) + min(max(td.x, td.y), 0.0);
        float tickCov = 1.0 - smoothstep(-0.48, 0.48, tickSdf);

        if (tickCov > 0.001) {
          float sepFade = smoothstep(0.010, 0.040, sep);
          float settleFade = smoothstep(0.042, 0.145, pNorm);
          float latT = clamp(pxDistX / max(tickHalfWPx, 0.5), 0.0, 1.0);
          float tickCyl = 0.74 + 0.26 * cos(latT * HALF_PI);

          float tickLum = mix(0.35, 0.74, clamp(pNorm * 1.12, 0.0, 1.0)) * tickCyl * glowLift;
          vec3 tickRgb = evalTickTint(uCenter) * tickLum;
          float tickA = clamp(tickCov * sepFade * settleFade * mix(0.46, 0.86, clamp(pNorm * 1.15, 0.0, 1.0)), 0.0, 0.88);

          accumPremul = tickRgb * tickA + accumPremul * (1.0 - tickA);
          accumA = tickA + accumA * (1.0 - tickA);
        }
      }
    }
  }

  // -------------------------------------------------------------------------
  // 2. LOWER OBSIDIAN WATER PLANE: Rippled reflection + fine silver caustics
  // -------------------------------------------------------------------------
  if (vUv.y >= HORIZON_Y - 1.5 * pxY && vUv.y <= 0.912) {
    float depth = max(0.0, vUv.y - HORIZON_Y);
    float depthNorm = clamp(depth / 0.215, 0.0, 1.0);
    float waterFade = (1.0 - smoothstep(0.58, 0.96, depthNorm)) * exp(-depthNorm * 2.95);
    float belowSeam = smoothstep(-0.45 * pxY, 1.05 * pxY, vUv.y - HORIZON_Y);

    if (waterFade > 0.002 && belowSeam > 0.001) {
      // Subtle dark-water horizontal ripple distortion growing smoothly with depth.
      float wave1 = sin(depth * 142.0 - uTime * 2.05 + vUv.x * 15.0);
      float wave2 = sin(depth * 255.0 + uTime * 1.38 - vUv.x * 29.0);
      float rippleDisp = (wave1 * 0.62 + wave2 * 0.38) * (0.00035 + depthNorm * 0.0036);
      float rx = clamp(vUv.x + rippleDisp, 0.0, 1.0);
      float rSpanU = (rx - PAD_X) / SPAN_X;

      // Soft rippled mirror reflection (0.55x vertical compression, gently blurred horizontally).
      if (rSpanU >= -0.02 && rSpanU <= 1.02) {
        float rCellPos = rSpanU * numFilaments;
        float centerIdx = floor(rCellPos);
        float reflH = depth / 0.55;
        float sigmaPx = halfWPx * (0.72 + depthNorm * 1.25);
        float invTwoSig2 = 1.0 / max(2.0 * sigmaPx * sigmaPx, 0.25);
        float rippleMod = 0.78 + 0.22 * (0.5 + 0.5 * wave1);

        vec3 reflAccum = vec3(0.0);
        float reflAlpha = 0.0;

        for (int k = -1; k <= 1; k++) {
          float idx = centerIdx + float(k);
          if (idx < 0.0 || idx >= numFilaments) continue;

          float uCenter = PAD_X + ((idx + 0.5) / numFilaments) * SPAN_X;
          float edgeEnv = lateralEnvelope(uCenter);
          vec4 spec = sampleFilamentSpec(idx, numFilaments);
          float hNorm = shapeHeight(spec.r, edgeEnv);
          if (hNorm <= 0.005) continue;

          float barH = hNorm * MAX_RISE;
          float feather = 0.008 + depthNorm * 0.022;
          float vertCov = 1.0 - smoothstep(barH - feather, barH + feather, reflH);
          if (vertCov <= 0.002) continue;

          float dxPx = ((rCellPos - (idx + 0.5)) * cellPx);
          float horizCov = exp(-dxPx * dxPx * invTwoSig2);
          float w = vertCov * horizCov;
          if (w <= 0.002) continue;

          float relY = clamp(reflH / max(barH, 0.001), 0.0, 1.0);
          float refLum = mix(0.075, 0.26, pow(max(relY, 0.0001), 0.75) * pow(max(hNorm, 0.0001), 0.65));
          vec3 refTint = evalFilamentTint(relY * 0.75, hNorm, uCenter, smoothstep(0.75, 1.0, relY) * 0.35);

          // In palette 0 during awakening, let deep oxblood linger softly in the obsidian water reflection.
          if (uPalette == 0 && awaken > 0.01) {
            float coreW = bassCoreWeight(uCenter);
            refTint = mix(refTint, OXBLOOD * 1.25, awaken * (0.24 + 0.36 * coreW) * (1.0 - depthNorm * 0.45));
          }

          float tapA = w * waterFade * belowSeam * rippleMod * mix(0.24, 0.44, hNorm);
          reflAccum += (refTint * refLum) * tapA;
          reflAlpha = reflAlpha + tapA * (1.0 - reflAlpha);
        }

        reflAlpha = clamp(reflAlpha, 0.0, 0.48);
        if (reflAlpha > 0.001) {
          accumPremul += reflAccum;
          accumA = accumA + reflAlpha * (1.0 - accumA);
        }
      }

      // Delicate, ultra-fine perspective-foreshortened cold-silver optical water caustics.
      if (uParticles == 1) {
        float causticIn = smoothstep(0.003, 0.026, depth);
        float causticOut = 1.0 - smoothstep(0.075, 0.205, depth);
        float causticEdgeX = smoothstep(0.045, 0.195, vUv.x) * smoothstep(0.045, 0.195, 1.0 - vUv.x);

        // Broad smooth audio pool so caustics illuminate only beneath active musical regions.
        float cU = clamp((vUv.x - PAD_X) / SPAN_X, 0.0, 1.0);
        float p0 = texture(uSpecTex, vec2(clamp(cU - 0.055, 0.0, 1.0), 0.5)).a;
        float p1 = texture(uSpecTex, vec2(clamp(cU - 0.022, 0.0, 1.0), 0.5)).a;
        float p2 = texture(uSpecTex, vec2(cU, 0.5)).a;
        float p3 = texture(uSpecTex, vec2(clamp(cU + 0.022, 0.0, 1.0), 0.5)).a;
        float p4 = texture(uSpecTex, vec2(clamp(cU + 0.055, 0.0, 1.0), 0.5)).a;
        float localPool = p0 * 0.12 + p1 * 0.22 + p2 * 0.32 + p3 * 0.22 + p4 * 0.12;
        float audioLight = smoothstep(0.025, 0.44, localPool) * (0.42 + 0.58 * clamp(uEnergy * 1.15, 0.0, 1.0));

        float causticMask = causticIn * causticOut * causticOut * causticEdgeX * audioLight * belowSeam;

        if (causticMask > 0.003) {
          // Perspective-foreshortened water plane coordinates (~30% finer than reference).
          float pDepth = depth + 0.068;
          float wz = 0.44 / pDepth;
          float aspectScale = clamp(aspect / 4.5, 0.72, 1.28);
          float xGain = (wz * 4.35 + 2.15) * aspectScale;
          float wx = (vUv.x - 0.5) * xGain;
          vec2 wp = vec2(wx, wz);

          // Full 2x2 screen-to-world Jacobian keeps filaments razor-sharp at every angle & wing.
          float dWxDx = xGain / res.x;
          float dWzDy = -(0.44 / max(pDepth * pDepth, 0.001)) / res.y;
          float dWxDy = (vUv.x - 0.5) * 4.35 * aspectScale * dWzDy;
          vec3 jac = vec3(dWxDx, dWxDy, dWzDy);

          // Dual counter-drifting Voronoi optical interference web.
          vec2 pA = wp + vec2(uTime * 0.055, -uTime * 0.095);
          vec2 pB = wp * 1.38 + vec2(-uTime * 0.042, uTime * 0.072) + vec2(7.3, 13.1);

          vec2 v1 = voronoiEdgePx(pA, jac, uTime * 0.34, 1.0);
          vec2 v2 = voronoiEdgePx(pB, jac * 1.38, uTime * 0.28, 19.0);

          float aa1 = clamp(0.16 / max(v1.y, 0.001), 0.16, 1.0);
          float aa2 = clamp(0.16 / max(v2.y, 0.001), 0.14, 1.0);

          float core1 = exp(-(v1.x * v1.x) / (1.12 * 1.12));
          float core2 = exp(-(v2.x * v2.x) / (1.02 * 1.02));
          float fil1 = (core1 + 0.18 * exp(-v1.x / 2.6)) * aa1;
          float fil2 = (core2 + 0.14 * exp(-v2.x / 2.4)) * aa2;

          // Subtle moonlight wave sheen modulates caustic filaments organically.
          float waveSheen = 0.80 + 0.20 * sin(wp.x * 1.4 - wp.y * 1.8 + uTime * 0.82);
          float nodeGlint = core1 * core2 * aa1 * aa2;
          float causticSignal = (fil1 * 0.62 + fil2 * 0.36 + nodeGlint * 1.05) * waveSheen;

          float causticA = clamp(causticSignal * causticMask * 0.36, 0.0, 0.46);
          if (causticA > 0.0015) {
            float causticLum = mix(0.20, 0.58, clamp(nodeGlint * 1.45 + core1 * 0.24, 0.0, 1.0)) * glowLift;
            vec3 causticRgb = evalWaterCausticTint(vUv.x) * causticLum;
            accumPremul += causticRgb * causticA;
            accumA = accumA + causticA * (1.0 - accumA);
          }
        }
      }
    }
  }

  // -------------------------------------------------------------------------
  // 3. WHISPER-FINE TAPERED WET-HORIZON SHEEN LINE (HORIZON_Y = 0.685)
  // -------------------------------------------------------------------------
  float dHorizPx = abs(vUv.y - HORIZON_Y) * res.y;
  if (dHorizPx < 6.0) {
    float horizTaper = pow(
      max(smoothstep(0.036, 0.165, vUv.x) * smoothstep(0.036, 0.165, 1.0 - vUv.x), 0.0001),
      1.15
    );
    if (horizTaper > 0.002) {
      float hU = clamp((vUv.x - PAD_X) / SPAN_X, 0.0, 1.0);
      float eL = texture(uSpecTex, vec2(clamp(hU - 0.025, 0.0, 1.0), 0.5)).a;
      float eC = texture(uSpecTex, vec2(hU, 0.5)).a;
      float eR = texture(uSpecTex, vec2(clamp(hU + 0.025, 0.0, 1.0), 0.5)).a;
      float localE = eL * 0.25 + eC * 0.50 + eR * 0.25;

      float coreLine = exp(-(dHorizPx * dHorizPx) / 0.82);
      float wetSpread = 0.20 * exp(-(dHorizPx * dHorizPx) / 5.8);
      float shimmer = 0.91 + 0.09 * sin(vUv.x * 54.0 - uTime * 1.35);

      float energyBoost = mix(0.18, 1.0, smoothstep(0.015, 0.42, localE));
      float horizA = clamp((coreLine + wetSpread) * horizTaper * energyBoost * shimmer * 0.38, 0.0, 0.44);

      if (horizA > 0.001) {
        vec3 horizTint = evalWaterCausticTint(vUv.x);
        if (uPalette == 0 && awaken > 0.01) {
          float coreW = bassCoreWeight(vUv.x);
          horizTint = mix(horizTint, mix(MONO_MID, CRIMSON_TIP, 0.55), awaken * coreW * 0.35);
        }
        float horizLum = mix(0.22, 0.48, smoothstep(0.04, 0.50, localE)) * glowLift;
        accumPremul += (horizTint * horizLum) * horizA;
        accumA = accumA + horizA * (1.0 - accumA);
      }
    }
  }

  accumA = clamp(accumA, 0.0, 1.0);
  if (accumA < 0.0006) {
    fragColor = vec4(0.0);
    return;
  }

  fragColor = vec4(max(accumPremul, vec3(0.0)), accumA);
}
`;

  window.museItachiPbrShaders['silver-filament'] = Object.freeze({
    fragmentSource,
    bloomThreshold: 0.72,
    bloomIntensity: 0.52
  });
})();
