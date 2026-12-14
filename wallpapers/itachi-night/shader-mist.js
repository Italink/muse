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

const float HORIZON_Y = 0.685;
const float MAX_VEIL_H = 0.355;
const float SPAN_MIN = 0.040;
const float SPAN_MAX = 0.960;
const float PI = 3.14159265;
const float TAU = 6.28318530;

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

float valueNoise(vec2 p) {
  vec2 i = floor(p);
  vec2 f = fract(p);
  vec2 u = f * f * (3.0 - 2.0 * f);
  float a = hash21(i);
  float b = hash21(i + vec2(1.0, 0.0));
  float c = hash21(i + vec2(0.0, 1.0));
  float d = hash21(i + vec2(1.0, 1.0));
  return mix(mix(a, b, u.x), mix(c, d, u.x), u.y);
}

vec4 sampleSpecClean(float u, float colCount) {
  float stepU = 0.55 / max(colCount, 1.0);
  vec4 c = texture(uSpecTex, vec2(clamp(u, 0.0, 1.0), 0.5));
  vec4 l = texture(uSpecTex, vec2(clamp(u - stepU, 0.0, 1.0), 0.5));
  vec4 r = texture(uSpecTex, vec2(clamp(u + stepU, 0.0, 1.0), 0.5));
  return c * 0.72 + (l + r) * 0.14;
}

float sampleBassEnergy() {
  float bassU = (uMirror == 1) ? 0.50 : 0.06;
  float b0 = texture(uSpecTex, vec2(clamp(bassU - 0.03, 0.0, 1.0), 0.5)).r;
  float b1 = texture(uSpecTex, vec2(bassU, 0.5)).r;
  float b2 = texture(uSpecTex, vec2(clamp(bassU + 0.03, 0.0, 1.0), 0.5)).r;
  return (b0 * 0.25 + b1 * 0.50 + b2 * 0.25);
}

float lateralAmpTaper(float u) {
  return smoothstep(0.0, 0.085, u) * smoothstep(0.0, 0.085, 1.0 - u);
}

float voronoiEdge(vec2 x, float t) {
  vec2 n = floor(x);
  vec2 f = fract(x);
  vec2 mg = vec2(0.0);
  vec2 mr = vec2(0.0);
  float md = 8.0;

  for (int j = -1; j <= 1; j++) {
    for (int i = -1; i <= 1; i++) {
      vec2 g = vec2(float(i), float(j));
      vec2 h = hash22(n + g);
      vec2 o = 0.5 + 0.36 * sin(t + TAU * h);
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
      vec2 h = hash22(n + g);
      vec2 o = 0.5 + 0.36 * sin(t + TAU * h);
      vec2 r = g + o - f;
      vec2 diff = r - mr;
      float diffLen = length(diff);
      if (diffLen > 0.0001) {
        md = min(md, dot(0.5 * (mr + r), diff / diffLen));
      }
    }
  }
  return max(md, 0.0);
}

