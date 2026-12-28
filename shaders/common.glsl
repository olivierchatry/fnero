// Shared conventions for fnero GLSL 450 shaders (compiled to SPIR-V + MSL by cmake/shaders.cmake).
// Start each shader with `#version 450` + `#extension GL_GOOGLE_include_directive : require`, then
// `#include "common.glsl"`. Port three's `gl_FragColor` to `layout(location = 0) out vec4`.
//
// Resource slots (SDL_GPU rules; MSL indices come from the binding number, so numbers must be
// unique per resource kind within one shader):
//   VERT_UBO(n) / FRAG_UBO(n)  uniform block pushed with Pass::vertexUniforms / fragmentUniforms(n)
//   VERT_TEX(n) / FRAG_TEX(n)  sampled texture n (Pass::vertexTextures / fragmentTextures)
//   COMP_TEX(n)                compute sampled texture n
//   COMP_RW(i, numTex)         compute read-write storage image i (give it a format qualifier, e.g.
//                              `COMP_RW(0, 1) uniform writeonly image2D` + `layout(rgba16f)`), where
//                              numTex = number of COMP_TEX textures in the shader. SPIR-V gets set 1
//                              binding i; the MSL build (glslang -DFNERO_MSL) gets [[texture(numTex+i)]].
//   COMP_RW_BUFFER(i, numRW, numUbo)  compute read-write storage buffer i: SPIR-V set 1 binding numRW+i
//                              (after the RW images), MSL [[buffer(numUbo+i)]] (after the uniform blocks).
//   COMP_UBO(n)                compute uniform block n
//
// Uniform slot conventions used by gfx::Pass::draw():
//   vertex   slot 0 = CameraBlock (CAMERA_BLOCK), slot 1 = ModelBlock (MODEL_BLOCK), slots 2+ free
//   fragment slot 0 = CameraBlock (same data), slots 1+ free
// Vertex attributes of gfx::Mesh (any vec3/vec4 custom attribute may ride in these slots):
//   0 position vec3, 1 normal vec3, 2 color vec4, 3 uv vec2
// plus gfx::InstancedMesh: 4..7 instanceMatrix mat4, 8 instanceColor vec3.
//
// Screen space: texture/UV origin is the TOP-left (vUv from fullscreen.vert), NDC y is up and NDC z
// (= depth buffer value) is in [0, 1]. Use uvToNdc() instead of three's `vUv * 2.0 - 1.0`.

#define VERT_UBO(n) layout(std140, set = 1, binding = n) uniform
#define FRAG_UBO(n) layout(std140, set = 3, binding = n) uniform
#define VERT_TEX(n) layout(set = 0, binding = n) uniform
#define FRAG_TEX(n) layout(set = 2, binding = n) uniform
#define COMP_TEX(n) layout(set = 0, binding = n) uniform
#ifdef FNERO_MSL
#define COMP_RW(i, numTex) layout(set = 1, binding = (numTex) + (i))
#define COMP_RW_BUFFER(i, numRW, numUbo) layout(std430, set = 1, binding = (numUbo) + (i)) buffer
#else
#define COMP_RW(i, numTex) layout(set = 1, binding = (i))
#define COMP_RW_BUFFER(i, numRW, numUbo) layout(std430, set = 1, binding = (numRW) + (i)) buffer
#endif
#define COMP_UBO(n) layout(std140, set = 2, binding = n) uniform

#define CAMERA_BLOCK(set_macro) set_macro(0) CameraBlock { \
  mat4 viewMatrix; mat4 projectionMatrix; vec3 cameraPosition; float cameraNear; \
  mat4 projectionMatrixInverse; mat4 cameraMatrixWorld; vec4 viewport; }
#define MODEL_BLOCK VERT_UBO(1) ModelBlock { mat4 modelMatrix; mat4 normalMatrix; vec4 modelFlags; }

// three.js common.glsl helpers
#define PI 3.141592653589793
#define PI2 6.283185307179586
#define RECIPROCAL_PI 0.3183098861837907
#define EPSILON 1e-6
#define saturate(a) clamp(a, 0.0, 1.0)
float pow2(const in float x) { return x * x; }
// pow(b, e) for b >= 0 with the limits pow(0, e > 0) = 0 and pow(0, 0) = 1 (GLSL leaves both undefined).
float powPositive(float b, float e) { return b > 0.0 ? pow(b, e) : (e > 0.0 ? 0.0 : 1.0); }
vec3 pow2(const in vec3 x) { return x * x; }
float pow4(const in float x) { float x2 = x * x; return x2 * x2; }
float max3(const in vec3 v) { return max(max(v.x, v.y), v.z); }
float luminance(const in vec3 rgb) { return dot(rgb, vec3(0.2126, 0.7152, 0.0722)); }

vec2 uvToNdc(vec2 uv) { return vec2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0); }

// World direction of texel `uv` (top-left origin) on cube face `face` (+X,-X,+Y,-Y,+Z,-Z):
// textureLod(cube, cubeFaceDirection(f, uv)) reads back exactly that texel.
vec3 cubeFaceDirection(int face, vec2 uv) {
  vec2 st = uv * 2.0 - 1.0;
  if (face == 0) return vec3(1.0, -st.y, -st.x);
  if (face == 1) return vec3(-1.0, -st.y, st.x);
  if (face == 2) return vec3(st.x, 1.0, st.y);
  if (face == 3) return vec3(st.x, -1.0, -st.y);
  if (face == 4) return vec3(st.x, -st.y, 1.0);
  return vec3(-st.x, -st.y, -1.0);
}
