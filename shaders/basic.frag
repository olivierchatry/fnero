#version 450
#extension GL_GOOGLE_include_directive : require
// gfx::BasicMaterial: three's MeshBasicMaterial (unlit color * vertex/instance color).
#include "common.glsl"

layout(location = 2) in vec4 vColor;
layout(location = 0) out vec4 outColor;

// Mirrors gfx::BasicMaterialUniforms
FRAG_UBO(1) MaterialBlock {
  vec4 diffuse;  // rgb = color, a = opacity
  vec4 flags;    // transparent
};

void main() {
  vec4 diffuseColor = diffuse * vColor;
  outColor = vec4(diffuseColor.rgb, flags.x > 0.5 ? diffuseColor.a : 1.0);
}
