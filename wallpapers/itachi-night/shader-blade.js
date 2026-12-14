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
const float HORIZON_Y = 0.685;
const float MAX_BLADE_H = 0.405;
const float X_MIN = 0.045;
const float X_MAX = 0.955;
const float X_SPAN = 0.910;
const float BLADE_FILL = 0.62;

float sq(float x) {
  return x * x;
}

float safePow(float x, float p) {
  return x > 1e-5 ? pow(x, p) : 0.0;
}

float hash12(vec2 p) {
  vec3 p3 = fract(vec3(p.xyx) * 0.1031);
  p3 += dot(p3, p3.yzx + 33.33);
  return fract((p3.x + p3.y) * p3.z);
}

vec2 hash22(vec2 p) {
  vec3 p3 = fract(vec3(p.xyx) * vec3(0.1031, 0.1030, 0.0973));
  p3 += dot(p3, p3.yzx + 33.33);
  return fract((p3.xx + p3.yz) * p3.zy);
}

float computeBladeCount() {
  float mapped = mix(80.0, 116.0, clamp((uBarCount - 40.0) / 216.0, 0.0, 1.0));
  float pitchCap = floor(max(40.0, (uRes.x * X_SPAN) / 5.8));
  float count = clamp(min(mapped, pitchCap), 40.0, 116.0);
  if (uMirror == 1) {
    count = max(40.0, floor(count * 0.5) * 2.0);
  } else {
    count = floor(count + 0.5);
  }
  return count;
}

vec4 sampleBladeSpec(float uCenter, float du) {
  float u0 = clamp(uCenter - du * 0.34, 0.002, 0.998);
  float u1 = clamp(uCenter,             0.002, 0.998);
  float u2 = clamp(uCenter + du * 0.34, 0.002, 0.998);
  vec4 s0 = texture(uSpecTex, vec2(u0, 0.5));
  vec4 s1 = texture(uSpecTex, vec2(u1, 0.5));
  vec4 s2 = texture(uSpecTex, vec2(u2, 0.5));
  float hPeak = max(s1.r, max(s0.r, s2.r));
  float hAvg = s0.r * 0.25 + s1.r * 0.50 + s2.r * 0.25;
  float h = hPeak * 0.62 + hAvg * 0.38;
  float p = max(s1.g, max(s0.g, s2.g));
  float r = max(s1.b, max(s0.b, s2.b));
  float sm = (s0.a + s1.a + s2.a) * (1.0 / 3.0);
  return vec4(h, p, r, sm);
}

float wingEnvelope(float uCenter) {
  float edge = smoothstep(0.0, 0.085, uCenter) * smoothstep(0.0, 0.085, 1.0 - uCenter);
  return 0.22 + 0.78 * edge;
}

float bladeHeightNorm(float rawH, float uCenter) {
  float hCurved = safePow(clamp(rawH, 0.0, 1.0), 1.12);
  float h = hCurved * MAX_BLADE_H * wingEnvelope(uCenter) * (0.94 + 0.06 * clamp(uBeat, 0.0, 1.0));
  return min(h, 0.415);
}

float peakHeightNorm(float rawP, float uCenter) {
  float pCurved = safePow(clamp(rawP, 0.0, 1.0), 1.12);
  float p = pCurved * MAX_BLADE_H * wingEnvelope(uCenter) * (0.94 + 0.06 * clamp(uBeat, 0.0, 1.0));
  return min(p, 0.422);
}

float brushedMicroGrain(float fIdx, float yPx, float bx) {
  float yA = yPx * 0.72;
  float yB = yPx * 1.55;
  float rA = floor(yA);
  float rB = floor(yB);
  float sA = smoothstep(0.0, 1.0, fract(yA));
  float sB = smoothstep(0.0, 1.0, fract(yB));

  float a0 = mix(hash12(vec2(fIdx * 1.13 + 3.1, rA)), hash12(vec2(fIdx * 1.13 + 3.1, rA + 1.0)), sA);
  float a1 = mix(hash12(vec2(fIdx * 1.13 + 9.7, rA)), hash12(vec2(fIdx * 1.13 + 9.7, rA + 1.0)), sA);
  float b0 = mix(hash12(vec2(fIdx * 2.41 + 5.3, rB)), hash12(vec2(fIdx * 2.41 + 5.3, rB + 1.0)), sB);
  float b1 = mix(hash12(vec2(fIdx * 2.41 + 13.9, rB)), hash12(vec2(fIdx * 2.41 + 13.9, rB + 1.0)), sB);

  float gA = mix(a0, a1, bx);
  float gB = mix(b0, b1, bx);
  return (gA * 0.60 + gB * 0.40) - 0.5;
}

