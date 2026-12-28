#version 450
#extension GL_GOOGLE_include_directive : require
// gfx::Bloom step 3: UnrealBloomPass composite of the 5 blurred mips into renderTargetsHorizontal[0];
// copy.frag then adds it onto the scene with (premultiplied) additive blending.
#include "common.glsl"

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;
FRAG_UBO(1) CompositeBlock {
  vec4 params;        // bloomStrength, bloomRadius
  vec4 bloomFactors;  // mips 0..3 (mip 4 in params.z)
  vec4 bloomTintColors[5];
};
FRAG_TEX(0) sampler2D blurTexture1;
FRAG_TEX(1) sampler2D blurTexture2;
FRAG_TEX(2) sampler2D blurTexture3;
FRAG_TEX(3) sampler2D blurTexture4;
FRAG_TEX(4) sampler2D blurTexture5;

float lerpBloomFactor(const in float factor) {
  float mirrorFactor = 1.2 - factor;
  return mix(factor, mirrorFactor, params.y);
}

void main() {
  vec3 bloom = 3.0 * params.x * (
    lerpBloomFactor(bloomFactors.x) * bloomTintColors[0].rgb * texture(blurTexture1, vUv).rgb +
    lerpBloomFactor(bloomFactors.y) * bloomTintColors[1].rgb * texture(blurTexture2, vUv).rgb +
    lerpBloomFactor(bloomFactors.z) * bloomTintColors[2].rgb * texture(blurTexture3, vUv).rgb +
    lerpBloomFactor(bloomFactors.w) * bloomTintColors[3].rgb * texture(blurTexture4, vUv).rgb +
    lerpBloomFactor(params.z) * bloomTintColors[4].rgb * texture(blurTexture5, vUv).rgb);
  float bloomAlpha = max(bloom.r, max(bloom.g, bloom.b));
  outColor = vec4(bloom, bloomAlpha);
}
