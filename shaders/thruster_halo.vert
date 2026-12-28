#version 450
#extension GL_GOOGLE_include_directive : require
// HALO_VERT of src/render/thrusters.ts.
// Lens glow around each exit plane, drawn slightly toward the camera so the shroud never clips it.
#define THRUSTER_VERTEX
#include "thrusters.glsl"
CAMERA_BLOCK(VERT_UBO);
MODEL_BLOCK;
#define modelViewMatrix (viewMatrix * modelMatrix)

layout(location = 0) in vec3 position;
layout(location = 0) out vec2 vP;

void main() {
  vP = position.xy;
  float s = length(modelMatrix[0].xyz);
  vec4 c = modelViewMatrix * vec4(0.0, 0.0, 0.0, 1.0);
  c.xyz += normalize(-c.xyz) * s * 1.5;
  gl_Position = projectionMatrix * (c + vec4(position.xy * s, 0.0, 0.0));
}
