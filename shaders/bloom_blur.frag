#version 450
#extension GL_GOOGLE_include_directive : require
// gfx::Bloom step 2: UnrealBloomPass separable gaussian (bilinear tap pairs, up to 12 pairs).
#include "common.glsl"

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;
FRAG_UBO(1) BlurBlock {
  vec4 invSizeDirection;  // invSize.xy, direction.xy
  vec4 params;            // centerWeight, kernelPairs
  vec4 gaussianOffsets[3];
  vec4 gaussianWeights[3];
};
FRAG_TEX(0) sampler2D colorTexture;

void main() {
  vec3 diffuseSum = texture(colorTexture, vUv).rgb * params.x;
  for (int i = 0; i < int(params.y); i++) {
    vec2 uvOffset = invSizeDirection.zw * invSizeDirection.xy * gaussianOffsets[i >> 2][i & 3];
    vec3 sample1 = texture(colorTexture, vUv + uvOffset).rgb;
    vec3 sample2 = texture(colorTexture, vUv - uvOffset).rgb;
    diffuseSum += (sample1 + sample2) * gaussianWeights[i >> 2][i & 3];
  }
  outColor = vec4(diffuseSum, 1.0);
}
