#version 450
#extension GL_GOOGLE_include_directive : require
// The road before the start gate, under the wet reflection of its signals (gate_mirror.frag).
#include "common.glsl"
CAMERA_BLOCK(VERT_UBO);
MODEL_BLOCK;

layout(location = 0) in vec3 position;
layout(location = 0) out vec3 vWorld;

void main() {
  vWorld = (modelMatrix * vec4(position, 1.0)).xyz;
  gl_Position = projectionMatrix * viewMatrix * vec4(vWorld, 1.0);
}
