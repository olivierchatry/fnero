#version 450
#extension GL_GOOGLE_include_directive : require
// TRAIL_FRAG of src/render/thrusters.ts.
#include "thrusters.glsl"

layout(location = 0) in vec3 vST;
layout(location = 1) in float vNear;
layout(location = 0) out vec4 outColor;

void main() {
  float age = uTime - vST.y;
  float fade = smoothstep(0.0, 0.012, age) * exp(-age / mix(0.045, 0.08, uBoost)) * (1.0 - smoothstep(0.7, 1.0, vST.z));
  float across = max(1.0 - abs(vST.x), 0.0);
  outColor = glow(uTint * across * across * fade * vNear * uPower * 0.6, 0.4);
}
