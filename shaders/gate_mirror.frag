#version 450
#extension GL_GOOGLE_include_directive : require
// The wet road mirrors the start signals: each deck fragment follows its reflected view ray to the
// plane of the lamps. Roughness smears the image along the view and hardly sideways: streaks, not pools.
#include "common.glsl"
CAMERA_BLOCK(FRAG_UBO);
FRAG_UBO(1) GateMirrorBlock {
  vec4 uLamp[4];   // centre, radius
  vec4 uColorLit;  // rgb, lamps on
};

layout(location = 0) in vec3 vWorld;
layout(location = 0) out vec4 outColor;

void main() {
  vec3 rd = normalize(vWorld - cameraPosition);
  float m = 1.0 - max(-rd.y, 0.0);
  float fresnel = 0.1 + 0.9 * m * m * m * m * m;
  rd.y = -rd.y;
  float t = (uLamp[0].x - vWorld.x) / max(rd.x, 1e-3);  // they shine back down the road only
  vec3 hit = vWorld + rd * t;
  float sum = 0.0;
  for (int i = 0; i < int(uColorLit.w); i++) {
    float r = uLamp[i].w, wide = r * 0.65 + 0.01 * t, tall = r + 0.3 * t;
    float across = hit.z - uLamp[i].z, along = hit.y - uLamp[i].y;
    sum += exp(-across * across / (wide * wide) - along * along / (tall * tall)) * r / wide;
  }
  vec3 c = uColorLit.rgb * sum * fresnel * step(0.0, t) * step(1e-3, rd.x);
  outColor = vec4(c, clamp(max3(c) * 0.5, 0.0, 1.0));
}
