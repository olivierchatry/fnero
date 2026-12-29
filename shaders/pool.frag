#version 450
#extension GL_GOOGLE_include_directive : require
// Additive radial light pool decal.
#include "common.glsl"

layout(location = 0) in vec2 vUv;
layout(location = 1) in vec3 vCol;
layout(location = 0) out vec4 outColor;


void main() {
  float r = length(vUv - 0.5) * 2.0;
  float a = 1.0 - smoothstep(0.0, 1.0, r);
  outColor = vec4(vCol * a * a, 1.0);
}
