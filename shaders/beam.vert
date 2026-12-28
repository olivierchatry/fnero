#version 450
#extension GL_GOOGLE_include_directive : require
// lightBeams.ts createBeamMaterial() vertex stage (instanced).
#include "common.glsl"

layout(location = 0) in vec3 position;
layout(location = 1) in vec3 normal;
layout(location = 2) in vec4 color;
layout(location = 3) in vec2 uv;
layout(location = 4) in mat4 instanceMatrix;
layout(location = 8) in vec3 instanceColor;

CAMERA_BLOCK(VERT_UBO);
MODEL_BLOCK;

layout(location = 0) out vec3 vN;
layout(location = 1) out vec3 vV;
layout(location = 2) out vec3 vW;
layout(location = 3) out vec3 vCol;
layout(location = 4) out float vT;

void main() {
  mat4 m = modelMatrix * instanceMatrix;
  vec4 w = m * vec4(position, 1.0);
  vW = w.xyz;
  vN = normalize(mat3(m) * normal);
  vV = cameraPosition - w.xyz;
  vT = 1.0 - uv.y;
  vCol = instanceColor;
  gl_Position = projectionMatrix * viewMatrix * w;
}
