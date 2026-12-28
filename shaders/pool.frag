#version 450
#extension GL_GOOGLE_include_directive : require
// lightBeams.ts createPoolMaterial(): additive radial light pool decal.
#include "common.glsl"

layout(location = 0) in vec2 vUv;
layout(location = 1) in vec3 vCol;
layout(location = 0) out vec4 outColor;

FRAG_UBO(1) PoolBlock { vec4 uColorIntensity; };  // uColor rgb, a = uIntensity

void main() {
  float r = length(vUv - 0.5) * 2.0;
  float a = 1.0 - smoothstep(0.0, 1.0, r);
  outColor = vec4(uColorIntensity.rgb * vCol * a * a * uColorIntensity.a, 1.0);
}
