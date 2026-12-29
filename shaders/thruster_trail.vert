#version 450
#extension GL_GOOGLE_include_directive : require
// The faint end of a jet: a ribbon that faces the camera, on the same straight axis as the flame it
// comes out of. Drawn with the flame's matrix.
#define THRUSTER_VERTEX
#include "thrusters.glsl"
CAMERA_BLOCK(VERT_UBO);
MODEL_BLOCK;

layout(location = 0) in vec3 position;  // unit square, y along the jet
layout(location = 0) out vec2 vST;
layout(location = 1) out vec3 vWorld;

const float LENGTH = 7.0;  // in flame lengths
void main() {
  vST = vec2(position.x * 2.0 - 1.0, position.y * LENGTH);
  vec3 at = modelMatrix[3].xyz + uAxis * uReach * (0.4 + vST.y);
  vec3 side = cross(uAxis, cameraPosition - at);
  side = dot(side, side) > 1e-10 ? normalize(side) : vec3(1.0, 0.0, 0.0);
  vWorld = at + side * vST.x * length(modelMatrix[0].xyz) * 0.75 * mix(1.0, 0.4, position.y);
  gl_Position = projectionMatrix * viewMatrix * vec4(vWorld, 1.0);
}
