#version 450
#extension GL_GOOGLE_include_directive : require
// gfx::Bloom step 1: three's LuminosityHighPassShader (defaultColor 0, defaultOpacity 0).
#include "common.glsl"

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;
FRAG_UBO(1) HighPassBlock { vec4 params; };  // luminosityThreshold, smoothWidth
FRAG_TEX(0) sampler2D tDiffuse;

void main() {
  vec4 texel = clamp(texture(tDiffuse, vUv), 0.0, 65504.0);
  float v = luminance(texel.xyz);
  float alpha = smoothstep(params.x, params.x + params.y, v);
  outColor = mix(vec4(0.0), texel, alpha);
}
