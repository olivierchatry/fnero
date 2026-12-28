#version 450
#extension GL_GOOGLE_include_directive : require
// three's CopyShader: tDiffuse * opacity (used by gfx::Bloom to blend its composite onto the scene).
#include "common.glsl"

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;
FRAG_UBO(1) CopyBlock { vec4 params; };  // opacity
FRAG_TEX(0) sampler2D tDiffuse;

void main() { outColor = params.x * texture(tDiffuse, vUv); }
