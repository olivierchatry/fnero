#version 450
#extension GL_GOOGLE_include_directive : require
// gfx::OutputPass: three's OutputPass with NeutralToneMapping (Khronos PBR Neutral)
// followed by the sRGB transfer OETF. Input linear HDR, output display-referred sRGB.
#include "common.glsl"

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;
FRAG_TEX(0) sampler2D tDiffuse;

vec3 NeutralToneMapping(vec3 color) {
  const float StartCompression = 0.8 - 0.04;
  const float Desaturation = 0.15;
  float x = min(color.r, min(color.g, color.b));
  float offset = x < 0.08 ? x - 6.25 * x * x : 0.04;
  color -= offset;
  float peak = max3(color);
  if (peak < StartCompression) return color;
  float d = 1. - StartCompression;
  float newPeak = 1. - d * d / (peak + d - StartCompression);
  color *= newPeak / peak;
  float g = 1. - 1. / (Desaturation * (peak - newPeak) + 1.);
  return mix(color, vec3(newPeak), g);
}

vec4 sRGBTransferOETF(in vec4 value) {
  return vec4(mix(pow(value.rgb, vec3(0.41666)) * 1.055 - vec3(0.055), value.rgb * 12.92,
                  vec3(lessThanEqual(value.rgb, vec3(0.0031308)))), value.a);
}

void main() {
  outColor = texture(tDiffuse, vUv);
  outColor.rgb = NeutralToneMapping(outColor.rgb);
  outColor = sRGBTransferOETF(outColor);
}