float dGGXAniso(vec3 N, vec3 H, vec3 T, vec3 B, float ax, float ay) {
  float NoH = max(dot(N, H), 0.0);
  float ToH = dot(T, H);
  float BoH = dot(B, H);
  float a2 = max(ax * ay, 0.002);
  vec3 v = vec3(ay * ToH, ax * BoH, a2 * NoH);
  float v2 = max(dot(v, v), 1e-5);
  float w2 = a2 / v2;
  return a2 * w2 * w2 * (1.0 / PI);
}

float gSmithGGX(float NoV, float NoL, float rough) {
  float r = rough + 1.0;
  float k = (r * r) * 0.125;
  float gv = NoV / max(NoV * (1.0 - k) + k, 0.001);
  float gl = NoL / max(NoL * (1.0 - k) + k, 0.001);
  return gv * gl;
}

vec3 getAccentLinear() {
  if (uPalette == 3) {
    return pow(max(uAccent, vec3(0.0001)), vec3(2.2));
  }
  return vec3(0.45, 0.012, 0.018);
}

vec3 getAccentHighlight() {
  if (uPalette == 3) {
    vec3 c = pow(max(uAccent, vec3(0.0001)), vec3(2.2));
    return mix(c, vec3(0.92, 0.94, 0.98), 0.24);
  }
  return vec3(0.72, 0.042, 0.048);
}

float voronoiBorder(vec2 x, float t) {
  vec2 n = floor(x);
  vec2 f = fract(x);
  vec2 mg = vec2(0.0);
  vec2 mr = vec2(0.0);
  float md = 8.0;

  for (int j = -1; j <= 1; j++) {
    for (int i = -1; i <= 1; i++) {
      vec2 g = vec2(float(i), float(j));
      vec2 o = hash22(n + g);
      o = 0.5 + 0.42 * sin(t + 6.2831853 * o);
      vec2 r = g + o - f;
      float d = dot(r, r);
      if (d < md) {
        md = d;
        mr = r;
        mg = g;
      }
    }
  }

  md = 8.0;
  for (int j = -1; j <= 1; j++) {
    for (int i = -1; i <= 1; i++) {
      vec2 g = mg + vec2(float(i), float(j));
      vec2 o = hash22(n + g);
      o = 0.5 + 0.42 * sin(t + 6.2831853 * o);
      vec2 r = g + o - f;
      vec2 diff = r - mr;
      if (dot(diff, diff) > 0.0001) {
        md = min(md, dot(0.5 * (mr + r), normalize(diff)));
      }
    }
  }
  return max(md, 0.0);
}

