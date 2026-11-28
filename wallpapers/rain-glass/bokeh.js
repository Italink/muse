(() => {
  'use strict';
  window.rainBokeh = {
    vertex: `#version 300 es
precision highp float;
layout(location=0) in vec4 aPosition;
layout(location=1) in vec4 aPatch;
layout(location=2) in vec4 aMotion;
uniform vec2 uResolution;
uniform float uTime;
uniform float uDepth;
uniform float uBrightness;
uniform vec4 uPhotoFrame;
out vec2 vUV;
flat out vec4 vPatch;
flat out float vStrength;
flat out float vFloor;
void main() {
  vec2 corners[6]=vec2[6](vec2(-1,-1),vec2(1,-1),vec2(-1,1),vec2(-1,1),vec2(1,-1),vec2(1,1));
  vec2 quad=corners[gl_VertexID];
  float z=aPosition.z;
  float t=uTime;
  vec2 center=(aPosition.xy-vec2(uPhotoFrame.x,1.0-uPhotoFrame.y-uPhotoFrame.w))/uPhotoFrame.zw;
  float near=clamp((1.0/z-.1)*2.6,0.0,1.0);
  float radius=aMotion.y*uResolution.y/uPhotoFrame.w*mix(1.0,.98+uDepth*.17,near);
  float breathing=.985+.015*sin(t*.4+aPosition.w*73.0);
  vStrength=aMotion.z*breathing*uBrightness*.4;
  float radiusX=radius,radiusY=radius;
  vFloor=aMotion.w;
  vPatch=aPatch;
  vUV=vec2(quad.x*.5+.5,.5-quad.y*.5);
  vec2 extent=vec2(radiusX/uResolution.x,radiusY/uResolution.y)*2.0;
  gl_Position=vec4(center*2.0-1.0+quad*extent,0.0,1.0);
}`,
    fragment: `#version 300 es
precision highp float;
in vec2 vUV;
flat in vec4 vPatch;
flat in float vStrength;
flat in float vFloor;
uniform sampler2D uPhotograph;
out vec4 fragColor;
void main() {
  vec2 uv=vUV;
  vec3 photograph=texture(uPhotograph,vPatch.xy+uv*vPatch.zw).rgb;
  vec3 light=max(photograph-vec3(vFloor),vec3(0));
  float edge=max(abs(vUV.x-.5),abs(vUV.y-.5))*2.0;
  float feather=1.0-smoothstep(.70,1.0,edge);
  fragColor=vec4(pow(light,vec3(2.2))*vStrength*feather,0.0);
}`,
    createData() {
      return new Float32Array(window.rainLightPatches.flat());
    }
  };
})();
