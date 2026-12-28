#version 450
#extension GL_GOOGLE_include_directive : require
// postFx.ts VolumeResolveShader. Temporal resolve: reproject last frame's accumulated volume through
// the previous view-projection (at the fog, or at the surface in front of it), clip it to the
// mean ± 1.25σ of the current 3×3 neighbourhood to reject stale history (ghosting), then blend in
// 15-24% of the new frame (all of it near the camera).
#include "post_common.glsl"

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

FRAG_UBO(1) ResolveBlock {
  mat4 uInvProj;
  mat4 uCamWorld;
  mat4 uPrevViewProj;
  vec4 uCamPosBlend;  // uCamPos, uBlend
};
#define uCamPos uCamPosBlend.xyz
#define uBlend uCamPosBlend.w

#define FOG_MID 1.4

FRAG_TEX(0) sampler2D tCurrent;
FRAG_TEX(1) sampler2D tHistory;
FRAG_TEX(2) sampler2D tDepth;

void main() {
  float depth = texture(tDepth, vUv).r;
  vec4 sigma;
  vec4 mean = upsampleHalf(tCurrent, tDepth, uInvProj, vUv, sigma);

  vec3 d = worldAtMatrices(uInvProj, uCamWorld, vUv, depth) - uCamPos;
  float len = length(d);
  vec3 dir = d / len;
  // Follow the fog, not the road under it: the ray meets the banks about halfway up.
  float tFog = (FOG_MID - uCamPos.y) / (abs(dir.y) > 1e-4 ? dir.y : 1e-4);
  float t = min(len, tFog > 0.0 ? min(tFog, 120.0) : 120.0);
  vec4 prev = uPrevViewProj * vec4(uCamPos + dir * t, 1.0);
  vec2 pndc = prev.xy / prev.w;
  vec2 puv = vec2(pndc.x * 0.5 + 0.5, 0.5 - pndc.y * 0.5);  // top-left uv of the previous frame
  bool valid = prev.w > 0.0 && all(greaterThanEqual(puv, vec2(0.0))) && all(lessThanEqual(puv, vec2(1.0)));

  vec4 hist = clamp(texture(tHistory, puv), mean - sigma * 1.25, mean + sigma * 1.25);
  // Near the camera the ships stir the fog: it has moved on its own since the last frame, and old frames
  // would leave ghosts. The marching steps are short there, so the new frame is clean without them.
  outColor = mix(hist, mean, valid ? mix(1.0, uBlend, smoothstep(20.0, 70.0, t)) : 1.0);
}
