#version 450
#extension GL_GOOGLE_include_directive : require
// World-space ribbons left behind by every jet. aST = (± half width, birth time, 0 at the nozzle → 1 at the tail).
// aDir rides in the normal slot and aST in the colour slot of gfx::Mesh.
#include "common.glsl"
CAMERA_BLOCK(VERT_UBO);

layout(location = 0) in vec3 position;
layout(location = 1) in vec3 aDir;
layout(location = 2) in vec4 aSTSlot;
layout(location = 0) out vec3 vST;
layout(location = 1) out float vNear;

void main() {
  vec3 aST = aSTSlot.xyz;
  // The player's own ribbons run under the chase camera: dissolve them before they fill the view.
  vNear = smoothstep(6.0, 12.0, distance(cameraPosition, position));
  vec3 side = cross(aDir, cameraPosition - position);
  side = dot(side, side) > 1e-10 ? normalize(side) : vec3(1.0, 0.0, 0.0);
  vST = vec3(sign(aST.x), aST.yz);
  gl_Position = projectionMatrix * viewMatrix * vec4(position + side * aST.x * mix(1.0, 0.25, aST.z), 1.0);
}