// Evaluates overlapping frosted fluted-glass vertical ink-light columns.
// Returns vec4(veilDensity, anchorWeight, coreThread, fluteSheen).
vec4 evalFrostedVeil(
  float u,
  float dyUp,
  float colCount,
  float extraBroaden,
  float silkTex
) {
  float spanPx = max(uRes.x * (SPAN_MAX - SPAN_MIN), 1.0);
  float pxCols = colCount / spanPx;
  float sigmaBody = max(0.33 + extraBroaden, 0.90 * pxCols);
  float sigmaCore = max(0.175 + extraBroaden * 0.55, 0.65 * pxCols);
  float sigmaSheen = max(0.24 + extraBroaden * 0.70, 0.75 * pxCols);

  float fx = u * colCount;
  float ci = floor(fx);

  float bodySum = 0.0;
  float anchorSum = 0.0;
  float coreSum = 0.0;
  float sheenSum = 0.0;

  for (int k = -1; k <= 1; k++) {
    float cj = ci + float(k);
    if (cj < 0.0 || cj >= colCount) continue;

    float uc = (cj + 0.5) / colCount;
    float edgeAmp = lateralAmpTaper(uc);
    if (edgeAmp < 0.001) continue;

    vec4 s = sampleSpecClean(uc, colCount);
    float rawH = mix(s.r, s.a, 0.14);
    float colHash = hash11(cj * 1.37 + 11.7);

    // Subtle organic brush-height breath so columns never read as rigid blocks.
    float breath = 1.0 + 0.045 * sin(uTime * 0.85 + colHash * TAU);
    float shapedH = pow(max(rawH, 0.0001), 0.90) * (rawH > 0.001 ? 1.0 : 0.0);
    float baseFloor = 0.011 * (0.28 + 0.72 * clamp(uEnergy, 0.0, 1.0));
    float colH = min((baseFloor + shapedH * MAX_VEIL_H) * edgeAmp * breath, MAX_VEIL_H + 0.012);

    float dx = fx - (cj + 0.5);
    float wBody = exp(-0.5 * (dx * dx) / (sigmaBody * sigmaBody));
    float wCore = exp(-0.5 * (dx * dx) / (sigmaCore * sigmaCore));
    float dxSheen = dx - 0.13;
    float wSheen = exp(-0.5 * (dxSheen * dxSheen) / (sigmaSheen * sigmaSheen));

    float yNorm = dyUp / max(colH, 0.004);
    if (yNorm > 1.24) continue;

    // Dense ink-mist anchor near waterline tapering organically to a feathered tip.
    float tipFeather = 1.0 - smoothstep(0.56, 1.18, yNorm);
    float gaussFall = exp(-pow(max(yNorm, 0.0001) * 0.92, 1.85));
    float tipBrushMod = mix(1.0, 0.84 + 0.32 * silkTex, smoothstep(0.36, 0.98, yNorm));
    float vertBody = gaussFall * tipFeather * tipBrushMod;

    // Grounded weight boost near the waterline horizon anchor.
    float anchor = exp(-dyUp * 14.0) * (1.0 - smoothstep(0.08, 0.96, yNorm)) * (0.42 + 0.58 * shapedH);

    // Luminous inner silk-light core thread driven by both sustained height and transients.
    float coreDrive = clamp(shapedH * 0.78 + s.b * 0.65, 0.0, 1.0);
    float coreY = max(yNorm - 0.12, 0.0) * 1.18;
    float coreMask = smoothstep(0.0, 0.07, yNorm)
      * exp(-(coreY * coreY))
      * (1.0 - smoothstep(0.58, 1.12, yNorm));
    float coreEnergy = coreMask * coreDrive * (0.46 + 0.54 * shapedH) * edgeAmp;

    // Soft oblique frosted-glass flute sheen.
    float fluteRefract = vertBody * (0.30 + 0.70 * shapedH) * edgeAmp;

    bodySum += wBody * vertBody * (0.44 + 0.56 * shapedH) * edgeAmp;
    anchorSum += wBody * anchor * edgeAmp;
    coreSum += wCore * coreEnergy;
    sheenSum += wSheen * fluteRefract;
  }

  return vec4(
    clamp(bodySum, 0.0, 1.15),
    clamp(anchorSum, 0.0, 1.0),
    clamp(coreSum, 0.0, 1.0),
    clamp(sheenSum, 0.0, 1.0)
  );
}

