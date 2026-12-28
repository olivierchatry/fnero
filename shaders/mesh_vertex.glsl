// Body of pbr.vert / instanced.vert: three's MeshStandard/Basic vertex stage, in world space.
// Outputs (match pbr.frag / basic.frag / depth.frag): world position, world normal, color, uv.
#include "common.glsl"

layout(location = 0) in vec3 position;
layout(location = 1) in vec3 normal;
layout(location = 2) in vec4 color;
layout(location = 3) in vec2 uv;
#ifdef INSTANCED
layout(location = 4) in mat4 instanceMatrix;
layout(location = 8) in vec3 instanceColor;
#endif

CAMERA_BLOCK(VERT_UBO);
MODEL_BLOCK;  // modelFlags.x = vertexColors

layout(location = 0) out vec3 vWorldPosition;
layout(location = 1) out vec3 vNormal;
layout(location = 2) out vec4 vColor;
layout(location = 3) out vec2 vUv;

void main() {
  vec3 objectNormal = normal;
  vec4 p = vec4(position, 1.0);
  vColor = modelFlags.x > 0.5 ? color : vec4(1.0);
#ifdef INSTANCED
  // three's defaultnormal_vertex: divide by squared column length so non-uniform scale stays correct
  mat3 im = mat3(instanceMatrix);
  objectNormal /= vec3(dot(im[0], im[0]), dot(im[1], im[1]), dot(im[2], im[2]));
  objectNormal = im * objectNormal;
  p = instanceMatrix * p;
  vColor.rgb *= instanceColor;
#endif
  vec4 world = modelMatrix * p;
  vWorldPosition = world.xyz;
  vNormal = mat3(normalMatrix) * objectNormal;
  vUv = uv;
  gl_Position = projectionMatrix * viewMatrix * world;
}
