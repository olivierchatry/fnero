#version 450
#extension GL_GOOGLE_include_directive : require
// Lens glow around each exit plane.
#include "thrusters.glsl"

layout(location = 0) in vec2 vP;
layout(location = 1) in float vFacing;
layout(location = 0) out vec4 outColor;

void main() {
  float r = length(vP) / 4.0;
  float edge = max(1.0 - r, 0.0);
  float halo = edge * edge * 0.16 / (0.12 + r * r * 4.0);
  outColor = glow(uTint * halo * vFacing * uPower, 0.25);
}
