#version 450
#extension GL_GOOGLE_include_directive : require
// The flame is a raymarched volume rather than a shell, so it keeps its body when the chase camera
// looks almost straight down its axis.
#define THRUSTER_VERTEX
#include "thrusters.glsl"
CAMERA_BLOCK(VERT_UBO);
MODEL_BLOCK;
#define modelViewMatrix (viewMatrix * modelMatrix)

layout(location = 0) in vec3 position;
layout(location = 0) out float vLen;
layout(location = 1) out vec3 vPos;
layout(location = 2) out vec3 vCam;
layout(location = 3) out float vW;

void main() {
  vLen = uReach / length(modelMatrix[0].xyz);
  vPos = vec3(position.xy * 1.6, position.z * vLen);
  vCam = (inverse(modelMatrix) * vec4(cameraPosition, 1.0)).xyz;
  gl_Position = projectionMatrix * modelViewMatrix * vec4(vPos, 1.0);
  vW = gl_Position.w;
}