// Evaluates delicate soft-focus pinpoint moonlight beads hovering above active peaks.
float evalPeakBeads(float u, float colCount, float aspect) {
  float peakCols = floor(colCount * 0.5);
  float pfx = u * peakCols;
  float pci = floor(pfx);

  float rCore = max(0.0046, 1.10 / max(uRes.y, 1.0));
  float rHalo = max(0.0145, 3.20 / max(uRes.y, 1.0));
  float rGleamX = max(0.0170, 3.80 / max(uRes.y, 1.0));
  float rGleamY = max(0.0024, 0.68 / max(uRes.y, 1.0));

  float beadSum = 0.0;

  for (int k = -1; k <= 1; k++) {
    float pj = pci + float(k);
    if (pj < 0.0 || pj >= peakCols) continue;

    float puc = (pj + 0.5) / peakCols;
    float edgeAmp = lateralAmpTaper(puc);
    if (edgeAmp < 0.04) continue;

    vec4 sp = sampleSpecClean(puc, peakCols);
    float pVal = sp.g;
    float hVal = sp.r;
    if (pVal < 0.075) continue;

    float hoverGap = smoothstep(0.004, 0.058, pVal - hVal * 0.94);
    float crestVis = smoothstep(0.24, 0.72, pVal) * 0.58;
    float vis = max(hoverGap, crestVis) * smoothstep(0.075, 0.16, pVal) * edgeAmp;
    if (vis < 0.005) continue;

    float pHash = hash11(pj * 2.13 + 5.3);
    float breath = 1.0 + 0.035 * sin(uTime * 0.95 + pHash * TAU);
    float pShaped = pow(max(pVal, 0.0001), 0.90);
    float peakLift = 0.018 + 0.016 * hoverGap;
    float beadH = min((0.011 + pShaped * MAX_VEIL_H) * edgeAmp * breath + peakLift, 0.435);

    float beadScreenX = mix(SPAN_MIN, SPAN_MAX, puc);
    float beadY = HORIZON_Y - beadH;

    vec2 d = vec2((vUv.x - beadScreenX) * aspect, vUv.y - beadY);
    float d2 = dot(d, d);
    if (d2 > 0.0028) continue;

    float coreDot = exp(-d2 / (rCore * rCore));
    float haloDot = exp(-d2 / (rHalo * rHalo)) * 0.24;
    float gleam = exp(-(d.x * d.x) / (rGleamX * rGleamX) - (d.y * d.y) / (rGleamY * rGleamY)) * 0.28;

    float twinkle = 0.84 + 0.16 * sin(uTime * 2.2 + pHash * TAU);
    float ampBoost = 0.58 + 0.42 * clamp(pVal + sp.b * 0.35, 0.0, 1.0);
    beadSum += (coreDot + haloDot + gleam) * vis * ampBoost * twinkle;
  }

  return clamp(beadSum, 0.0, 1.15);
}

// Sparse slow-drifting moonlight bokeh specks and micro-mist motes rising from active peaks.
// Returns vec2(moteIntensity, warmTintHash).
vec2 evalBokehMotes(float aspect) {
  float intensity = 0.0;
  float warmMask = 0.0;
  vec2 p = vec2(vUv.x * aspect, vUv.y);

  for (int layer = 0; layer < 2; layer++) {
    float fl = float(layer);
    float cellSize = mix(0.088, 0.135, fl);
    float riseSpeed = mix(0.044, 0.026, fl);
    vec2 drift = vec2(
      sin(uTime * (0.24 + fl * 0.11) + fl * 2.1) * 0.022,
      uTime * riseSpeed
    );

    vec2 q = (p + drift) / cellSize;
    vec2 cid = floor(q);
    vec2 cf = fract(q);

    float rGate = hash21(cid + vec2(17.3 * fl, 31.7));
    if (rGate < 0.54) continue;

    vec2 h2 = hash22(cid + vec2(43.1, 19.7 * fl));
    // Keep mote strictly inside [0.24, 0.76] so its soft bokeh disc never clips cell bounds.
    vec2 center = vec2(
      0.5 + 0.22 * sin(uTime * (0.55 + 0.35 * h2.x) + h2.y * TAU),
      0.26 + 0.48 * h2.y
    );

    vec2 cellWorld = (cid + center) * cellSize - drift;
    float cellScreenX = cellWorld.x / max(aspect, 0.001);
    float cellU = clamp((cellScreenX - SPAN_MIN) / (SPAN_MAX - SPAN_MIN), 0.0, 1.0);
    float edgeAmp = lateralAmpTaper(cellU);
    if (edgeAmp < 0.06) continue;

    vec4 spec = texture(uSpecTex, vec2(cellU, 0.5));
    float activity = clamp(spec.g * 0.58 + spec.b * 0.85 + spec.a * 0.32, 0.0, 1.0);
    float actGate = smoothstep(0.14 + 0.16 * fl, 0.56, activity);
    if (actGate < 0.005) continue;

    float localPlumeH = (0.02 + pow(max(spec.g, 0.0001), 0.90) * MAX_VEIL_H) * edgeAmp;
    float dyCell = HORIZON_Y - cellWorld.y;
    float bandMask = smoothstep(0.02, 0.08 + localPlumeH * 0.32, dyCell)
      * (1.0 - smoothstep(localPlumeH * 0.55 + 0.04, localPlumeH + 0.20, dyCell))
      * smoothstep(0.065, 0.17, cellWorld.y);
    if (bandMask < 0.005) continue;

    float dist = length(cf - center);
    float discRad = mix(0.055 + 0.045 * h2.x, 0.095 + 0.075 * h2.x, fl);
    float bokeh = 1.0 - smoothstep(0.0, discRad, dist);
    // Layer 0 gets crisp pinpoint softness; layer 1 gets softer out-of-focus lens bokeh.
    float softDisc = bokeh * pow(max(bokeh, 0.0001), 0.35) * (0.72 + 0.28 * smoothstep(discRad * 0.45, discRad * 0.82, dist));
    bokeh = mix(bokeh * bokeh, softDisc, fl);

    float fadePulse = 0.55 + 0.45 * sin(uTime * (1.2 + h2.x * 1.4) + h2.y * TAU);
    float contrib = bokeh * actGate * bandMask * edgeAmp * fadePulse * mix(0.68, 0.42, fl);

    intensity += contrib;
    warmMask += contrib * step(0.76, rGate);
  }

  return vec2(clamp(intensity, 0.0, 1.0), clamp(warmMask, 0.0, 1.0));
}

