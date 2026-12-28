#version 450
#extension GL_GOOGLE_include_directive : require
// lightBeams.ts createPoolMaterial() vertex stage (instanced).
#include "common.glsl"

layout(location = 0) in vec3 position;
layout(location = 1) in vec3 normal;
layout(location = 2) in vec4 color;
layout(location = 3) in vec2 uv;
layout(location = 4) in mat4 instanceMatrix;
layout(location = 8) in vec3 instanceColor;

CAMERA_BLOCK(VERT_UBO);
MODEL_BLOCK;

layout(location = 0) out vec2 vUv;
layout(location = 1) out vec3 vCol;

void main() {
  vUv = uv;
  vCol = instanceColor;
  mat4 m = modelMatrix * instanceMatrix;
  gl_Position = projectionMatrix * viewMatrix * m * vec4(position, 1.0);
}
