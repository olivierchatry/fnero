#version 450
#extension GL_GOOGLE_include_directive : require
// NOZZLE_VERT of src/render/thrusters.ts.
// Looking into the engine bell: a glowing tube traced behind the exit plane, not a flat disc.
#define THRUSTER_VERTEX
#include "thrusters.glsl"
CAMERA_BLOCK(VERT_UBO);
MODEL_BLOCK;
#define modelViewMatrix (viewMatrix * modelMatrix)

layout(location = 0) in vec3 position;
layout(location = 0) out vec3 vPos;
layout(location = 1) out vec3 vCam;

void main() {
  vPos = position;
  vCam = (inverse(modelMatrix) * vec4(cameraPosition, 1.0)).xyz;
  gl_Position = projectionMatrix * modelViewMatrix * vec4(position, 1.0);
}