// Evaluates perspective-foreshortened dual Voronoi cold-silver water caustic filaments.
// Returns vec2(filamentWeb, crossingGlint).
vec2 evalWaterCaustics(float dyDown, float aspect) {
  float wy = max(dyDown, 0.002);
  float pz = 0.145 / (wy + 0.036);
  float px = (vUv.x - 0.5) * aspect * (0.28 + 0.165 * pz);
  vec2 planeUv = vec2(px * 2.95, pz * 2.35);

  // Gentle organic liquid warp curves polygonal Voronoi borders into silky water optics.
  float tA = uTime * 0.36;
  vec2 warpA = 0.17 * vec2(
    sin(planeUv.y * 1.35 + tA * 0.72 + planeUv.x * 0.35),
    cos(planeUv.x * 1.25 - tA * 0.58 + planeUv.y * 0.28)
  );
  float dA = voronoiEdge(planeUv + warpA, tA);

  // Secondary rotated interference layer at complementary scale and counter-drift.
  mat2 rotB = mat2(0.848, -0.530, 0.530, 0.848);
  vec2 uvB = rotB * (planeUv * 1.42) + vec2(3.7, -2.1);
  float tB = -uTime * 0.28 + 1.4;
  vec2 warpB = 0.15 * vec2(
    cos(uvB.y * 1.20 + tB * 0.65),
    sin(uvB.x * 1.15 - tB * 0.52)
  );
  float dB = voronoiEdge(uvB + warpB, tB);

  // Soften ridge sharpness slightly at far perspective depth to prevent horizon aliasing.
  float horizonSoft = smoothstep(1.2, 3.8, pz);
  float sharpA = mix(15.0, 9.5, horizonSoft);
  float sharpB = mix(13.5, 8.8, horizonSoft);

  float filA = exp(-dA * sharpA) + 0.18 * exp(-dA * 4.5);
  float filB = exp(-dB * sharpB) + 0.16 * exp(-dB * 4.2);

  float web = filA * 0.62 + filB * 0.38;
  float crossRaw = clamp(exp(-dA * 10.2) * exp(-dB * 10.2) * 2.1, 0.0, 1.0);
  float crossNode = crossRaw * pow(max(crossRaw, 0.0001), 0.35);
  return vec2(clamp(web, 0.0, 1.0), clamp(crossNode, 0.0, 1.0));
}

// Broad horizontal audio illumination pool cast onto the obsidian water floor.
float sampleFloorAudioLight(float u) {
  float s0 = texture(uSpecTex, vec2(clamp(u - 0.09, 0.0, 1.0), 0.5)).a;
  float s1 = texture(uSpecTex, vec2(clamp(u - 0.045, 0.0, 1.0), 0.5)).a;
  float s2 = texture(uSpecTex, vec2(clamp(u, 0.0, 1.0), 0.5)).a;
  float s3 = texture(uSpecTex, vec2(clamp(u + 0.045, 0.0, 1.0), 0.5)).a;
  float s4 = texture(uSpecTex, vec2(clamp(u + 0.09, 0.0, 1.0), 0.5)).a;
  float localPool = s0 * 0.12 + s1 * 0.22 + s2 * 0.32 + s3 * 0.22 + s4 * 0.12;
  return clamp(localPool * 0.92 + uEnergy * 0.24, 0.0, 1.0);
}

