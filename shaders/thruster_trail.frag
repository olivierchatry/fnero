#version 450
#extension GL_GOOGLE_include_directive : require
// The faint end of a jet.
#include "thrusters.glsl"
CAMERA_BLOCK(FRAG_UBO);

layout(location = 0) in vec2 vST;  // -1..1 across, flame lengths since the flame began to dissolve
layout(location = 1) in vec3 vWorld;
layout(location = 0) out vec4 outColor;

void main() {
  float fade = smoothstep(0.0, 0.9, vST.y) * exp(-vST.y / 2.2) * (1.0 - smoothstep(5.0, 7.0, vST.y));
  float across = max(1.0 - abs(vST.x), 0.0);
  // The player's own jets run under the chase camera: dissolve them before they fill the view.
  float near = smoothstep(6.0, 12.0, distance(cameraPosition, vWorld));
  outColor = glow(uTint * across * across * fade * near * uPower * 0.6, 0.4);
}