void shadeBladeBody(
  float bx,
  float by,
  float yAbovePx,
  float dTopPx,
  float bladeHPx,
  float fIdx,
  float uCenter,
  vec4 spec,
  float rightNeighborH,
  float glowTrim,
  out vec3 outLin
) {
  const vec3 OBSIDIAN_TINT = vec3(0.84, 0.89, 0.98);
  const vec3 MOON_SILVER = vec3(0.84, 0.90, 0.99);
  const vec3 SATIN_SILVER = vec3(0.92, 0.95, 1.00);

  float aw = (uPalette == 1) ? 0.0 : smoothstep(0.0, 1.0, clamp(uAwaken, 0.0, 1.0));
  float awMonoBreath = (uPalette == 1) ? clamp(uAwaken, 0.0, 1.0) * 0.06 : 0.0;
  vec3 accentLin = getAccentLinear();
  vec3 accentHi = getAccentHighlight();

  float grain = brushedMicroGrain(fIdx, yAbovePx, bx);
  float bladeToneVar = (hash12(vec2(fIdx * 1.73, 19.4)) - 0.5) * 0.003;

  // Gently contoured monolith normal facing upper-right moonlight without bright side outlines.
  vec3 N = normalize(vec3(mix(-0.36, 0.34, bx), mix(0.02, 0.22, by) + grain * 0.075, 0.94));
  vec3 V = vec3(0.0, 0.0, 1.0);
  vec3 L = normalize(vec3(0.68, 0.56, 0.48));
  vec3 H = normalize(L + V);
  vec3 T = normalize(cross(vec3(0.0, 1.0, 0.0), N));
  vec3 B = cross(N, T);

  float NoV = max(dot(N, V), 0.001);
  float NoL = max(dot(N, L), 0.0);
  float VoH = max(dot(V, H), 0.0);

  // Anisotropic brushed anodized-metal GGX roughness (0.36..0.48, satin matte, never chrome).
  float roughBase = clamp(0.41 - by * 0.04 + grain * 0.045, 0.36, 0.48);
  float ax = clamp(roughBase * 0.90, 0.34, 0.44);
  float ay = clamp(roughBase * 1.14, 0.40, 0.54);

  float D = dGGXAniso(N, H, T, B, ax, ay);
  float G = gSmithGGX(NoV, NoL, roughBase);
  float F0 = 0.22;
  float omv = clamp(1.0 - VoH, 0.0, 1.0);
  float omv2 = omv * omv;
  float F = F0 + (1.0 - F0) * (omv2 * omv2 * omv);
  float specBrdf = (D * G * F) / max(4.0 * NoV * max(NoL, 0.08), 0.01);

  // Directional Rembrandt moonlight: left edge melts into deep black shadow, soft sheen toward upper-right.
  float rembrandtX = smoothstep(0.07, 0.90, bx) * (1.0 - 0.16 * smoothstep(0.91, 1.0, bx));
  float rembrandtY = 0.22 + 0.78 * safePow(clamp(by, 0.0, 1.0), 0.85);
  float neighborOcc = 1.0 - 0.30 * clamp((rightNeighborH - spec.r) * 1.9, 0.0, 1.0) * (1.0 - by * 0.72);
  float baseAO = mix(0.32, 1.0, smoothstep(0.0, 8.0, yAbovePx));

  // Solid matte obsidian body (0.0045 linear on shadowed left up to ~0.028 charcoal interior).
  float bodyLuma = mix(0.0045, 0.026, rembrandtX * (0.42 + 0.58 * by));
  bodyLuma += grain * (0.0042 + 0.0085 * rembrandtX);
  bodyLuma = max(0.0038, bodyLuma + bladeToneVar) * baseAO;
  vec3 bodyCol = OBSIDIAN_TINT * bodyLuma;

  // Anisotropic brushed moonlight sheen across upper-right face (0.06..0.18 linear, non-blooming).
  float moonRadiance = (1.55 + 1.75 * safePow(clamp(spec.r, 0.0, 1.0), 0.75) + 0.32 * clamp(uEnergy, 0.0, 1.0));
  moonRadiance *= glowTrim * (1.0 + awMonoBreath);
  float brushedSheen = specBrdf * NoL * moonRadiance * rembrandtX * rembrandtY * neighborOcc * baseAO;
  brushedSheen *= (1.0 + grain * 0.24);

  vec3 sheenTint = MOON_SILVER;
  if (uPalette == 2) {
    sheenTint = mix(vec3(0.46, 0.055, 0.065), accentHi, 0.58);
  } else if (uPalette == 3) {
    sheenTint = mix(MOON_SILVER, accentHi, 0.22 + aw * 0.42);
  } else if (uPalette == 0) {
    sheenTint = mix(MOON_SILVER, accentHi, aw * 0.34);
  }

  vec3 faceCol = bodyCol + sheenTint * clamp(brushedSheen, 0.0, 0.165);

  // Deep smoldering inner base warmth on tallest central bass blades & awakening inner glow.
  if (uPalette != 1) {
    float bassZone = (uMirror == 1)
      ? exp(-sq((uCenter - 0.5) / 0.25))
      : (1.0 - smoothstep(0.05, 0.46, uCenter));
    float tallGate = smoothstep(0.40, 0.85, spec.r) * smoothstep(0.24, 0.82, max(uBeat, uEnergy * 0.85));
    float innerX = safePow(clamp(sin(bx * PI), 0.0, 1.0), 0.78);
    float innerBaseY = smoothstep(0.0, 0.10, by) * (1.0 - smoothstep(0.14, 0.56, by));
    float bassSmolder = bassZone * tallGate * innerBaseY * innerX;

    float innerCoreY = smoothstep(0.04, 0.28, by) * (1.0 - smoothstep(0.62, 0.96, by));
    float awakenCore = aw * innerCoreY * innerX * (0.28 + 0.72 * clamp(spec.r, 0.0, 1.0));

    if (uPalette == 0) {
      faceCol += accentLin * (0.14 * bassSmolder + 0.24 * awakenCore) * baseAO;
    } else if (uPalette == 2) {
      faceCol += accentLin * (0.10 * innerBaseY * innerX * clamp(spec.r, 0.0, 1.0) + 0.18 * awakenCore) * baseAO;
    } else if (uPalette == 3) {
      faceCol += accentLin * (0.11 * bassSmolder + 0.22 * awakenCore) * baseAO;
    }
  }

  // Razor-thin angled top cut facet (1.5..2.2px high) catching satin-silver moonlight.
  float facetPx = clamp(uRes.y * 0.0062, 1.5, 2.2);
  float facetMask = smoothstep(-0.45, 0.35, dTopPx) * (1.0 - smoothstep(facetPx * 0.48, facetPx, dTopPx));
  facetMask *= smoothstep(1.6, 5.2, bladeHPx);

  if (facetMask > 0.001) {
    float topGrad = mix(0.46, 1.0, safePow(clamp(bx, 0.0, 1.0), 0.82));
    float rightCorner = 0.14 * exp(-sq((bx - 0.86) / 0.14));
    float ampFactor = mix(0.56, 1.0, safePow(clamp(spec.r, 0.0, 1.0), 0.72));
    float transientKick = clamp(spec.b * 0.16 + uBeat * 0.08, 0.0, 0.18);
    float facetLuma = clamp((0.40 + 0.32 * ampFactor + transientKick) * (topGrad + rightCorner) * glowTrim, 0.36, 0.82);
    facetLuma *= (1.0 + grain * 0.09 + awMonoBreath);

    vec3 topTint = SATIN_SILVER;
    if (uPalette == 2) {
      topTint = mix(vec3(0.86, 0.30, 0.32), vec3(0.95, 0.46, 0.44), clamp(bx * 0.8 + rightCorner, 0.0, 1.0));
    } else if (uPalette == 3) {
      topTint = mix(SATIN_SILVER, accentHi, 0.18 + aw * 0.34);
    } else if (uPalette == 0) {
      topTint = mix(SATIN_SILVER, vec3(0.96, 0.32, 0.34), aw * (0.18 + 0.20 * bx));
    }

    faceCol = mix(faceCol, topTint * facetLuma, facetMask);
  }

  outLin = faceCol;
}

