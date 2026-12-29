#version 450
#extension GL_GOOGLE_include_directive : require
// Lens glow around each exit plane, for whoever looks into the nozzle: from the side the bell hides it.
#define THRUSTER_VERTEX
#include "thrusters.glsl"
CAMERA_BLOCK(VERT_UBO);
MODEL_BLOCK;

layout(location = 0) in vec3 position;
layout(location = 0) out vec2 vP;
layout(location = 1) out float vFacing;

void main() {
  vP = position.xy;
  float s = length(modelMatrix[0].xyz);
  vec3 center = modelMatrix[3].xyz, eye = normalize(cameraPosition - center);
  vFacing = clamp(dot(uAxis, eye), 0.0, 1.0);
  // Toward the camera by as much as the rim of the exit leans that way, or its lip would cut a dark arc
  // out of the glow. No more, or the glow would cover what stands in front of the nozzle.
  center += eye * s * 1.5 * sqrt(1.0 - vFacing * vFacing);
  gl_Position = projectionMatrix * (viewMatrix * vec4(center, 1.0) + vec4(position.xy * s, 0.0, 0.0));
}
