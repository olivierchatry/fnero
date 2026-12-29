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

// Upsample of a half-res pass from the 3x3 texels that saw the same surface as this pixel, so fog does
// not halo around ships and posts. Interleaved gradient noise covers its whole range in any 3x3 block,
// so the mean is also almost free of grain. sigma: spread of those texels.
// It reads tCurrent and tDepth directly: the WGSL build cannot pass a sampler to a function.
vec4 upsampleHalf(mat4 invProj, vec2 uv, out vec4 sigma) {
#define VIEW_DEPTH(d) (1.0 / (invProj[2][3] * (d) + invProj[3][3]))
  float z = VIEW_DEPTH(texture(tDepth, uv).r);
  ivec2 size = textureSize(tCurrent, 0);
  vec2 st = uv * vec2(size);
  vec4 m1 = vec4(0.0), m2 = vec4(0.0);
  float sum = 0.0;
  for (int y = -1; y <= 1; y++) {
    for (int x = -1; x <= 1; x++) {
      ivec2 i = ivec2(st) + ivec2(x, y), at = clamp(i, ivec2(0), size - 1);
      vec4 s = texelFetch(tCurrent, at, 0);
      vec2 tent = 1.5 - abs(vec2(i) + 0.5 - st);
      float w = tent.x * tent.y * exp(-min(abs(VIEW_DEPTH(halfDepth(tDepth, at)) - z) / z * 12.0, 12.0));
      m1 += s * w;
      m2 += s * s * w;
      sum += w;
    }
  }
  vec4 mean = m1 / sum;
  sigma = sqrt(max(m2 / sum - mean * mean, 0.0));
  return mean;
}

void main() {
  float depth = texture(tDepth, vUv).r;
  vec4 sigma;
  vec4 mean = upsampleHalf(uInvProj, vUv, sigma);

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
