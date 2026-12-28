#version 450
#extension GL_GOOGLE_include_directive : require
// MIRROR_VERT of src/render/thrusters.ts.
// The road mirrors the actual jets: each deck fragment reflects its view ray and measures how close
// it passes to every flame axis.
// uNozzle[i] = (exit centre, flame radius), uAxis = flame direction, all in world space.
#define THRUSTER_VERTEX
#include "thrusters.glsl"
CAMERA_BLOCK(VERT_UBO);
MODEL_BLOCK;

layout(location = 0) in vec3 position;
layout(location = 0) out vec3 vWorld;

// Where the deck shows the camera the mirror image of q.
vec2 image(vec3 q) {
  float h = max(q.y - uDeck, 0.02), H = max(cameraPosition.y - uDeck, 0.05);
  return mix(q.xz, cameraPosition.xz, h / (h + H));
}
void main() {
  vec2 o = uNozzle[0].xz;
  vec2 v = cameraPosition.xz - o;
  v = dot(v, v) > 1e-6 ? normalize(v) : vec2(0.0, 1.0);
  vec2 u = vec2(-v.y, v.x);
  vec2 lo = vec2(1e5), hi = vec2(-1e5);
  for (int i = 0; i < uJets; i++) {
    for (int e = 0; e < 2; e++) {
      vec2 d = image(uNozzle[i].xyz + uAxis * uReach * float(e)) - o;
      vec2 q = vec2(dot(d, u), dot(d, v));
      lo = min(lo, q);
      hi = max(hi, q);
    }
  }
  vec2 pad = vec2(1.6, 4.0);
  vec2 q = mix(lo - pad, hi + pad, position.xy);
  vec2 xz = o + u * q.x + v * q.y;
  vWorld = vec3(xz.x, uDeck, xz.y);
  gl_Position = projectionMatrix * viewMatrix * vec4(vWorld, 1.0);
}
