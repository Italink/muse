(() => {
  const FULLSCREEN_VERT = `#version 300 es
precision highp float;
out vec2 vUv;
void main() {
  vec2 pos = vec2((gl_VertexID & 1) << 2, (gl_VertexID & 2) << 1) - 1.0;
  vUv = pos * 0.5 + 0.5;
  gl_Position = vec4(pos, 0.0, 1.0);
}
`;

  const COMMON_GLSL = `
const float PI = 3.14159265359;
const float TAU = 6.28318530718;
const float CAM_Z = 3.20;
const float FOCAL = 3.20;
const float Z_NEAR = 0.50;
const float Z_FAR = 6.50;
const float SHADOW_HALF = 2.18;

float hash12(vec2 p) {
  vec3 p3 = fract(vec3(p.xyx) * 0.1031);
  p3 += dot(p3, p3.yzx + 33.33);
  return fract((p3.x + p3.y) * p3.z);
}

float valueNoise(vec2 p) {
  vec2 i = floor(p);
  vec2 f = fract(p);
  vec2 u = f * f * (3.0 - 2.0 * f);
  return mix(
    mix(hash12(i), hash12(i + vec2(1.0, 0.0)), u.x),
    mix(hash12(i + vec2(0.0, 1.0)), hash12(i + vec2(1.0, 1.0)), u.x),
    u.y
  );
}

float fbm3(vec2 p) {
  float s = 0.0;
  float a = 0.5;
  mat2 rot = mat2(0.80, -0.60, 0.60, 0.80);
  for (int i = 0; i < 3; i++) {
    s += a * valueNoise(p);
    p = rot * p * 2.03 + vec2(11.3, 5.7);
    a *= 0.5;
  }
  return s;
}

float fbm4(vec2 p) {
  float s = 0.0;
  float a = 0.5;
  mat2 rot = mat2(0.80, -0.60, 0.60, 0.80);
  for (int i = 0; i < 4; i++) {
    s += a * valueNoise(p);
    p = rot * p * 2.04 + vec2(13.7, 7.3);
    a *= 0.5;
  }
  return s;
}

void buildLightBasis(float angleDeg, float elevDeg, out vec3 L, out vec3 R, out vec3 U) {
  float az = angleDeg * PI / 180.0;
  float el = elevDeg * PI / 180.0;
  float cel = cos(el);
  L = normalize(vec3(cos(az) * cel, sin(az) * cel, sin(el)));
  R = normalize(cross(vec3(0.0, 0.0, 1.0), L));
  U = cross(L, R);
}

vec3 worldToLightClip(vec3 wp, vec3 L, vec3 R, vec3 U) {
  float lx = dot(wp, R) / SHADOW_HALF;
  float ly = dot(wp, U) / SHADOW_HALF;
  float lz = (1.50 - dot(wp, L)) / 3.00;
  return vec3(lx, ly, lz);
}

void computeRockRestPolar(vec4 polarSize, float baseR, float ringSeparation, out float rUniform, out float rRest, out float ringWarp) {
  float rMin = baseR + 0.015;
  float rMax = 2.08;
  rUniform = sqrt(mix(rMin * rMin, rMax * rMax, polarSize.x));
  float theta0 = polarSize.y;
  vec2 rawXY0 = vec2(cos(theta0), sin(theta0)) * rUniform;

  float macroWarp = (fbm3(rawXY0 * 0.82 + vec2(3.1, -1.9)) - 0.5) * 0.34
                  + sin(theta0 * 2.0 + rUniform * 1.4) * 0.08
                  + cos(theta0 * 3.0 - rUniform * 2.1) * 0.05;
  ringWarp = macroWarp;

  float dR = max(0.0, rUniform - rMin);
  float ringCoord = pow(dR / 1.68, 0.85) * 23.8;

  float sizeNorm = clamp((polarSize.z - 0.0007) / 0.0080, 0.0, 1.0);
  float spreadJitter = mix(0.68, 0.24, smoothstep(0.0, 0.55, sizeNorm));
  float radialJitter = (polarSize.w - 0.5) * spreadJitter;
  float staticRingPhase = ringCoord + macroWarp + radialJitter;

  float strayKeep = smoothstep(0.05, 0.26, polarSize.w);
  float sizeGather = mix(0.68, 1.05, smoothstep(0.05, 0.68, sizeNorm));
  float clumpMod = 0.84 + 0.32 * fbm3(rawXY0 * 1.35 + vec2(-4.2, 2.8));
  float localSpacing = mix(0.11, 0.16, clamp(dR / 1.65, 0.0, 1.0));
  float broadProfile = sin(staticRingPhase) * (0.72 + 0.28 * cos(staticRingPhase));
  float bandPull = localSpacing * 0.44 * ringSeparation * strayKeep * sizeGather * clumpMod;

  float organicDrift = (fbm3(rawXY0 * 2.4 + vec2(-1.8, 3.7)) - 0.5) * 0.032;
  rRest = max(rMin, rUniform + organicDrift - broadProfile * bandPull);
}
`;

  const STATIC_BAKE_FRAG = `#version 300 es
precision highp float;

layout(location = 0) out vec4 outStaticGeo;
layout(location = 1) out vec4 outStaticLook;

uniform float uDiscScale;
uniform float uRingSeparation;
uniform sampler2D uInitPolarTex;
uniform sampler2D uInitSeedTex;

${COMMON_GLSL}

void main() {
  ivec2 coord = ivec2(gl_FragCoord.xy);
  vec4 polar = texelFetch(uInitPolarTex, coord, 0);
  vec4 seed = texelFetch(uInitSeedTex, coord, 0);

  if (polar.z <= 0.0) {
    outStaticGeo = vec4(0.0);
    outStaticLook = vec4(0.0);
    return;
  }

  float baseR = 0.355 * uDiscScale;
  float rUniform;
  float rRest;
  float ringWarp;
  computeRockRestPolar(polar, baseR, uRingSeparation, rUniform, rRest, ringWarp);

  float theta0 = polar.y;
  vec2 worldXY = vec2(cos(theta0), sin(theta0)) * rRest;
  vec2 veinWarp = vec2(
    fbm3(worldXY * 0.78 + vec2(2.4, -3.1)),
    fbm3(worldXY * 0.78 + vec2(-4.7, 1.8))
  ) - 0.5;
  vec2 warpedXY = worldXY + veinWarp * 0.58;
  float veinFieldA = fbm3(warpedXY * 0.92 + vec2(1.7, 4.3));
  float veinFieldB = fbm3(warpedXY * 1.18 + vec2(-5.2, -2.6));
  vec2 spatialUv = clamp(warpedXY / 2.35 * 0.5 + 0.5 + (seed.xy - 0.5) * 0.09, 0.02, 0.98);
  float matRoll = fract(seed.x * 13.71 + seed.y * 7.13 + seed.z * 3.17);

  outStaticGeo = vec4(rRest, ringWarp, veinFieldA, veinFieldB);
  outStaticLook = vec4(spatialUv, matRoll, 1.0);
}
`;

  const PHYSICS_FRAG = `#version 300 es
precision highp float;

layout(location = 0) out vec4 outPosVel;
layout(location = 1) out vec4 outRotSpin;

uniform float uDt;
uniform float uTime;
uniform float uMotionMode;
uniform float uDiscScale;
uniform float uAngularMod;
uniform float uRockScale;
uniform float uBounceStrength;
uniform float uRockMotion;
uniform float uSpinStrength;
uniform int uHeroPerProto;
uniform int uFinePerProto;

uniform sampler2D uPrevPosTex;
uniform sampler2D uPrevRotTex;
uniform sampler2D uInitPolarTex;
uniform sampler2D uInitSeedTex;
uniform sampler2D uStaticGeoTex;
uniform sampler2D uRadialSpecTex;
uniform sampler2D uAngularTex;

const float TAU = 6.28318530718;

float hash12(vec2 p) {
  vec3 p3 = fract(vec3(p.xyx) * 0.1031);
  p3 += dot(p3, p3.yzx + 33.33);
  return fract((p3.x + p3.y) * p3.z);
}

void main() {
  ivec2 coord = ivec2(gl_FragCoord.xy);
  int rockId = coord.y * 512 + coord.x;
  bool activeRock = false;
  if (rockId < 19200) {
    activeRock = (rockId - (rockId / 3200) * 3200) < uHeroPerProto;
  } else if (rockId < 184200) {
    int fineId = rockId - 19200;
    activeRock = (fineId - (fineId / 27500) * 27500) < uFinePerProto;
  }
  if (!activeRock) {
    outPosVel = texelFetch(uPrevPosTex, coord, 0);
    outRotSpin = texelFetch(uPrevRotTex, coord, 0);
    return;
  }

  vec4 stPos = texelFetch(uPrevPosTex, coord, 0);
  vec4 stRot = texelFetch(uPrevRotTex, coord, 0);
  vec4 polar = texelFetch(uInitPolarTex, coord, 0);
  vec4 seed = texelFetch(uInitSeedTex, coord, 0);
  vec4 geo = texelFetch(uStaticGeoTex, coord, 0);

  if (polar.z <= 0.0) {
    outPosVel = vec4(0.0);
    outRotSpin = vec4(0.0);
    return;
  }

  float baseR = 0.355 * uDiscScale;
  float rMin = baseR + 0.015;
  float rRest = geo.x;
  float ringWarp = geo.y;

  float z = stPos.x;
  float vz = stPos.y;
  float thetaOff = stPos.z;
  float vTheta = stPos.w;

  float rollAng = stRot.x;
  float omegaRoll = stRot.y;
  float yawSpin = stRot.z;
  float omegaYaw = stRot.w;

  float size = polar.z * uRockScale;
  float specU = pow(clamp((rRest - rMin) / 1.52 + ringWarp * 0.010, 0.0, 1.0), 0.82);
  float waveU = clamp((rRest - rMin) / 1.72 + ringWarp * 0.015, 0.0, 1.0);
  float sampleU = (uMotionMode > 0.5 && uMotionMode < 1.5) ? waveU : specU;

  vec4 spec = texture(uRadialSpecTex, vec2(sampleU, 0.5));
  float specInst = spec.r;
  float specOnset = spec.g;
  float wavePulse = spec.a;

  float drive = specInst;
  float onset = specOnset;
  if (uMotionMode > 0.5 && uMotionMode < 1.5) {
    drive = wavePulse;
    onset = max(0.0, wavePulse - 0.18) * 1.35;
  } else if (uMotionMode >= 1.5) {
    drive = specInst * 0.80 + wavePulse * 0.48;
    onset = max(specOnset * 0.85, max(0.0, wavePulse - 0.18) * 0.95);
  }

  float thetaLive = polar.y + thetaOff;
  float angU = fract(thetaLive / TAU + 0.5);
  vec4 angData = texture(uAngularTex, vec2(angU, 0.5));

  float dt = clamp(uDt, 0.0, 0.025);
  float gravity = 3.4;

  if (z <= 0.00015) {
    z = 0.0;
    float gf = exp(-dt * 12.5);
    omegaRoll *= gf;
    omegaYaw *= gf;
    vTheta *= gf;
    if (abs(omegaRoll) < 0.10) omegaRoll = 0.0;
    if (abs(omegaYaw) < 0.10) omegaYaw = 0.0;
    if (abs(vTheta) < 0.0025) vTheta = 0.0;

    float angFactor = 0.72 + 0.52 * angData.r * uAngularMod;
    float trigger = (drive * 0.68 + onset * 1.50) * angFactor;
    float timeSlot = floor(uTime * 18.0);
    float jitter = hash12(vec2(float(coord.x) + timeSlot * 1.37, float(coord.y) * 1.73 + timeSlot * 0.91));
    float sizeNorm = clamp(size / 0.0055, 0.0, 1.0);
    float threshold = mix(0.10, 0.48, jitter) * mix(0.74, 1.34, sizeNorm);

    if (trigger > threshold && dt > 0.0) {
      float excess = clamp((trigger - threshold) * 1.60, 0.0, 1.65);
      float massF = clamp(1.38 - size * 108.0, 0.34, 1.26);
      float randA = hash12(vec2(float(coord.x) * 0.73 + uTime * 3.17, float(coord.y) * 1.19));
      float randB = hash12(vec2(float(coord.y) * 0.89 + uTime * 2.71, float(coord.x) * 1.41));
      float chiral = randA < 0.5 ? -1.0 : 1.0;

      vz = (0.28 + excess * 0.72) * massF * mix(0.72, 1.28, randB) * uBounceStrength;

      float launchSpin = clamp(0.45 + uBounceStrength * 1.00, 0.45, 2.00);
      omegaRoll = (6.8 + excess * 16.8) * massF * mix(0.72, 1.32, seed.x) * uRockMotion * launchSpin;
      omegaYaw = (5.2 + excess * 15.2) * chiral * massF * mix(0.65, 1.35, randB) * uRockMotion * launchSpin;
      vTheta = ((0.064 + excess * 0.26) * massF / max(rRest, 0.36)) * uSpinStrength * launchSpin;
    }
  }

  if (z > 0.00015 || vz > 0.0) {
    vz -= gravity * dt;
    z += vz * dt;

    float airDrag = exp(-dt * 0.55);
    omegaRoll *= airDrag;
    omegaYaw *= airDrag;
    vTheta *= airDrag;

    rollAng += omegaRoll * dt;
    yawSpin += omegaYaw * dt;
    thetaOff += vTheta * dt;

    if (z <= 0.0) {
      z = 0.0;
      if (vz < -0.085) {
        vz = -vz * 0.24;
        omegaRoll *= 0.38;
        omegaYaw *= 0.38;
        vTheta *= 0.38;
      } else {
        vz = 0.0;
        omegaRoll *= 0.22;
        omegaYaw *= 0.22;
        vTheta *= 0.22;
      }
    } else if (z > 0.22) {
      z = 0.22;
      if (vz > 0.0) vz = 0.0;
    }
  } else {
    rollAng += omegaRoll * dt;
    yawSpin += omegaYaw * dt;
    thetaOff += vTheta * dt;
  }

  outPosVel = vec4(z, vz, thetaOff, vTheta);
  outRotSpin = vec4(rollAng, omegaRoll, yawSpin, omegaYaw);
}
`;

  const SURFACE_GBUF_FRAG = `#version 300 es
precision highp float;

in vec2 vUv;

layout(location = 0) out vec4 gAlbedoMetal;
layout(location = 1) out vec4 gNormalRough;
layout(location = 2) out vec4 gWorldPosMat;

uniform vec2 uResolution;
uniform float uDiscScale;
uniform float uEngraveDepth;
uniform float uLyricMix;
uniform vec3 uSurfaceColor;
uniform sampler2D uEngraveTex;

${COMMON_GLSL}

float sampleEngraveHeight(vec2 discUv) {
  if (discUv.x < 0.0 || discUv.x > 1.0 || discUv.y < 0.0 || discUv.y > 1.0) return 0.0;
  vec4 e = texture(uEngraveTex, discUv);
  float mainH = e.r;
  float lyricH = mix(e.g, e.b, uLyricMix);
  return max(mainH, lyricH * 0.88);
}

float evalPlaneMicroHeight(vec2 p) {
  float broad = fbm3(p * 8.5 + vec2(3.1, -1.7)) * 0.50;
  float med = fbm4(p * 34.0 - vec2(5.4, 2.3)) * 0.34;
  float fine = (valueNoise(p * 145.0) * 0.65 + valueNoise(p * 340.0) * 0.35) * 0.16;
  return broad + med + fine;
}

void main() {
  float minDim = min(uResolution.x, uResolution.y);
  vec2 aspect = uResolution / minDim;
  vec2 ndc = vUv * 2.0 - 1.0;
  vec2 wpXY = ndc * aspect;
  float baseR = 0.355 * uDiscScale;

  vec3 worldPos = vec3(wpXY, 0.0);
  float ndcZ = ((CAM_Z - Z_NEAR) / (Z_FAR - Z_NEAR)) * 2.0 - 1.0;
  gl_FragDepth = ndcZ * 0.5 + 0.5;

  float r = length(wpXY);
  float inCenter = smoothstep(baseR + 0.012, baseR - 0.012, r);
  float surfaceLuma = dot(uSurfaceColor, vec3(0.2126, 0.7152, 0.0722));
  float isDark = smoothstep(0.26, 0.08, surfaceLuma);

  float eps = 0.0026;
  float hC = evalPlaneMicroHeight(wpXY);
  float hX = evalPlaneMicroHeight(wpXY + vec2(eps, 0.0)) - evalPlaneMicroHeight(wpXY - vec2(eps, 0.0));
  float hY = evalPlaneMicroHeight(wpXY + vec2(0.0, eps)) - evalPlaneMicroHeight(wpXY - vec2(0.0, eps));

  float reliefAmp = mix(0.32, 0.07, inCenter);
  vec3 N = normalize(vec3(-hX * reliefAmp / (2.0 * eps) * 0.016, -hY * reliefAmp / (2.0 * eps) * 0.016, 1.0));

  float bezelDist = r - baseR;
  float bezelBand = exp(-pow(bezelDist / 0.0068, 2.0));
  vec2 radDir = r > 0.0001 ? (wpXY / r) : vec2(1.0, 0.0);
  float bezelSlope = -bezelDist / 0.0068 * bezelBand;
  N = normalize(N + vec3(radDir * bezelSlope * 0.28, 0.0));

  float microGrain = valueNoise(wpXY * 290.0) - 0.5;
  float fineSand = valueNoise(wpXY * 560.0) - 0.5;
  float stonePore = fbm3(wpXY * 16.0 + vec2(7.2, -4.1)) - 0.5;
  float mineralSpeck = smoothstep(0.84, 0.985, valueNoise(wpXY * 510.0)) * (1.0 - inCenter * 0.85);

  float discSatin = inCenter * (0.04 * (1.0 - r / max(baseR, 0.01)));
  float bezelShade = 1.0 - exp(-pow((bezelDist + 0.004) / 0.0085, 2.0)) * mix(0.09, 0.24, isDark);

  vec3 baseSurface = mix(uSurfaceColor, uSurfaceColor * mix(0.95, 1.75, isDark), inCenter * 0.72);
  vec3 albedo = baseSurface * bezelShade * (1.0 + (hC - 0.5) * 0.075 + microGrain * 0.036 + fineSand * 0.024 + stonePore * 0.038 + discSatin);
  albedo += vec3(mineralSpeck * mix(0.022, 0.012, isDark));

  float roughness = clamp(
    mix(0.84, 0.62, inCenter) + (0.5 - hC) * 0.14 + microGrain * 0.07 - mineralSpeck * 0.38,
    0.36, 0.95
  );
  float metallic = mix(0.03, 0.08, isDark) + mineralSpeck * mix(0.10, 0.42, isDark) + bezelBand * 0.06;
  float matId = mix(0.0, 0.5, inCenter);

  if (r < baseR) {
    vec2 discUv = vec2(wpXY.x / (baseR * 2.0) + 0.5, 0.5 - wpXY.y / (baseR * 2.0));
    float eC = sampleEngraveHeight(discUv);
    if (eC > 0.001 || r < baseR * 0.90) {
      float te = 1.25 / 1024.0;
      float eL = sampleEngraveHeight(discUv - vec2(te, 0.0));
      float eR = sampleEngraveHeight(discUv + vec2(te, 0.0));
      float eU = sampleEngraveHeight(discUv - vec2(0.0, te));
      float eD = sampleEngraveHeight(discUv + vec2(0.0, te));
      float eUL = sampleEngraveHeight(discUv + vec2(-te, -te));
      float eUR = sampleEngraveHeight(discUv + vec2(te, -te));
      float eDL = sampleEngraveHeight(discUv + vec2(-te, te));
      float eDR = sampleEngraveHeight(discUv + vec2(te, te));

      float gx = (eR - eL) * 2.0 + (eUR - eUL) + (eDR - eDL);
      float gy = (eD - eU) * 2.0 + (eDL - eUL) + (eDR - eUR);

      float dScale = 1.82 * uEngraveDepth;
      vec3 engraveN = normalize(vec3(gx * dScale, -gy * dScale, 1.0));
      float grooveMask = smoothstep(0.07, 0.50, eC);

      N = normalize(mix(N, engraveN, smoothstep(0.004, 0.13, length(vec2(gx, gy)) + grooveMask * 0.22)));

      vec3 carvedTint = surfaceLuma > 0.25
        ? uSurfaceColor * 0.66
        : mix(uSurfaceColor + vec3(0.11, 0.12, 0.14), vec3(0.32, 0.34, 0.38), 0.62);
      albedo = mix(albedo, carvedTint, grooveMask * 0.90);
      roughness = mix(roughness, surfaceLuma > 0.25 ? 0.54 : 0.36, grooveMask);
      metallic = mix(metallic, surfaceLuma > 0.25 ? 0.08 : 0.44, grooveMask);
    }
  }

  gAlbedoMetal = vec4(clamp(albedo, 0.0, 1.0), metallic);
  gNormalRough = vec4(N, roughness);
  gWorldPosMat = vec4(worldPos, matId);
}
`;

  const ROCK_TRANSFORM_GLSL = `
mat3 axisAngleMatrix(vec3 axis, float angle) {
  float c = cos(angle);
  float s = sin(angle);
  float oc = 1.0 - c;
  return mat3(
    oc * axis.x * axis.x + c,          oc * axis.x * axis.y - axis.z * s, oc * axis.z * axis.x + axis.y * s,
    oc * axis.x * axis.y + axis.z * s, oc * axis.y * axis.y + c,          oc * axis.y * axis.z - axis.x * s,
    oc * axis.z * axis.x - axis.y * s, oc * axis.y * axis.z + axis.x * s, oc * axis.z * axis.z + c
  );
}

struct RockTransform {
  vec3 worldPos;
  vec3 worldNormal;
  vec3 localPos;
};

RockTransform computeRockTransform(
  vec3 aLocalPos,
  vec3 aLocalNorm,
  vec4 aPolarSize,
  vec4 aAxisOrbit,
  vec4 aColorSeed,
  ivec2 stCoord,
  float rRest,
  float rockScale,
  float isGeometric,
  sampler2D statePosTex,
  sampler2D stateRotTex
) {
  vec4 stPos = texelFetch(statePosTex, stCoord, 0);
  vec4 stRot = texelFetch(stateRotTex, stCoord, 0);

  float bounceZ = stPos.x;
  float thetaOff = stPos.z;
  float rollAngle = stRot.x;
  float yawSpin = stRot.z;

  float theta0 = aPolarSize.y;
  vec2 radDir0 = vec2(cos(theta0), sin(theta0));
  vec2 tanDir0 = vec2(-radDir0.y, radDir0.x);

  float theta = theta0 + thetaOff;
  vec2 radDir2 = vec2(cos(theta), sin(theta));

  float size = aPolarSize.z * rockScale;
  mat3 Mshape = mat3(1.0);
  mat3 MshapeInvT = mat3(1.0);
  if (isGeometric < 0.5) {
    vec3 nonUni = vec3(
      mix(0.68, 1.44, aColorSeed.x),
      mix(0.66, 1.40, aColorSeed.y),
      mix(0.42, 1.06, aPolarSize.w)
    );
    float shearXY = (aColorSeed.z - 0.5) * 0.44;
    float shearXZ = (aColorSeed.w - 0.5) * 0.38;
    Mshape = mat3(
      nonUni.x,           0.0,      0.0,
      shearXY * nonUni.y, nonUni.y, 0.0,
      shearXZ * nonUni.z, 0.0,      nonUni.z
    );
    MshapeInvT = mat3(
      1.0 / nonUni.x, -shearXY / nonUni.x, -shearXZ / nonUni.x,
      0.0,             1.0 / nonUni.y,      0.0,
      0.0,             0.0,                 1.0 / nonUni.z
    );
  }

  float yaw0 = aAxisOrbit.w * TAU;
  float tiltAngle = (aAxisOrbit.x * 0.5 + 0.5) * mix(0.72, 0.56, isGeometric);
  vec3 tiltAxis = normalize(vec3(aAxisOrbit.y, aAxisOrbit.z, 0.0001));
  mat3 Rbase0 = axisAngleMatrix(vec3(0.0, 0.0, 1.0), yaw0) * axisAngleMatrix(tiltAxis, tiltAngle);

  float skewAng = (aColorSeed.w - 0.5) * 0.48;
  float cSkew = cos(skewAng);
  float sSkew = sin(skewAng);
  vec2 baseRoll2 = normalize(tanDir0 * 0.74 - radDir0 * 0.67);
  vec2 rollAxis2 = vec2(baseRoll2.x * cSkew - baseRoll2.y * sSkew, baseRoll2.x * sSkew + baseRoll2.y * cSkew);
  vec3 rollAxis0 = vec3(rollAxis2, 0.0);

  mat3 Rroll0 = axisAngleMatrix(rollAxis0, rollAngle);
  mat3 RspinOrbit = axisAngleMatrix(vec3(0.0, 0.0, 1.0), yawSpin + thetaOff);
  mat3 R = RspinOrbit * Rroll0 * Rbase0;

  mat3 Mtotal = R * Mshape;
  vec3 rowZ = vec3(Mtotal[0].z, Mtotal[1].z, Mtotal[2].z);
  float supportZ = length(rowZ) * size * mix(0.84, 0.78, isGeometric);

  vec2 centerXY = radDir2 * rRest;
  float centerZ = supportZ + bounceZ;

  vec3 wp = vec3(centerXY, centerZ) + (Mtotal * aLocalPos) * size;
  vec3 wn = normalize((R * MshapeInvT) * aLocalNorm);

  RockTransform rt;
  rt.worldPos = wp;
  rt.worldNormal = wn;
  rt.localPos = aLocalPos;
  return rt;
}
`;

  const SHADOW_VERT = `#version 300 es
precision highp float;

layout(location = 0) in vec3 aLocalPos;
layout(location = 1) in vec3 aLocalNorm;
layout(location = 2) in vec4 aPolarSize;
layout(location = 3) in vec4 aAxisOrbit;
layout(location = 4) in vec4 aColorSeed;

uniform int uInstanceOffset;
uniform float uRockScale;
uniform float uIsGeometric;
uniform float uLightAngle;
uniform float uLightElevation;

uniform sampler2D uStatePosTex;
uniform sampler2D uStateRotTex;
uniform sampler2D uStaticGeoTex;

out float vLightDepth;

${COMMON_GLSL}
${ROCK_TRANSFORM_GLSL}

void main() {
  int rockId = uInstanceOffset + gl_InstanceID;
  ivec2 stCoord = ivec2(rockId & 511, rockId >> 9);
  float rRest = texelFetch(uStaticGeoTex, stCoord, 0).x;
  RockTransform rt = computeRockTransform(
    aLocalPos, aLocalNorm, aPolarSize, aAxisOrbit, aColorSeed,
    stCoord, rRest, uRockScale, uIsGeometric,
    uStatePosTex, uStateRotTex
  );

  vec3 L;
  vec3 R;
  vec3 U;
  buildLightBasis(uLightAngle, uLightElevation, L, R, U);
  vec3 lclip = worldToLightClip(rt.worldPos, L, R, U);
  vLightDepth = lclip.z;
  gl_Position = vec4(lclip.x, lclip.y, lclip.z * 2.0 - 1.0, 1.0);
}
`;

  const SHADOW_FRAG = `#version 300 es
precision highp float;
void main() {}
`;

  const ROCK_GBUF_VERT = `#version 300 es
precision highp float;

layout(location = 0) in vec3 aLocalPos;
layout(location = 1) in vec3 aLocalNorm;
layout(location = 2) in vec4 aPolarSize;
layout(location = 3) in vec4 aAxisOrbit;
layout(location = 4) in vec4 aColorSeed;

uniform vec2 uResolution;
uniform int uInstanceOffset;
uniform float uRockScale;
uniform float uIsGeometric;
uniform float uPaletteStrength;
uniform float uColorModeId;
uniform vec3 uSurfaceColor;

uniform sampler2D uStatePosTex;
uniform sampler2D uStateRotTex;
uniform sampler2D uStaticGeoTex;
uniform sampler2D uStaticLookTex;
uniform sampler2D uSwatchTex;

out vec3 vWorldPos;
out vec3 vWorldNormal;
out vec3 vLocalPos;
out vec3 vAlbedo;
out float vMetallic;
out float vRoughness;
out float vMatKind;

${COMMON_GLSL}
${ROCK_TRANSFORM_GLSL}

void main() {
  float minDim = min(uResolution.x, uResolution.y);
  vec2 aspect = uResolution / minDim;
  int rockId = uInstanceOffset + gl_InstanceID;
  ivec2 stCoord = ivec2(rockId & 511, rockId >> 9);
  vec4 staticGeo = texelFetch(uStaticGeoTex, stCoord, 0);
  vec4 staticLook = texelFetch(uStaticLookTex, stCoord, 0);

  RockTransform rt = computeRockTransform(
    aLocalPos, aLocalNorm, aPolarSize, aAxisOrbit, aColorSeed,
    stCoord, staticGeo.x, uRockScale, uIsGeometric,
    uStatePosTex, uStateRotTex
  );

  float depth = max(0.35, CAM_Z - rt.worldPos.z);
  vec2 ndc = (rt.worldPos.xy * (FOCAL / depth)) / aspect;
  float ndcZ = ((depth - Z_NEAR) / (Z_FAR - Z_NEAR)) * 2.0 - 1.0;
  gl_Position = vec4(ndc * depth, ndcZ * depth, depth);

  float veinFieldA = staticGeo.z;
  float veinFieldB = staticGeo.w;
  vec2 spatialUv = staticLook.xy;
  float matRoll = staticLook.z;

  float crystalCut = mix(0.89, 0.55, uIsGeometric);
  float metalCut = mix(0.955, 0.90, uIsGeometric);
  float isCrystal = step(crystalCut, matRoll) * (1.0 - step(metalCut, matRoll));
  float isRareMetal = step(metalCut, matRoll);

  vec4 swSpatial = texture(uSwatchTex, spatialUv);
  vec4 swRand = texture(uSwatchTex, aColorSeed.xy);
  vec3 swLinearSpatial = pow(clamp(swSpatial.rgb, 0.0, 1.0), vec3(2.2));
  vec3 swLinearRand = pow(clamp(swRand.rgb, 0.0, 1.0), vec3(2.2));

  if (uColorModeId < 0.5) {
    float toneCloud = smoothstep(0.32, 0.72, veinFieldA);
    vec3 warmAlabaster = vec3(0.86, 0.83, 0.78);
    vec3 warmLimestone = vec3(0.56, 0.54, 0.51);
    vec3 slateAccent = vec3(0.30, 0.31, 0.33);
    vec3 baseCol = mix(warmLimestone, warmAlabaster, toneCloud * 0.68 + aColorSeed.x * 0.32);
    baseCol = mix(baseCol, slateAccent, smoothstep(0.66, 0.86, veinFieldB) * 0.55);
    vec3 quartzCol = mix(vec3(0.88, 0.92, 0.97), vec3(0.97, 0.94, 0.89), aColorSeed.y);
    vec3 metalCol = aColorSeed.w > 0.5 ? vec3(0.88, 0.78, 0.58) : vec3(0.84, 0.86, 0.90);
    vAlbedo = mix(baseCol, quartzCol, isCrystal * 0.88);
    vAlbedo = mix(vAlbedo, metalCol, isRareMetal);
    vMetallic = mix(0.04, 0.14, isCrystal) + isRareMetal * 0.88;
    vRoughness = mix(mix(0.64, 0.86, aColorSeed.z), mix(0.08, 0.20, aColorSeed.w), max(isCrystal, isRareMetal));
  } else if (uColorModeId < 1.5) {
    vec3 coherentArt = mix(swLinearSpatial, swLinearRand, 0.22);
    float luma = dot(coherentArt, vec3(0.2126, 0.7152, 0.0722));
    vec3 satArt = clamp(mix(vec3(luma), coherentArt, uPaletteStrength * 1.15), 0.02, 0.98);
    float veinMask = smoothstep(0.38, 0.68, veinFieldA + (aColorSeed.z - 0.5) * 0.22);
    vec3 stoneHost = uSurfaceColor * mix(0.42, 0.92, aColorSeed.x);
    vec3 col = mix(stoneHost, satArt, 0.42 + 0.58 * veinMask);
    vec3 crystalCol = clamp(satArt * 1.28 + vec3(0.10), 0.04, 1.0);
    vec3 metalCol = mix(vec3(0.90, 0.84, 0.74), satArt * 1.15 + vec3(0.12), 0.55);
    vAlbedo = mix(col, crystalCol, isCrystal * 0.88);
    vAlbedo = mix(vAlbedo, metalCol, isRareMetal);
    vMetallic = mix(0.06, 0.16, isCrystal) + isRareMetal * 0.86;
    vRoughness = mix(mix(0.56, 0.84, aColorSeed.z), mix(0.07, 0.18, aColorSeed.w), max(isCrystal, isRareMetal));
  } else if (uColorModeId < 2.5) {
    float veinMask = smoothstep(0.36, 0.72, veinFieldA + (aColorSeed.z - 0.5) * 0.20);
    float microTone = mix(0.74, 1.12, aColorSeed.y);
    vec3 carbonBase = vec3(0.00293) * mix(0.85, 4.2, aColorSeed.x);
    vec3 titaniumMid = vec3(0.375) * mix(0.45, 1.05, aColorSeed.x) * microTone;
    vec3 matteCol = mix(carbonBase, titaniumMid, clamp(veinMask * 0.72 * uPaletteStrength, 0.0, 1.0));

    vec3 smokyQuartz = mix(vec3(0.14), vec3(0.48), 0.30 + 0.70 * veinMask) * microTone;
    vec3 brushedSilver = mix(vec3(0.54), vec3(0.82), aColorSeed.w);

    vAlbedo = mix(matteCol, smokyQuartz, isCrystal);
    vAlbedo = mix(vAlbedo, brushedSilver, isRareMetal);
    vMetallic = clamp(mix(0.08 + veinMask * 0.12, 0.18, isCrystal) + isRareMetal * 0.86, 0.05, 0.95);
    vRoughness = mix(
      mix(0.54, 0.84, aColorSeed.z),
      mix(0.06, 0.16, aColorSeed.w),
      max(isCrystal, isRareMetal)
    );
  } else {
    float veinMask = smoothstep(0.44, 0.72, veinFieldA + (aColorSeed.z - 0.5) * 0.20);
    vec3 col = mix(swLinearSpatial, swLinearRand, veinMask * 0.55);
    float luma = dot(col, vec3(0.2126, 0.7152, 0.0722));
    vec3 satCol = clamp(mix(vec3(luma), col, uPaletteStrength), 0.02, 0.98);
    vAlbedo = mix(satCol, clamp(satCol * 1.25 + vec3(0.10), 0.04, 1.0), isCrystal * 0.80);
    vAlbedo = mix(vAlbedo, vec3(0.90, 0.86, 0.78), isRareMetal * 0.75);
    vMetallic = mix(0.08, 0.16, isCrystal) + isRareMetal * 0.84;
    vRoughness = mix(mix(0.54, 0.84, aColorSeed.z), mix(0.07, 0.18, aColorSeed.w), max(isCrystal, isRareMetal));
  }

  vMatKind = isCrystal > 0.5 ? 2.0 : 1.0;
  vWorldPos = rt.worldPos;
  vWorldNormal = rt.worldNormal;
  vLocalPos = rt.localPos;
}
`;

  const ROCK_GBUF_FRAG = `#version 300 es
precision highp float;

in vec3 vWorldPos;
in vec3 vWorldNormal;
in vec3 vLocalPos;
in vec3 vAlbedo;
in float vMetallic;
in float vRoughness;
in float vMatKind;

uniform float uIsGeometric;

layout(location = 0) out vec4 gAlbedoMetal;
layout(location = 1) out vec4 gNormalRough;
layout(location = 2) out vec4 gWorldPosMat;

float hash12(vec2 p) {
  vec3 p3 = fract(vec3(p.xyx) * 0.1031);
  p3 += dot(p3, p3.yzx + 33.33);
  return fract((p3.x + p3.y) * p3.z);
}

float valueNoise(vec2 p) {
  vec2 i = floor(p);
  vec2 f = fract(p);
  vec2 u = f * f * (3.0 - 2.0 * f);
  return mix(
    mix(hash12(i), hash12(i + vec2(1.0, 0.0)), u.x),
    mix(hash12(i + vec2(0.0, 1.0)), hash12(i + vec2(1.0, 1.0)), u.x),
    u.y
  );
}

void main() {
  vec3 N = normalize(vWorldNormal);
  float isCrystal = step(1.5, vMatKind);
  float bumpScale = uIsGeometric > 0.5 ? mix(0.035, 0.0, isCrystal) : 0.14;
  float grainAmp = uIsGeometric > 0.5 ? mix(0.04, 0.0, isCrystal) : 0.10;

  vec3 col = vAlbedo;
  float rough = vRoughness;
  if (bumpScale > 0.001 || grainAmp > 0.001) {
    vec2 rockUv = vLocalPos.xy * 11.0 + vLocalPos.z * 7.3;
    float g1 = valueNoise(rockUv) - 0.5;
    if (bumpScale > 0.001) {
      float gx = valueNoise(rockUv + vec2(0.25, 0.0)) - valueNoise(rockUv - vec2(0.25, 0.0));
      float gy = valueNoise(rockUv + vec2(0.0, 0.25)) - valueNoise(rockUv - vec2(0.0, 0.25));
      vec3 upRef = abs(N.z) < 0.9 ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0);
      vec3 T = normalize(cross(upRef, N));
      vec3 B = cross(N, T);
      N = normalize(N + (T * gx + B * gy) * bumpScale);
    }
    col = clamp(vAlbedo * (1.0 + g1 * grainAmp), 0.0, 1.0);
    rough = clamp(vRoughness + g1 * grainAmp, 0.06, 0.95);
  }

  gAlbedoMetal = vec4(col, vMetallic);
  gNormalRough = vec4(N, rough);
  gWorldPosMat = vec4(vWorldPos, vMatKind);
}
`;

  const GTAO_FRAG = `#version 300 es
precision highp float;

in vec2 vUv;
out vec4 fragColor;

uniform vec2 uResolution;
uniform float uAoStrength;
uniform sampler2D uNormalRoughTex;
uniform sampler2D uWorldPosMatTex;

const float TAU = 6.28318530718;

float ign(vec2 p) {
  return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715))));
}

void main() {
  if (uAoStrength <= 0.001) {
    fragColor = vec4(1.0, 0.0, 0.0, 1.0);
    return;
  }

  vec4 wpMat = texture(uWorldPosMatTex, vUv);
  vec3 P = wpMat.xyz;
  vec3 N = normalize(texture(uNormalRoughTex, vUv).xyz);

  float minDim = min(uResolution.x, uResolution.y);
  vec2 texel = 1.0 / uResolution;
  float worldRadius = 0.068;
  float screenRadiusPx = clamp(worldRadius * (minDim * 0.5), 5.0, 32.0);

  float rot = ign(gl_FragCoord.xy) * TAU;
  float occ = 0.0;
  const int DIRS = 6;
  const int STEPS = 3;

  for (int d = 0; d < DIRS; d++) {
    float ang = rot + (float(d) / float(DIRS)) * TAU;
    vec2 dir = vec2(cos(ang), sin(ang));
    float maxH = 0.0;

    for (int s = 1; s <= STEPS; s++) {
      float frac = (float(s) - 0.35) / float(STEPS);
      vec2 suv = vUv + dir * (frac * screenRadiusPx) * texel;
      if (suv.x < 0.0 || suv.x > 1.0 || suv.y < 0.0 || suv.y > 1.0) continue;
      vec3 sp = texture(uWorldPosMatTex, suv).xyz;
      vec3 v = sp - P;
      float dist = length(v);
      if (dist < 0.0012 || dist > worldRadius * 1.45) continue;
      float ndotv = dot(N, v / dist);
      float falloff = clamp(1.0 - (dist / (worldRadius * 1.45)), 0.0, 1.0);
      float horizon = max(0.0, ndotv - 0.12) * falloff * falloff;
      maxH = max(maxH, horizon);
    }
    occ += maxH;
  }

  occ /= float(DIRS);
  float ao = clamp(1.0 - occ * (1.95 * uAoStrength), 0.16, 1.0);
  fragColor = vec4(ao, P.z, 0.0, 1.0);
}
`;

  const GTAO_BLUR_FRAG = `#version 300 es
precision highp float;

in vec2 vUv;
out vec4 fragColor;

uniform vec2 uTexelStep;
uniform sampler2D uAoTex;

void main() {
  vec2 center = texture(uAoTex, vUv).rg;
  float sum = center.r * 0.24;
  float wSum = 0.24;
  const float weights[4] = float[4](0.20, 0.12, 0.05, 0.01);

  for (int i = 1; i <= 4; i++) {
    vec2 off = uTexelStep * float(i);
    vec2 sPos = texture(uAoTex, vUv + off).rg;
    vec2 sNeg = texture(uAoTex, vUv - off).rg;

    float wPos = weights[i - 1] * exp(-abs(sPos.g - center.g) * 60.0);
    float wNeg = weights[i - 1] * exp(-abs(sNeg.g - center.g) * 60.0);

    sum += sPos.r * wPos + sNeg.r * wNeg;
    wSum += wPos + wNeg;
  }

  fragColor = vec4(sum / max(wSum, 0.0001), center.g, 0.0, 1.0);
}
`;

  const DEFERRED_LIGHT_FRAG = `#version 300 es
precision highp float;

in vec2 vUv;
out vec4 fragColor;

uniform float uLightAngle;
uniform float uLightElevation;
uniform float uShadowSoftness;
uniform vec2 uResolution;
uniform vec3 uSurfaceColor;

uniform sampler2D uAlbedoMetalTex;
uniform sampler2D uNormalRoughTex;
uniform sampler2D uWorldPosMatTex;
uniform sampler2D uAoTex;
uniform highp sampler2DShadow uShadowMap;

${COMMON_GLSL}

const vec2 POISSON8[8] = vec2[8](
  vec2(-0.7071,  0.7071),
  vec2(-0.0000, -0.8750),
  vec2( 0.5303,  0.5303),
  vec2(-0.6250, -0.0000),
  vec2( 0.3536, -0.3536),
  vec2(-0.0000,  0.3750),
  vec2(-0.1768, -0.1768),
  vec2( 0.8750, -0.0000)
);

float ign(vec2 p) {
  return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715))));
}

float distGGX(float ndoth, float roughness) {
  float a = roughness * roughness;
  float a2 = a * a;
  float d = ndoth * ndoth * (a2 - 1.0) + 1.0;
  return a2 / max(PI * d * d, 0.0001);
}

float geomSchlick(float ndotv, float k) {
  return ndotv / max(ndotv * (1.0 - k) + k, 0.0001);
}

vec3 fresnelSchlick(float cosTheta, vec3 f0) {
  return f0 + (1.0 - f0) * pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}

vec3 evalPbrLight(vec3 N, vec3 V, vec3 L, vec3 radiance, vec3 albedo, float metallic, float roughness) {
  float ndotl = max(dot(N, L), 0.0);
  if (ndotl <= 0.0001) return vec3(0.0);
  float ndotv = max(dot(N, V), 0.001);
  vec3 H = normalize(V + L);
  float ndoth = max(dot(N, H), 0.0);
  float hdotv = max(dot(H, V), 0.0);

  vec3 f0 = mix(vec3(0.04), albedo, metallic);
  float D = distGGX(ndoth, roughness);
  float k = (roughness + 1.0);
  k = (k * k) * 0.125;
  float G = geomSchlick(ndotv, k) * geomSchlick(ndotl, k);
  vec3 F = fresnelSchlick(hdotv, f0);

  vec3 spec = (D * G * F) / max(4.0 * ndotv * ndotl, 0.001);
  vec3 kD = (vec3(1.0) - F) * (1.0 - metallic);
  return (kD * albedo / PI + spec) * radiance * ndotl;
}

float sampleScreenContactShadow(vec3 wp, vec3 L, float matId) {
  if (matId > 0.75) return 1.0;
  float minDim = min(uResolution.x, uResolution.y);
  vec2 aspect = uResolution / minDim;
  float stepLen = 0.0028;
  float occ = 0.0;
  for (int i = 1; i <= 6; i++) {
    vec3 sp = wp + L * (stepLen * float(i));
    float depth = max(0.35, CAM_Z - sp.z);
    vec2 suv = ((sp.xy * (FOCAL / depth)) / aspect) * 0.5 + 0.5;
    if (suv.x < 0.0 || suv.x > 1.0 || suv.y < 0.0 || suv.y > 1.0) break;
    vec4 gPos = texture(uWorldPosMatTex, suv);
    float dz = gPos.z - sp.z;
    if (gPos.a > 0.75 && dz > 0.00018 && dz < 0.016) {
      float w = 1.0 - float(i) / 7.0;
      occ = max(occ, w);
    }
  }
  return 1.0 - occ * 0.85;
}

float sampleRockShadowPCF(vec3 wp, vec3 N, vec3 L, vec3 R, vec3 U, float matId) {
  vec3 lclip = worldToLightClip(wp, L, R, U);
  vec2 suv = lclip.xy * 0.5 + 0.5;
  if (suv.x < 0.002 || suv.x > 0.998 || suv.y < 0.002 || suv.y > 0.998) return 1.0;

  float receiverDepth = lclip.z;
  float ndotl = max(dot(N, L), 0.0);
  float bias = matId > 0.75
    ? (0.0020 + 0.0020 * (1.0 - ndotl))
    : 0.00008;

  float rotAngle = ign(gl_FragCoord.xy) * TAU;
  float cs = cos(rotAngle);
  float sn = sin(rotAngle);
  mat2 rot = mat2(cs, -sn, sn, cs);

  float radius = (0.00072 * uShadowSoftness);
  float lit = 0.0;
  for (int i = 0; i < 8; i++) {
    vec2 off = (rot * POISSON8[i]) * radius;
    lit += texture(uShadowMap, vec3(suv + off, receiverDepth - bias));
  }
  float mapVis = lit * 0.125;
  float vis = mapVis;
  if (mapVis > 0.08 && matId < 0.75) {
    vis = min(mapVis, sampleScreenContactShadow(wp, L, matId));
  }
  return mix(vis, 1.0, matId > 0.75 ? 0.25 : 0.0);
}

void main() {
  vec4 albedoMetal = texture(uAlbedoMetalTex, vUv);
  vec4 normalRough = texture(uNormalRoughTex, vUv);
  vec4 worldPosMat = texture(uWorldPosMatTex, vUv);
  float ao = texture(uAoTex, vUv).r;

  vec3 albedo = albedoMetal.rgb;
  float metallic = albedoMetal.a;
  vec3 N = normalize(normalRough.xyz);
  float roughness = normalRough.a;
  vec3 wp = worldPosMat.xyz;
  float matId = worldPosMat.a;

  vec3 V = normalize(vec3(0.0, 0.0, CAM_Z) - wp);
  float ndotv = max(dot(N, V), 0.001);
  vec3 Refl = reflect(-V, N);

  float surfaceLuma = dot(uSurfaceColor, vec3(0.2126, 0.7152, 0.0722));
  float isDark = smoothstep(0.26, 0.08, surfaceLuma);

  vec3 Lkey;
  vec3 Rlight;
  vec3 Ulight;
  buildLightBasis(uLightAngle, uLightElevation, Lkey, Rlight, Ulight);

  vec3 Lrim = normalize(vec3(-Lkey.xy * 0.88, 0.42));
  vec3 Ltop = normalize(vec3(Lkey.xy * 0.22, 0.97));

  float rockShadow = sampleRockShadowPCF(wp, N, Lkey, Rlight, Ulight, matId);

  vec3 keyRadiance = mix(vec3(3.25, 3.10, 2.88), vec3(3.85, 3.84, 3.82), isDark);
  vec3 rimRadiance = mix(vec3(0.36, 0.42, 0.54), vec3(0.60, 0.61, 0.64), isDark);
  vec3 topRadiance = mix(vec3(0.24, 0.26, 0.30), vec3(0.46, 0.47, 0.49), isDark);

  vec3 directKey = evalPbrLight(N, V, Lkey, keyRadiance, albedo, metallic, roughness) * rockShadow;
  vec3 directRim = evalPbrLight(N, V, Lrim, rimRadiance, albedo, metallic, roughness) * (0.35 + 0.65 * ao);
  vec3 directTop = evalPbrLight(N, V, Ltop, topRadiance, albedo, metallic, roughness) * (0.45 + 0.55 * rockShadow) * ao;

  vec3 skyCol = mix(vec3(0.23, 0.27, 0.35), vec3(0.068, 0.070, 0.074), isDark);
  vec3 groundBounce = mix(uSurfaceColor * 0.28, vec3(0.012, 0.012, 0.013), isDark);
  vec3 hemiIrradiance = mix(groundBounce, skyCol, clamp(N.z * 0.5 + 0.5, 0.0, 1.0));
  vec3 f0 = mix(vec3(0.04), albedo, metallic);
  vec3 Fenv = fresnelSchlick(ndotv, f0);
  vec3 kDEnv = (vec3(1.0) - Fenv) * (1.0 - metallic);
  vec3 ambientDiff = kDEnv * albedo * hemiIrradiance * (mix(0.48, 0.58, isDark) * ao);

  vec3 Hkey = normalize(V + Lkey);
  vec3 Htop = normalize(V + Ltop);
  float isCrystalMat = step(1.5, matId);
  float crystalMask = smoothstep(0.32, 0.09, roughness);
  float pinpointKey = pow(max(dot(N, Hkey), 0.0), 125.0) * rockShadow;
  float pinpointTop = pow(max(dot(N, Htop), 0.0), 150.0) * (0.5 + 0.5 * rockShadow);
  vec3 glintTint = mix(vec3(1.0, 0.98, 0.95), albedo + vec3(0.28), max(metallic, isCrystalMat * 0.55));
  vec3 microGlint = glintTint * (pinpointKey * 4.4 + pinpointTop * 2.8) * crystalMask * (0.42 + 0.58 * max(metallic, isCrystalMat * 0.75));

  vec3 crystalTransmit = vec3(0.0);
  if (isCrystalMat > 0.5) {
    float fresnelRim = pow(clamp(1.0 - ndotv, 0.0, 1.0), 2.35);
    float innerScatter = pow(max(dot(N, -Lkey) * 0.5 + 0.5, 0.0), 1.8) * 0.55 + max(dot(N, Lrim), 0.0) * 0.65;
    vec3 dispSplit = vec3(
      0.94 + 0.09 * clamp(N.x * 0.5 + 0.5, 0.0, 1.0),
      0.97 + 0.06 * clamp(N.y * 0.5 + 0.5, 0.0, 1.0),
      1.00 + 0.09 * clamp(-N.x * 0.5 + 0.5, 0.0, 1.0)
    );
    vec3 jewelBody = albedo * dispSplit;
    float darkBoost = mix(0.45, 1.25, isDark);
    crystalTransmit = jewelBody * (fresnelRim * 0.85 + innerScatter * 0.42) * darkBoost * (0.50 + 0.50 * rockShadow);
  }

  float softboxAlign = smoothstep(0.78, 0.985, max(dot(Refl, Lkey), 0.0));
  float domeSpec = 0.14 + 0.36 * clamp(Refl.z, 0.0, 1.0) + 2.35 * softboxAlign * rockShadow;
  vec3 ambientSpec = Fenv * vec3(domeSpec) * (1.0 - roughness * 0.80) * ao * mix(0.42, 0.74, max(isDark, isCrystalMat * 0.75));

  vec3 hdr = directKey + directRim + directTop + ambientDiff + ambientSpec + microGlint + crystalTransmit;
  fragColor = vec4(hdr, 1.0);
}
`;

  const BLOOM_EXTRACT_FRAG = `#version 300 es
precision highp float;

in vec2 vUv;
out vec4 fragColor;

uniform sampler2D uSceneTex;
uniform vec2 uTexelSize;
uniform float uThreshold;

vec3 softExtract(vec3 c) {
  float luma = dot(c, vec3(0.2126, 0.7152, 0.0722));
  float contrib = max(luma - uThreshold, 0.0);
  vec3 outC = c * (contrib / max(luma, 0.0001));
  return outC / (1.0 + outC * 0.35);
}

void main() {
  vec2 d = uTexelSize * 0.75;
  vec3 s0 = softExtract(texture(uSceneTex, vUv + vec2(-d.x, -d.y)).rgb);
  vec3 s1 = softExtract(texture(uSceneTex, vUv + vec2( d.x, -d.y)).rgb);
  vec3 s2 = softExtract(texture(uSceneTex, vUv + vec2(-d.x,  d.y)).rgb);
  vec3 s3 = softExtract(texture(uSceneTex, vUv + vec2( d.x,  d.y)).rgb);
  vec3 sc = softExtract(texture(uSceneTex, vUv).rgb);
  fragColor = vec4((s0 + s1 + s2 + s3) * 0.175 + sc * 0.30, 1.0);
}
`;

  const KAWASE_DOWN_FRAG = `#version 300 es
precision highp float;

in vec2 vUv;
out vec4 fragColor;

uniform sampler2D uSourceTex;
uniform vec2 uTexelSize;

void main() {
  vec2 o = uTexelSize;
  vec3 sum = texture(uSourceTex, vUv).rgb * 4.0;
  sum += texture(uSourceTex, vUv + vec2(-o.x, -o.y)).rgb;
  sum += texture(uSourceTex, vUv + vec2( o.x, -o.y)).rgb;
  sum += texture(uSourceTex, vUv + vec2(-o.x,  o.y)).rgb;
  sum += texture(uSourceTex, vUv + vec2( o.x,  o.y)).rgb;
  fragColor = vec4(sum * 0.125, 1.0);
}
`;

  const KAWASE_UP_FRAG = `#version 300 es
precision highp float;

in vec2 vUv;
out vec4 fragColor;

uniform sampler2D uSourceTex;
uniform vec2 uTexelSize;

void main() {
  vec2 o = uTexelSize * 1.15;
  vec3 sum = vec3(0.0);
  sum += texture(uSourceTex, vUv + vec2(-o.x * 2.0, 0.0)).rgb;
  sum += texture(uSourceTex, vUv + vec2( o.x * 2.0, 0.0)).rgb;
  sum += texture(uSourceTex, vUv + vec2(0.0, -o.y * 2.0)).rgb;
  sum += texture(uSourceTex, vUv + vec2(0.0,  o.y * 2.0)).rgb;
  sum += texture(uSourceTex, vUv + vec2(-o.x, -o.y)).rgb * 2.0;
  sum += texture(uSourceTex, vUv + vec2( o.x, -o.y)).rgb * 2.0;
  sum += texture(uSourceTex, vUv + vec2(-o.x,  o.y)).rgb * 2.0;
  sum += texture(uSourceTex, vUv + vec2( o.x,  o.y)).rgb * 2.0;
  fragColor = vec4(sum / 12.0, 1.0);
}
`;

  const COMPOSITE_FRAG = `#version 300 es
precision highp float;

in vec2 vUv;
out vec4 fragColor;

uniform sampler2D uSceneTex;
uniform sampler2D uBloomTex;
uniform float uBloomStrength;
uniform float uVignette;

float hash12(vec2 p) {
  vec3 p3 = fract(vec3(p.xyx) * 0.1031);
  p3 += dot(p3, p3.yzx + 33.33);
  return fract((p3.x + p3.y) * p3.z);
}

vec3 acesFilm(vec3 x) {
  const float a = 2.51;
  const float b = 0.03;
  const float c = 2.43;
  const float d = 0.59;
  const float e = 0.14;
  return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
}

vec3 tonemapSrgb(vec3 hdr) {
  vec3 c = acesFilm(hdr * 0.96);
  return pow(c, vec3(1.0 / 2.2));
}

float lumaOf(vec3 c) {
  return dot(c, vec3(0.299, 0.587, 0.114));
}

void main() {
  vec2 texel = 1.0 / vec2(textureSize(uSceneTex, 0));
  vec3 cM = tonemapSrgb(texture(uSceneTex, vUv).rgb);
  vec3 cNW = tonemapSrgb(texture(uSceneTex, vUv + vec2(-texel.x, -texel.y)).rgb);
  vec3 cNE = tonemapSrgb(texture(uSceneTex, vUv + vec2( texel.x, -texel.y)).rgb);
  vec3 cSW = tonemapSrgb(texture(uSceneTex, vUv + vec2(-texel.x,  texel.y)).rgb);
  vec3 cSE = tonemapSrgb(texture(uSceneTex, vUv + vec2( texel.x,  texel.y)).rgb);

  float lM = lumaOf(cM);
  float lNW = lumaOf(cNW);
  float lNE = lumaOf(cNE);
  float lSW = lumaOf(cSW);
  float lSE = lumaOf(cSE);

  float lMin = min(lM, min(min(lNW, lNE), min(lSW, lSE)));
  float lMax = max(lM, max(max(lNW, lNE), max(lSW, lSE)));
  float range = lMax - lMin;

  vec3 col = cM;
  if (range > max(0.0312, lMax * 0.10)) {
    vec2 dir = vec2(-((lNW + lNE) - (lSW + lSE)), (lNW + lSW) - (lNE + lSE));
    float dirReduce = max((lNW + lNE + lSW + lSE) * 0.03125, 0.0078125);
    float rcpDirMin = 1.0 / (min(abs(dir.x), abs(dir.y)) + dirReduce);
    dir = clamp(dir * rcpDirMin, vec2(-4.0), vec2(4.0)) * texel;

    vec3 rgbA = 0.5 * (
      tonemapSrgb(texture(uSceneTex, vUv + dir * (1.0 / 3.0 - 0.5)).rgb) +
      tonemapSrgb(texture(uSceneTex, vUv + dir * (2.0 / 3.0 - 0.5)).rgb)
    );
    vec3 rgbB = rgbA * 0.5 + 0.25 * (
      tonemapSrgb(texture(uSceneTex, vUv + dir * -0.5).rgb) +
      tonemapSrgb(texture(uSceneTex, vUv + dir *  0.5).rgb)
    );
    float lB = lumaOf(rgbB);
    col = (lB < lMin || lB > lMax) ? rgbA : rgbB;
  }

  if (uBloomStrength > 0.001) {
    vec3 bloom = texture(uBloomTex, vUv).rgb * (uBloomStrength * 0.55);
    col = clamp(col + pow(clamp(bloom, 0.0, 1.0), vec3(1.0 / 2.2)) * 0.45, 0.0, 1.0);
  }

  if (uVignette > 0.001) {
    vec2 centered = vUv * 2.0 - 1.0;
    float vig = 1.0 - dot(centered, centered) * uVignette * 0.40;
    col *= clamp(vig, 0.45, 1.0);
  }

  float dither = (hash12(gl_FragCoord.xy) + hash12(gl_FragCoord.xy + 19.37) - 1.0) / 255.0;
  col = clamp(col + dither, 0.0, 1.0);

  fragColor = vec4(col, 1.0);
}
`;

  window.museObsidianShaders = Object.freeze({
    FULLSCREEN_VERT,
    STATIC_BAKE_FRAG,
    PHYSICS_FRAG,
    SURFACE_GBUF_FRAG,
    SHADOW_VERT,
    SHADOW_FRAG,
    ROCK_GBUF_VERT,
    ROCK_GBUF_FRAG,
    GTAO_FRAG,
    GTAO_BLUR_FRAG,
    DEFERRED_LIGHT_FRAG,
    BLOOM_EXTRACT_FRAG,
    KAWASE_DOWN_FRAG,
    KAWASE_UP_FRAG,
    COMPOSITE_FRAG
  });
})();
