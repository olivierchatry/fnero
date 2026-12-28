// Shared helpers of the postFx.ts fullscreen passes (post_atmosphere / volume_march / volume_resolve).
// Screen convention differences to the WebGL originals (see common.glsl): vUv has a top-left origin
// (uvToNdc instead of uv * 2 - 1), depth is already NDC z in [0, 1] (no depth * 2 - 1), and
// glFragCoord() rebuilds WebGL's bottom-left gl_FragCoord for the noise patterns.
#include "common.glsl"

const vec3 KEY_LIGHT = vec3(0.448, 0.806, -0.388);  // toward the scene's directional light (voxel_scene.cpp)

vec3 worldAtMatrices(mat4 invProj, mat4 camWorld, vec2 uv, float depth) {
  vec4 p = invProj * vec4(uvToNdc(uv), depth, 1.0);
  return (camWorld * vec4(p.xyz / p.w, 1.0)).xyz;
}

vec2 glFragCoord(float targetHeight) { return vec2(gl_FragCoord.x, targetHeight - gl_FragCoord.y); }

float hash2(vec2 p) {
  p = fract(p * vec2(123.34, 456.21));
  p += dot(p, p + 45.32);
  return fract(p.x * p.y);
}

float vnoise(vec2 p) {
  vec2 i = floor(p), f = fract(p);
  f = f * f * (3.0 - 2.0 * f);
  return mix(
    mix(hash2(i), hash2(i + vec2(1.0, 0.0)), f.x),
    mix(hash2(i + vec2(0.0, 1.0)), hash2(i + vec2(1.0, 1.0)), f.x),
    f.y
  );
}

// Depth a half-res texel works with. Its centre is the corner between four pixels, where a nearest lookup
// may pick any of them: name the pixel, so that the upsample below agrees with the pass.
float halfDepth(sampler2D depthTex, ivec2 texel) { return texelFetch(depthTex, texel * 2, 0).r; }

// Upsample of a half-res pass from the 3x3 texels that saw the same surface as this pixel, so fog does
// not halo around ships and posts. Interleaved gradient noise covers its whole range in any 3x3 block,
// so the mean is also almost free of grain. sigma: spread of those texels.
vec4 upsampleHalf(sampler2D tex, sampler2D depthTex, mat4 invProj, vec2 uv, out vec4 sigma) {
#define VIEW_DEPTH(d) (1.0 / (invProj[2][3] * (d) + invProj[3][3]))
  float z = VIEW_DEPTH(texture(depthTex, uv).r);
  ivec2 size = textureSize(tex, 0);
  vec2 st = uv * vec2(size);
  vec4 m1 = vec4(0.0), m2 = vec4(0.0);
  float sum = 0.0;
  for (int y = -1; y <= 1; y++) {
    for (int x = -1; x <= 1; x++) {
      ivec2 i = ivec2(st) + ivec2(x, y), at = clamp(i, ivec2(0), size - 1);
      vec4 s = texelFetch(tex, at, 0);
      vec2 tent = 1.5 - abs(vec2(i) + 0.5 - st);
      float w = tent.x * tent.y * exp(-min(abs(VIEW_DEPTH(halfDepth(depthTex, at)) - z) / z * 12.0, 12.0));
      m1 += s * w;
      m2 += s * s * w;
      sum += w;
    }
  }
  vec4 mean = m1 / sum;
  sigma = sqrt(max(m2 / sum - mean * mean, 0.0));
  return mean;
}
