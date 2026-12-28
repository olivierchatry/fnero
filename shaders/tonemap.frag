#version 450
#extension GL_GOOGLE_include_directive : require
// gfx::OutputPass: three's OutputPass with NeutralToneMapping (Khronos PBR Neutral, what the TS
// renderer uses) followed by the sRGB transfer OETF. Input linear HDR, output display-referred sRGB.
#include "common.glsl"

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;
FRAG_UBO(1) OutputBlock { vec4 params; };  // toneMappingExposure, toneMapping (0 none, 1 neutral), unpremultiply
FRAG_TEX(0) sampler2D tDiffuse;

vec3 NeutralToneMapping(vec3 color) {
  const float StartCompression = 0.8 - 0.04;
  const float Desaturation = 0.15;
  color *= params.x;
  float x = min(color.r, min(color.g, color.b));
  float offset = x < 0.08 ? x - 6.25 * x * x : 0.04;
  color -= offset;
  float peak = max(color.r, max(color.g, color.b));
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
  if (params.z > 0.5 && outColor.a > 1e-4 && outColor.a < 1.0) outColor.rgb /= outColor.a;
  if (params.y > 0.5) outColor.rgb = NeutralToneMapping(outColor.rgb);
  outColor = sRGBTransferOETF(outColor);
}