void main() {
  float pres = clamp(uPresence, 0.0, 1.0);
  if (pres < 0.001) {
    fragColor = vec4(0.0);
    return;
  }

  float aspect = uRes.x / max(uRes.y, 1.0);
  float glowTrim = mix(0.78, 1.14, clamp(uGlow / 1.5, 0.0, 1.0));
  float awaken = clamp(uAwaken, 0.0, 1.0);
  float beat = clamp(uBeat, 0.0, 1.0);
  float energy = clamp(uEnergy, 0.0, 1.0);

  // Map uBarCount (40..256) smoothly into 96..144 soft vertical fluted-glass columns.
  float barNorm = clamp((uBarCount - 40.0) / 216.0, 0.0, 1.0);
  float colCount = mix(96.0, 144.0, barNorm);

  float u = clamp((vUv.x - SPAN_MIN) / (SPAN_MAX - SPAN_MIN), 0.0, 1.0);
  float latFeather = smoothstep(0.020, 0.095, vUv.x) * smoothstep(0.020, 0.095, 1.0 - vUv.x);
  float topFeather = smoothstep(0.045, 0.140, vUv.y);
  float bottomFeather = 1.0 - smoothstep(0.780, 0.910, vUv.y);

  // Palette discipline: poetic monochrome moonlight base + controlled cinema accent.
  vec3 monoShadow = vec3(0.115, 0.126, 0.148);
  vec3 monoMid = vec3(0.345, 0.376, 0.428);
  vec3 monoCore = vec3(0.950, 0.980, 1.040);
  vec3 monoCaustic = vec3(0.840, 0.900, 0.975);

  vec3 oxbloodCrimson = vec3(0.420, 0.014, 0.020);
  vec3 customLin = clamp(pow(max(uAccent, vec3(0.00001)), vec3(2.2)), vec3(0.0), vec3(1.0));
  bool isCustom = (uPalette == 3);
  vec3 activeAccent = isCustom ? customLin : oxbloodCrimson;
  vec3 highlightNeutral = isCustom ? vec3(0.86, 0.88, 0.92) : vec3(0.86, 0.68, 0.70);
  vec3 accentCore = mix(min(activeAccent * 1.45, vec3(1.0)), highlightNeutral, 0.32);

  float cxCenter = (uMirror == 1) ? ((vUv.x - 0.50) * 3.5) : ((vUv.x - 0.16) * 2.8);
  float centerFocus = exp(-(cxCenter * cxCenter));
  float cxWide = (uMirror == 1) ? ((vUv.x - 0.50) * 2.0) : ((vUv.x - 0.22) * 1.8);
  float wideCenterFocus = exp(-(cxWide * cxWide));

  float bassLevel = sampleBassEnergy();
  float bassTrigger = smoothstep(0.28, 0.76, bassLevel) * (0.48 + 0.52 * clamp(beat + bassLevel * 0.45, 0.0, 1.0));

  // Strictly zero red in silver mode (uPalette == 1), even during awakening.
  float allowAccent = (uPalette == 1) ? 0.0 : 1.0;
  float fullCrimsonMode = (uPalette == 2) ? 1.0 : 0.0;
  float customPresence = isCustom ? (0.28 + 0.24 * wideCenterFocus) : 0.0;
  float awakenGlow = awaken * allowAccent;
  float silverAwakenSheen = (uPalette == 1) ? (awaken * 0.08) : 0.0;

  // Vertical silk-brush and frosted smoked-glass micro-grain texture.
  float silkFine = valueNoise(vec2(vUv.x * 168.0, vUv.y * 13.0 + uTime * 0.11));
  float silkWide = valueNoise(vec2(vUv.x * 56.0 + 3.1, vUv.y * 5.2 + uTime * 0.05));
  float frostGrain = valueNoise(vec2(vUv.x * 265.0 + 11.4, vUv.y * 68.0 - uTime * 0.03));
  float silkTex = silkFine * 0.55 + silkWide * 0.45;
  float glassMod = 0.87 + 0.19 * silkTex + 0.06 * (frostGrain - 0.5);

  vec3 accumPremul = vec3(0.0);
  float accumAlpha = 0.0;

  // 1. Above-horizon borderless frosted ink-light veils & floating moonlight peaks.
  float dyUp = HORIZON_Y - vUv.y;
  float aboveMask = smoothstep(-0.006, 0.005, dyUp) * latFeather * topFeather;

  if (aboveMask > 0.001 && dyUp < 0.56) {
    float safeDyUp = max(dyUp, 0.0);
    vec4 veil = evalFrostedVeil(u, safeDyUp, colCount, 0.0, silkTex);

    float bodyDens = veil.x * aboveMask;
    float anchorDens = veil.y * aboveMask;
    float coreDens = veil.z * aboveMask;
    float sheenDens = veil.w * aboveMask;

    // Color blending for frosted veil body (0.08..0.24 linear range).
    float lowWaterCore = exp(-safeDyUp * 11.0);
    float bassBlush = allowAccent * centerFocus * lowWaterCore * bassTrigger * 0.44;
    float awakenVeilMix = awakenGlow * wideCenterFocus * (0.28 + 0.34 * lowWaterCore);
    float veilAccentMix = clamp(
      mix(bassBlush + awakenVeilMix + customPresence, 0.72 + 0.16 * awakenGlow, fullCrimsonMode),
      0.0,
      0.86
    );

    vec3 baseVeilCol = mix(monoShadow, monoMid, clamp(bodyDens * 0.76 + sheenDens * 0.30, 0.0, 1.0));
    baseVeilCol += monoMid * 0.24 * sheenDens;
    vec3 accentedVeil = mix(activeAccent * 0.38, activeAccent * 0.76, clamp(bodyDens * 0.68 + anchorDens * 0.35, 0.0, 1.0));
    vec3 veilColor = mix(baseVeilCol, accentedVeil, veilAccentMix) * glassMod;
    veilColor *= (1.0 + silverAwakenSheen);

    // Solid optical veil density so columns hold their weight beneath crisp Mincho typography.
    float bodySolid = pow(max(clamp(bodyDens, 0.0, 1.15), 0.0001), 0.72) * (bodyDens > 0.001 ? 1.0 : 0.0);
    float veilAlpha = clamp((bodySolid * 0.88 + anchorDens * 0.36) * (0.92 + 0.08 * silkTex), 0.0, 0.96);
    if (veilAlpha > 0.001) {
      accumPremul += veilColor * veilAlpha;
      accumAlpha = veilAlpha;
    }

    // Luminous inner silk-core thread on active peaks & sustained notes.
    if (coreDens > 0.002) {
      float coreAccentMix = clamp(
        mix(bassBlush * 0.65 + awakenVeilMix * 0.75 + customPresence * 0.72, 0.68 + 0.15 * awakenGlow, fullCrimsonMode),
        0.0,
        0.82
      );
      vec3 coreTint = mix(monoCore, accentCore, coreAccentMix);
      float coreSolid = pow(max(clamp(coreDens, 0.0, 1.0), 0.0001), 0.76);
      float coreLin = mix(0.56, 1.08, clamp(coreDens, 0.0, 1.0)) * glowTrim * (1.0 + silverAwakenSheen);
      float coreA = clamp(coreSolid * 0.92, 0.0, 0.96);
      vec3 coreCol = coreTint * coreLin;
      accumPremul = accumPremul * (1.0 - coreA * 0.52) + coreCol * coreA;
      accumAlpha = clamp(accumAlpha + coreA * (1.0 - accumAlpha), 0.0, 0.98);
    }

    // Crisp soft-focus pinpoint moonlight beads / tiny hairline gleams above peaks.
    if (safeDyUp > 0.010 && safeDyUp < 0.48) {
      float bead = evalPeakBeads(u, colCount, aspect) * aboveMask;
      if (bead > 0.003) {
        float beadAccentMix = clamp(
          mix(awakenGlow * wideCenterFocus * 0.42 + customPresence * 0.52, 0.52 + 0.18 * awakenGlow, fullCrimsonMode),
          0.0,
          0.72
        );
        vec3 beadHighlight = isCustom ? vec3(0.94, 0.96, 1.00) : vec3(0.96, 0.88, 0.90);
        vec3 beadTint = mix(vec3(0.92, 0.95, 1.00), mix(accentCore, beadHighlight, 0.42), beadAccentMix);
        float beadSolid = pow(max(clamp(bead, 0.0, 1.0), 0.0001), 0.74);
        float beadLin = mix(0.62, 1.18, clamp(bead, 0.0, 1.0)) * glowTrim;
        float beadA = clamp(beadSolid * 0.96, 0.0, 0.98);
        accumPremul = accumPremul * (1.0 - beadA * 0.62) + (beadTint * beadLin) * beadA;
        accumAlpha = clamp(accumAlpha + beadA * (1.0 - accumAlpha), 0.0, 0.98);
      }
    }

    // Sparse slow-drifting moonlight bokeh specks & micro-mist motes (when particles enabled).
    if (uParticles == 1 && safeDyUp > 0.015) {
      vec2 motes = evalBokehMotes(aspect);
      float moteVal = motes.x * aboveMask;
      if (moteVal > 0.003) {
        float moteAccentMix = clamp(
          mix(awakenGlow * motes.y * 0.75 + customPresence * 0.55, 0.58, fullCrimsonMode),
          0.0,
          0.78
        );
        vec3 moteCol = mix(vec3(0.84, 0.89, 0.96), accentCore, moteAccentMix) * (0.62 * glowTrim);
        float moteA = clamp(pow(max(clamp(moteVal, 0.0, 1.0), 0.0001), 0.82) * 0.82, 0.0, 0.88);
        accumPremul += moteCol * moteA * (1.0 - accumAlpha * 0.40);
        accumAlpha = clamp(accumAlpha + moteA * (1.0 - accumAlpha), 0.0, 0.96);
      }
    }
  }

  // 2. Below-horizon obsidian water mirror reflection & calm cold-silver optical caustics.
  float dyDown = vUv.y - HORIZON_Y;
  float belowMask = smoothstep(-0.003, 0.007, dyDown) * latFeather * bottomFeather;

  if (belowMask > 0.001 && dyDown < 0.23) {
    float safeDyDown = max(dyDown, 0.0);
    float waterDepth = 0.060 / (safeDyDown + 0.030);

    // Calm multi-harmonic liquid ripples stretching naturally with perspective depth.
    float w1 = sin(waterDepth * 2.5 + vUv.x * 16.0 - uTime * 1.10);
    float w2 = sin(waterDepth * 5.4 - vUv.x * 28.0 + uTime * 0.76);
    float w3 = sin(waterDepth * 9.8 + vUv.x * 44.0 - uTime * 1.48);
    float ripple = w1 * 0.50 + w2 * 0.32 + w3 * 0.18;

    float dispU = ripple * (0.0020 + safeDyDown * 0.028);
    float refU = clamp(u + dispU, 0.0, 1.0);
    float refDy = safeDyDown * 1.68 + ripple * 0.004;

    // Reflections broaden softly with distance over dark still water.
    float widen = 0.06 + safeDyDown * 0.85;
    vec4 refVeil = evalFrostedVeil(refU, max(refDy, 0.0), colCount, widen, silkTex);

    float distFade = exp(-safeDyDown * 10.2) * (1.0 - smoothstep(0.018, 0.212, safeDyDown));
    float rippleBand = 0.76 + 0.24 * (w1 * 0.62 + w2 * 0.38);
    float refMask = belowMask * distFade * rippleBand;

    float refAccentMix = clamp(
      mix(
        allowAccent * centerFocus * exp(-safeDyDown * 16.0) * bassTrigger * 0.40 + awakenGlow * wideCenterFocus * 0.50 + customPresence * 0.78,
        0.74 + 0.14 * awakenGlow,
        fullCrimsonMode
      ),
      0.0,
      0.84
    );

    vec3 refMono = mix(vec3(0.082, 0.092, 0.112), vec3(0.285, 0.315, 0.365), clamp(refVeil.x * 0.74 + refVeil.z * 0.48, 0.0, 1.0));
    vec3 refAccent = mix(activeAccent * 0.30, activeAccent * 0.68, clamp(refVeil.x * 0.68 + refVeil.z * 0.48, 0.0, 1.0));
    vec3 refCol = mix(refMono, refAccent, refAccentMix);

    // Reflected shimmer of core threads in the dark mirror.
    refCol += mix(monoCore, accentCore, refAccentMix) * refVeil.z * 0.28 * glowTrim;

    float refRaw = clamp(refVeil.x * 0.64 + refVeil.y * 0.28 + refVeil.z * 0.28, 0.0, 1.0);
    float refA = clamp(pow(max(refRaw, 0.0001), 0.80) * (refRaw > 0.001 ? 1.0 : 0.0) * refMask * 1.15, 0.0, 0.82);
    if (refA > 0.001) {
      accumPremul += refCol * refA * (1.0 - accumAlpha * 0.50);
      accumAlpha = clamp(accumAlpha + refA * (1.0 - accumAlpha), 0.0, 0.95);
    }

    // Delicate, grounded cold-silver water caustic filaments (when particles enabled).
    if (uParticles == 1) {
      float causticLat = smoothstep(0.032, 0.165, vUv.x) * smoothstep(0.032, 0.165, 1.0 - vUv.x);
      float causticVert = smoothstep(0.0, 0.015, safeDyDown) * (1.0 - smoothstep(0.032, 0.214, safeDyDown));
      float floorLight = sampleFloorAudioLight(u);
      float causticGate = causticLat * causticVert * (0.24 + 0.76 * floorLight);

      if (causticGate > 0.004) {
        vec2 caust = evalWaterCaustics(safeDyDown, aspect);
        float cWeb = caust.x * causticGate;
        float cGlint = caust.y * causticGate;

        float caustAccentMix = clamp(
          mix(awakenGlow * wideCenterFocus * 0.52 + customPresence * 0.58, 0.62 + 0.18 * awakenGlow, fullCrimsonMode),
          0.0,
          0.80
        );
        vec3 caustNeutral = isCustom ? vec3(0.84, 0.88, 0.94) : vec3(0.88, 0.56, 0.60);
        vec3 caustTint = mix(monoCaustic, mix(min(activeAccent * 1.20, vec3(1.0)), caustNeutral, 0.35), caustAccentMix);
        vec3 caustNodeTint = mix(vec3(0.94, 0.97, 1.00), accentCore, caustAccentMix * 0.72);

        vec3 caustCol = mix(caustTint * 0.48, caustNodeTint * 0.84, clamp(cGlint * 1.60, 0.0, 1.0)) * glowTrim * (1.0 + 0.16 * beat);
        float caustA = clamp(cWeb * 0.68 + cGlint * 0.58, 0.0, 0.84);

        if (caustA > 0.002) {
          accumPremul += caustCol * caustA * (1.0 - accumAlpha * 0.26);
          accumAlpha = clamp(accumAlpha + caustA * (1.0 - accumAlpha), 0.0, 0.95);
        }
      }
    }
  }

  // 3. Crisp continuous moonlit water meniscus seamlessly uniting mist veils and reflection.
  float distHoriz = abs(vUv.y - HORIZON_Y);
  if (distHoriz < 0.038 && latFeather > 0.001) {
    float horizSpan = pow(max(sin(u * PI), 0.0001), 0.70) * latFeather;
    float localSpec = sampleSpecClean(u, colCount).a;
    float energyDrive = 0.32 + 0.68 * clamp(localSpec * 1.18 + energy * 0.35, 0.0, 1.0);

    float sharpLip = exp(-distHoriz * 240.0);
    float softBreath = exp(-distHoriz * 48.0) * 0.32;
    float meniscusMask = (sharpLip + softBreath) * horizSpan * energyDrive;

    float menAccentMix = clamp(
      mix(
        allowAccent * centerFocus * (bassTrigger * 0.48 + awakenGlow * 0.52) + customPresence * 0.62,
        0.66 + 0.18 * awakenGlow,
        fullCrimsonMode
      ),
      0.0,
      0.82
    );
    vec3 menCol = mix(vec3(0.76, 0.82, 0.90), accentCore, menAccentMix) * (0.76 + 0.20 * beat) * glowTrim;
    float menA = clamp(meniscusMask * 0.76, 0.0, 0.88);

    if (menA > 0.001) {
      accumPremul = accumPremul * (1.0 - menA * 0.40) + menCol * menA;
      accumAlpha = clamp(accumAlpha + menA * (1.0 - accumAlpha), 0.0, 0.94);
    }
  }

  // Final clean edge-to-void fade and strict premultiplied HDR linear output.
  float outA = clamp(accumAlpha * pres, 0.0, 1.0);
  if (outA < 0.0005) {
    fragColor = vec4(0.0);
    return;
  }

  vec3 hdrRgb = max(accumPremul / max(accumAlpha, 0.0005), vec3(0.0));
  fragColor = vec4(hdrRgb * outA, outA);
}
`;

  window.museItachiPbrShaders['mist-veil'] = Object.freeze({
    fragmentSource,
    bloomThreshold: 0.74,
    bloomIntensity: 0.54
  });
})();
