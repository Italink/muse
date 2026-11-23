#version 300 es
precision highp float;

// Zippy Zaps by SnoopethDuckDuck: https://www.shadertoy.com/view/XXyGzh
// All rights belong to SnoopethDuckDuck.
// Based on the attributed OpenGL port by MisterRooster:
// https://github.com/MisterRooster/ogl-gui-starter/blob/ec0160506ce5330dc2a9f106f6a55648dd696ed3/src/shaders/lightningStorm.frag
// Preserve the original domain warp; audio controls emission inside its electric field.
uniform vec2 uResolution;
uniform float uTime;
uniform float uResponse;
uniform float uBrightness;
uniform bool uReactive;
uniform vec4 uAudio;
uniform sampler2D uSpectrum;
uniform float uCharge;
uniform vec3 uArcPhase;
uniform int uInspectGroup;
uniform vec3 uCamera;
uniform sampler2D uHistory;
uniform float uHistoryWeight;
out vec4 fragColor;

vec4 withTrails(vec3 current) {
    if (uHistoryWeight > 0.0) {
        vec3 previous = texture(uHistory, gl_FragCoord.xy / uResolution).rgb;
        current = max(current, max(previous - 1.0 / 255.0, 0.0) * uHistoryWeight);
    }
    return vec4(current, 1.0);
}

vec2 stableTanh(vec2 value) {
    vec2 e = exp(-2.0 * abs(value));
    return sign(value) * (1.0 - e) / (1.0 + e);
}

void main() {
    vec2 v = uResolution;
    vec2 screen = (gl_FragCoord.xy * 2.0 - v) / v.y;
    float c = cos(uCamera.z), s = sin(uCamera.z);
    vec2 u = .2 * (mat2(c, -s, s, c) * screen + uCamera.xy);
    vec4 z = vec4(1.0, 2.0, 3.0, 0.0);
    vec4 color = z;
    vec4 selectedColor = z;
    vec3 emission = vec3(0.0);
    float a = .5;
    float t = uTime;
    for (int step = 1; step < 19; ++step) {
        float i = float(step);
        t += 1.0;
        a += .03;
        v = cos(t - 7.0 * u * pow(a, i)) - 5.0 * u;
        u *= mat2(cos(i + .02 * t - z.wxzw * 11.0));
        u += stableTanh(40.0 * dot(u, u) * cos(1e2 * u.yx + t)) / 2e2
            + .2 * a * u
            + cos(4.0 * exp(-min(dot(color, color) / 1e2, 80.0)) + t) / 3e2;
        float divisor = .5 - dot(u, u);
        divisor = abs(divisor) < .0001 ? (divisor < 0.0 ? -.0001 : .0001) : divisor;
        vec2 phase = 1.5 * u / divisor - 9.0 * u.yx + t;
        float distanceToArc = length((1.0 + i * dot(v, v)) * sin(phase));
        vec4 arc = (1.0 + cos(z + t)) / max(distanceToArc, .0001);
        color += arc;
        int group = (step - 1) % 3;
        bool selected = uInspectGroup == 0 || uInspectGroup == group + 1;
        if (selected) selectedColor += arc;
        if (uReactive && selected) {
            float band = 63.0 * float((step - 1) / 3) / 5.0;
            int first = int(floor(band)), second = min(first + 1, 63);
            float drive = mix(texelFetch(uSpectrum, ivec2(first, group), 0).r,
                              texelFetch(uSpectrum, ivec2(second, group), 0).r, fract(band));
            float motion = uArcPhase[group];
            vec2 localPhase = phase + motion * vec2(.8, .5);
            float arcScale = 1.0 + i * dot(v, v);
            float localDistance = length(arcScale * sin(localPhase));
            vec3 tint = 1.0 + cos(z.rgb + t);
            float core = .95 / (max(localDistance, .0001) * (1.0 + .035 * localDistance * localDistance));
            float runner = .35 + .65 * pow(.5 + .5 * sin(localPhase.x * .45 + localPhase.y * .15 - motion), 3.0);
            emission += tint * core * drive * runner;
            // Reuse the warped field for two finer strands, sharing the group's motion clock.
            for (int strand = 0; strand < 2; ++strand) {
                float s = float(strand);
                vec2 finePhase = phase * (1.8 + .35 * s) + motion * vec2(.8, .5) + vec2(1.7 + 2.3 * s, 3.1 - 1.4 * s);
                float fineDistance = length(arcScale * sin(finePhase));
                float fineCore = .22 / (max(fineDistance, .0001) * (1.0 + 2.4 * fineDistance * fineDistance));
                float fineRunner = .2 + .8 * pow(.5 + .5 * sin(finePhase.x * .65 + finePhase.y * .2 - motion), 3.0);
                emission += tint * fineCore * drive * fineRunner;
            }
        }
    }
    color = 25.6 / (min(color, 13.0) + 164.0 / max(color, vec4(.0001))) - dot(u, u) / 250.0;
    vec3 original = max(color.rgb, 0.0);
    if (!uReactive) {
        fragColor = withTrails(original * uBrightness);
        return;
    }
    if (uInspectGroup > 0) original = max(25.6 / (min(selectedColor.rgb, 13.0)
        + 164.0 / max(selectedColor.rgb, vec3(.0001))) - dot(u, u) / 250.0, 0.0);
    float level = max(uAudio.x, max(uAudio.y, uAudio.z));
    vec3 electric = pow(1.0 - exp(-emission * .9 * uResponse), vec3(1.5));
    vec3 afterglow = (original * .025 + pow(original, vec3(1.6)) * .07) * uCharge * uResponse;
    float originalWeight = mix(1.0, .72 + .12 * level, min(uResponse, 1.0));
    fragColor = withTrails((original * originalWeight + afterglow + electric * .26) * uBrightness);
}
