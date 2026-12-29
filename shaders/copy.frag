#version 450
#extension GL_GOOGLE_include_directive : require
// gfx::Bloom blends its composite onto the scene with it.
#include "common.glsl"

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;
FRAG_TEX(0) sampler2D tDiffuse;

void main() { outColor = texture(tDiffuse, vUv); }
