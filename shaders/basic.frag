#version 450
#extension GL_GOOGLE_include_directive : require
// gfx::BasicMaterial: three's MeshBasicMaterial (unlit color * map * vertex/instance color).
#include "common.glsl"

layout(location = 0) in vec3 vWorldPosition;
layout(location = 1) in vec3 vNormal;
layout(location = 2) in vec4 vColor;
layout(location = 3) in vec2 vUv;
layout(location = 0) out vec4 outColor;

// Mirrors gfx::BasicMaterialUniforms
FRAG_UBO(1) MaterialBlock {
  vec4 diffuse;  // rgb = color, a = opacity
  vec4 flags;    // useMap, transparent
};
FRAG_TEX(0) sampler2D map;

void main() {
  vec4 diffuseColor = diffuse;
  if (flags.x > 0.5) diffuseColor *= texture(map, vUv);
  diffuseColor *= vColor;
  outColor = vec4(diffuseColor.rgb, flags.y > 0.5 ? diffuseColor.a : 1.0);
}