void main() {
  float pres = clamp(uPresence, 0.0, 1.0);
  if (pres <= 0.001) {
    fragColor = vec4(0.0);
    return;
  }

  vec2 px = 1.0 / max(uRes, vec2(1.0));
  float bladeCount = computeBladeCount();
  float cellW = X_SPAN / bladeCount;
  float cellPx = cellW * uRes.x;
  float halfWPx = BLADE_FILL * 0.5 * cellPx;
  float du = 1.0 / bladeCount;
  float glowTrim = mix(0.84, 1.08, clamp(uGlow / 1.5, 0.0, 1.0));
  float outerXFade = smoothstep(0.032, 0.072, vUv.x) * smoothstep(0.032, 0.072, 1.0 - vUv.x);

  // Foreground layer: borderless matte obsidian blades, floating peak shards, sparse rising specks.
  vec3 fgPremul = vec3(0.0);
  float fgA = 0.0;

  if (vUv.y <= HORIZON_Y + px.y * 2.0) {
    float xRel = (vUv.x - X_MIN) / X_SPAN;
    float fIdx = floor(xRel * bladeCount);
    float inGrid = step(0.0, fIdx) * step(fIdx, bladeCount - 1.0);

    if (inGrid > 0.5) {
      float cellU = xRel * bladeCount - fIdx;
      float dxPx = (cellU - 0.5) * cellPx;
      float uCenter = (fIdx + 0.5) / bladeCount;
      vec4 spec = sampleBladeSpec(uCenter, du);

      float bladeH = bladeHeightNorm(spec.r, uCenter);
      float bladeHPx = bladeH * uRes.y;
      float yAbovePx = (HORIZON_Y - vUv.y) * uRes.y;
      float bx = clamp((dxPx + halfWPx) / max(2.0 * halfWPx, 1.0), 0.0, 1.0);
      float slantPx = (bx - 0.5) * min(0.85, bladeHPx * 0.14);
      float topPx = bladeHPx + slantPx;
      float dTopPx = topPx - yAbovePx;

      // 1. Borderless matte obsidian monolith blade.
      float edgeDistXPx = halfWPx - abs(dxPx);
      float maskX = smoothstep(-0.6, 0.6, edgeDistXPx);
      float maskTop = smoothstep(-0.65, 0.65, dTopPx);
      float maskBot = smoothstep(-0.55, 0.55, yAbovePx);
      float bladeMask = maskX * maskTop * maskBot * smoothstep(0.6, 2.2, bladeHPx);

      if (bladeMask > 0.001) {
        float by = clamp(yAbovePx / max(bladeHPx, 1.0), 0.0, 1.0);
        float uRight = min(0.998, uCenter + du);
        float rightH = (fIdx + 1.0 < bladeCount) ? sampleBladeSpec(uRight, du).r : 0.0;

        vec3 bladeLin;
        shadeBladeBody(bx, by, yAbovePx, dTopPx, bladeHPx, fIdx, uCenter, spec, rightH, glowTrim, bladeLin);

        float alpha = bladeMask * 0.96 * outerXFade;
        fgPremul = bladeLin * alpha;
        fgA = alpha;
      }

      // 2. Minimalist floating razor-thin top-edge peak shard (no neon box).
      float peakH = peakHeightNorm(spec.g, uCenter);
      float peakHPx = peakH * uRes.y;
      float sepFade = smoothstep(3.0, 7.5, peakHPx - bladeHPx) * smoothstep(0.04, 0.14, spec.g);

      if (sepFade > 0.001) {
        float peakSlantPx = (bx - 0.5) * min(0.65, peakHPx * 0.08);
        float dPeakY = abs(yAbovePx - (peakHPx + 2.4 + peakSlantPx));
        float tickY = 1.0 - smoothstep(0.42, 1.12, dPeakY);
        float tickX = smoothstep(-0.55, 0.55, halfWPx * 0.92 - abs(dxPx));
        float tickMask = tickX * tickY * sepFade;

        if (tickMask > 0.001) {
          float aw = (uPalette == 1) ? 0.0 : smoothstep(0.0, 1.0, clamp(uAwaken, 0.0, 1.0));
          float grain = brushedMicroGrain(fIdx + 31.0, peakHPx, bx);
          float tickGrad = mix(0.46, 1.0, safePow(bx, 0.85));
          float tickLuma = clamp(mix(0.32, 0.66, clamp(spec.g, 0.0, 1.0)) * tickGrad * (1.0 + grain * 0.10) * glowTrim, 0.28, 0.68);
          vec3 tickTint = vec3(0.88, 0.92, 0.99);
          if (uPalette == 2) {
            tickTint = vec3(0.88, 0.34, 0.36);
          } else if (uPalette == 3) {
            tickTint = mix(tickTint, getAccentHighlight(), 0.24 + aw * 0.36);
          } else if (uPalette == 0) {
            tickTint = mix(tickTint, vec3(0.94, 0.36, 0.38), aw * 0.24);
          }

          float tA = tickMask * 0.90 * outerXFade;
          fgPremul = fgPremul * (1.0 - tA) + tickTint * tickLuma * tA;
          fgA = clamp(tA + fgA * (1.0 - tA), 0.0, 1.0);
        }
      }

      // 3. Ultra-subtle sparse rising brushed-silver pinpoint specks above transient peaks.
      if (uParticles == 1 && yAbovePx > max(bladeHPx, peakHPx) + 2.0 && vUv.y > 0.075) {
        float activeEmit = smoothstep(0.16, 0.55, max(spec.g, spec.b * 1.45));
        if (activeEmit > 0.001) {
          float speckAccum = 0.0;
          for (int k = 0; k < 2; k++) {
            float fk = float(k);
            float seed = hash12(vec2(fIdx * 1.91 + fk * 47.3, 11.7 + fk * 23.1));
            if (seed > 0.38) continue;

            float period = 1.65 + hash12(vec2(fIdx * 3.17, 5.1 + fk * 19.0)) * 1.15;
            float clockArg = uTime / period + hash12(vec2(fIdx * 0.73, 41.2 + fk * 7.7));
            float phase = fract(clockArg);
            float cycleId = floor(clockArg);
            float cycleGate = step(0.42, hash12(vec2(fIdx + fk * 13.0, cycleId * 1.37)));

            float riseSpan = (14.0 + 24.0 * hash12(vec2(fIdx * 2.1, cycleId + fk))) * (0.65 + 0.55 * clamp(spec.g + spec.b * 0.4, 0.0, 1.0));
            float moteY = max(bladeHPx, peakHPx) + 4.5 + safePow(phase, 0.82) * riseSpan;
            float driftX = (hash12(vec2(cycleId * 3.1, fIdx + fk * 5.0)) - 0.38) * halfWPx * 1.35 + sin(phase * 4.2 + fIdx) * 1.15;

            vec2 dp = vec2(dxPx - driftX, yAbovePx - moteY);
            float rad = 0.85 + 0.42 * (1.0 - phase);
            float dotVal = exp(-dot(dp, dp) / max(rad * rad, 0.1));
            float lifeFade = smoothstep(0.0, 0.14, phase) * safePow(1.0 - phase, 1.45);
            speckAccum += dotVal * lifeFade * cycleGate;
          }

          float sMask = clamp(speckAccum * activeEmit * smoothstep(0.075, 0.15, vUv.y), 0.0, 1.0);
          if (sMask > 0.002) {
            float aw = (uPalette == 1) ? 0.0 : smoothstep(0.0, 1.0, clamp(uAwaken, 0.0, 1.0));
            vec3 speckTint = vec3(0.86, 0.91, 0.99);
            if (uPalette == 2) {
              speckTint = vec3(0.86, 0.34, 0.36);
            } else if (uPalette == 3) {
              speckTint = mix(speckTint, getAccentHighlight(), 0.25 + aw * 0.35);
            } else if (uPalette == 0) {
              speckTint = mix(speckTint, vec3(0.92, 0.38, 0.40), aw * 0.22);
            }
            float sA = sMask * 0.78 * outerXFade;
            float sLuma = mix(0.28, 0.58, sMask) * glowTrim;
            fgPremul = fgPremul * (1.0 - sA) + speckTint * sLuma * sA;
            fgA = clamp(sA + fgA * (1.0 - sA), 0.0, 1.0);
          }
        }
      }
    }
  }

  // Water layer: quiet wet-obsidian horizon, dark mirror reflection, delicate cold-silver caustics.
  vec3 waterPremul = vec3(0.0);
  float waterA = 0.0;

  if (vUv.y >= HORIZON_Y - 0.012 && vUv.y <= 0.908) {
    float depth = max(0.0, vUv.y - HORIZON_Y);
    float depthN = clamp(depth / 0.215, 0.0, 1.0);
    float waterFade = safePow(1.0 - depthN, 1.65) * (1.0 - smoothstep(0.815, 0.904, vUv.y));
    float belowHorMask = smoothstep(-0.55, 0.55, (vUv.y - HORIZON_Y) * uRes.y);
    float aw = (uPalette == 1) ? 0.0 : smoothstep(0.0, 1.0, clamp(uAwaken, 0.0, 1.0));
    vec3 accentLin = getAccentLinear();
    vec3 accentHi = getAccentHighlight();

    // Wide smoothed energy pool under current X for water illumination.
    float uSpan = clamp((vUv.x - X_MIN) / X_SPAN, 0.002, 0.998);
    float poolA = texture(uSpecTex, vec2(clamp(uSpan - 0.038, 0.002, 0.998), 0.5)).a;
    float poolB = texture(uSpecTex, vec2(uSpan, 0.5)).a;
    float poolC = texture(uSpecTex, vec2(clamp(uSpan + 0.038, 0.002, 0.998), 0.5)).a;
    float localPool = poolA * 0.25 + poolB * 0.50 + poolC * 0.25;

    // 1. Quiet wet-obsidian horizon meniscus sheen at HORIZON_Y.
    float dHorPx = abs(vUv.y - HORIZON_Y) * uRes.y;
    if (dHorPx < 8.0) {
      float horCore = exp(-dHorPx * dHorPx * 0.92);
      float horSoft = exp(-dHorPx * 0.44) * 0.26;
      float horEnv = smoothstep(0.035, 0.14, vUv.x) * smoothstep(0.035, 0.14, 1.0 - vUv.x);
      float horEnergy = 0.16 + 0.48 * localPool + 0.36 * clamp(uEnergy, 0.0, 1.0);
      float horMask = (horCore + horSoft) * horEnv * horEnergy;

      vec3 horTint = vec3(0.76, 0.82, 0.92);
      if (uPalette == 2) {
        horTint = mix(vec3(0.48, 0.08, 0.10), accentHi, 0.45);
      } else if (uPalette == 3) {
        horTint = mix(horTint, accentHi, 0.20 + aw * 0.40);
      } else if (uPalette == 0) {
        horTint = mix(horTint, accentHi, aw * 0.36);
      }

      float horA = clamp(horMask * 0.44, 0.0, 0.50);
      vec3 horLin = horTint * (0.042 + 0.076 * localPool) * glowTrim;
      waterPremul += horLin * horA;
      waterA = 1.0 - (1.0 - waterA) * (1.0 - horA);
    }

    // 2. Dark wet-slate mirror reflection of matte obsidian blades & satin top highlights.
    if (belowHorMask > 0.001 && waterFade > 0.001) {
      float perspZ = 1.0 / (depth + 0.034);
      float wave1 = sin(perspZ * 1.48 - uTime * 1.28 + vUv.x * 15.5);
      float wave2 = sin(perspZ * 2.65 + uTime * 0.88 - vUv.x * 26.0);
      // Zero horizontal ripple at depth == 0 so reflected blade meets real blade seamlessly.
      float rippleX = (wave1 * 0.65 + wave2 * 0.35) * depth * 0.034;
      float rippleY = (wave1 * 0.50 - wave2 * 0.50) * depth * 0.020;

      float rxRel = (vUv.x + rippleX - X_MIN) / X_SPAN;
      float rIdx = floor(rxRel * bladeCount);
      float rInGrid = step(0.0, rIdx) * step(rIdx, bladeCount - 1.0);

      if (rInGrid > 0.5) {
        float rCellU = rxRel * bladeCount - rIdx;
        float rDxPx = (rCellU - 0.5) * cellPx;
        float rCenter = (rIdx + 0.5) / bladeCount;
        vec4 rSpec = sampleBladeSpec(rCenter, du);

        float rBladeH = bladeHeightNorm(rSpec.r, rCenter) * 0.52;
        float rBladeHPx = rBladeH * uRes.y;
        float rDepthPx = max(0.0, (depth + rippleY) * uRes.y);
        float rBx = clamp((rDxPx + halfWPx) / max(2.0 * halfWPx, 1.0), 0.0, 1.0);

        float softEdgePx = mix(0.85, 2.25, depthN);
        float rMaskX = smoothstep(-softEdgePx, softEdgePx, halfWPx * (1.0 + depthN * 0.14) - abs(rDxPx));
        float rMaskLen = smoothstep(-1.4, 2.4, rBladeHPx - rDepthPx) * smoothstep(0.8, 2.8, rBladeHPx);
        float rMask = rMaskX * rMaskLen * waterFade * belowHorMask * outerXFade;

        if (rMask > 0.001) {
          float rBy = clamp(rDepthPx / max(rBladeHPx, 1.0), 0.0, 1.0);
          float waveBand = 0.74 + 0.26 * (0.5 + 0.5 * wave1);
          float rembrandtX = smoothstep(0.08, 0.90, rBx) * (1.0 - 0.16 * smoothstep(0.91, 1.0, rBx));

          // Dark wet-slate body reflection (subtle directional matte sheen).
          vec3 refTint = vec3(0.76, 0.82, 0.93);
          if (uPalette == 2) {
            refTint = mix(vec3(0.46, 0.06, 0.07), accentHi, 0.50);
          } else if (uPalette == 3) {
            refTint = mix(refTint, accentHi, 0.22 + aw * 0.40);
          } else if (uPalette == 0) {
            refTint = mix(refTint, accentHi, aw * 0.36);
          }

          float bodyRefLuma = mix(0.010, 0.056, rembrandtX * (0.35 + 0.65 * rBy)) * (0.45 + 0.55 * rSpec.r);
          vec3 refLin = refTint * bodyRefLuma * waveBand;

          // Softened reflection of the razor-thin satin top cut near the inverted blade tip.
          float tipDistPx = abs(rBladeHPx - rDepthPx);
          float tipWidthPx = mix(1.8, 3.6, depthN);
          float tipRef = exp(-sq(tipDistPx / max(tipWidthPx, 1.0))) * smoothstep(2.2, 6.0, rBladeHPx);
          float tipGrad = mix(0.46, 1.0, safePow(rBx, 0.85));
          vec3 tipTint = (uPalette == 2)
            ? vec3(0.82, 0.28, 0.30)
            : mix(vec3(0.88, 0.93, 1.00), accentHi, (uPalette == 1) ? 0.0 : aw * 0.30);
          refLin += tipTint * (0.09 + 0.12 * rSpec.r) * tipRef * tipGrad * waveBand * glowTrim;

          // Subtle crimson base / awakening reflection close to the waterline.
          if (uPalette != 1) {
            float nearLine = 1.0 - smoothstep(0.0, 0.45, depthN);
            float bassZone = (uMirror == 1)
              ? exp(-sq((rCenter - 0.5) / 0.25))
              : (1.0 - smoothstep(0.05, 0.46, rCenter));
            float bassHint = bassZone * smoothstep(0.40, 0.85, rSpec.r) * smoothstep(0.24, 0.82, max(uBeat, uEnergy * 0.85));
            float crimpMix = (uPalette == 0) ? (0.10 * bassHint + 0.22 * aw * (0.35 + 0.65 * rSpec.r))
              : (uPalette == 2) ? (0.08 * rSpec.r + 0.16 * aw)
              : (0.09 * bassHint + 0.20 * aw * (0.35 + 0.65 * rSpec.r));
            refLin += accentLin * crimpMix * nearLine * waveBand;
          }

          float refA = clamp(rMask * (0.48 + 0.20 * tipRef) * waveBand, 0.0, 0.70);
          waterPremul += refLin * refA;
          waterA = 1.0 - (1.0 - waterA) * (1.0 - refA);
        }
      }

      // 3. Restrained, sharp-yet-delicate cold-silver perspective water caustic web.
      if (uParticles == 1 && depth > 0.001 && depth < 0.215) {
        float cMarginX = smoothstep(0.045, 0.165, vUv.x) * smoothstep(0.045, 0.165, 1.0 - vUv.x);
        float cMarginY = smoothstep(0.002, 0.026, depth) * (1.0 - smoothstep(0.052, 0.214, depth));
        float cEnergy = clamp(0.14 * uEnergy + 0.88 * localPool, 0.0, 1.0);
        float cMask = cMarginX * cMarginY * smoothstep(0.03, 0.65, cEnergy);

        if (cMask > 0.002) {
          float pDepth = depth + 0.044;
          float zPersp = 0.36 / pDepth;
          vec2 wp = vec2((vUv.x - 0.5) * (5.2 + zPersp * 1.15), zPersp * 0.85);
          // Gentle organic wave refraction warp on water plane.
          wp.x += sin(wp.y * 1.35 - uTime * 0.52) * 0.16 + sin(wp.y * 0.65 + uTime * 0.34) * 0.09;
          wp.y += cos(wp.x * 0.85 - uTime * 0.41) * 0.07;

          // Perspective-aware thin filament width prevents near-horizon moire shimmer.
          float cellPerPxY = (0.306 / max(pDepth * pDepth, 0.0018)) * px.y;
          float aaWidthA = max(0.015, cellPerPxY * 0.60);
          float aaWidthB = max(0.013, cellPerPxY * 0.74);
          float aaAtten = 1.0 / (1.0 + cellPerPxY * 2.6);

          float dEdgeA = voronoiBorder(wp + vec2(uTime * 0.055, -uTime * 0.042), uTime * 0.55);
          vec2 wpB = vec2(wp.x * 1.24 - wp.y * 0.22, wp.x * 0.18 + wp.y * 1.32);
          float dEdgeB = voronoiBorder(wpB + vec2(-uTime * 0.048, uTime * 0.036), uTime * 0.44 + 2.1);

          float filA = exp(-dEdgeA / aaWidthA);
          float filB = exp(-dEdgeB / aaWidthB);
          float web = (filA * 0.62 + filB * 0.40) * aaAtten;
          float nodes = safePow(clamp(filA * filB, 0.0, 1.0), 0.75) * aaAtten;

          float causticVal = clamp(web * 0.70 + nodes * 0.95, 0.0, 1.0) * cMask;
          if (causticVal > 0.002) {
            vec3 cTint = vec3(0.80, 0.87, 0.98);
            if (uPalette == 2) {
              cTint = mix(vec3(0.66, 0.18, 0.20), vec3(0.86, 0.38, 0.40), nodes);
            } else if (uPalette == 3) {
              cTint = mix(cTint, accentHi, 0.18 + aw * 0.34);
            } else if (uPalette == 0) {
              cTint = mix(cTint, vec3(0.86, 0.28, 0.30), aw * 0.28);
            }

            // Delicate cold-silver optical web (~30% quieter & thinner than reference).
            vec3 cLin = cTint * (0.065 + 0.105 * web + 0.20 * nodes) * glowTrim;
            float cA = clamp((web * 0.32 + nodes * 0.34) * cMask, 0.0, 0.54);
            waterPremul += cLin * cA;
            waterA = 1.0 - (1.0 - waterA) * (1.0 - cA);
          }
        }
      }
    }
  }

  // Composite solid obsidian blades & peaks over dark water layer in linear premultiplied space.
  vec3 finalPremul = waterPremul * (1.0 - fgA) + fgPremul;
  float finalA = clamp(fgA + waterA * (1.0 - fgA), 0.0, 1.0);

  finalPremul *= pres;
  finalA *= pres;

  if (finalA <= 0.0005) {
    fragColor = vec4(0.0);
    return;
  }

  fragColor = vec4(max(finalPremul, vec3(0.0)), finalA);
}
`;

  window.museItachiPbrShaders['obsidian-blade'] = Object.freeze({
    fragmentSource,
    bloomThreshold: 0.78,
    bloomIntensity: 0.42
  });
})();
