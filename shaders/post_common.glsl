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
// A macro, not a function: the WGSL build (cmake/wgsl_source.cmake) cannot pass a sampler to a function.
#define halfDepth(depthTex, texel) (texelFetch(depthTex, (texel) * 2, 0).r)
