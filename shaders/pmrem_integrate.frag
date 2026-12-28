#version 450
#extension GL_GOOGLE_include_directive : require
// gfx::EnvironmentMap: three r188 PMREMGenerator brute-force GGX integration for the rough levels.
#include "common.glsl"

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;
FRAG_UBO(1) PmremBlock { vec4 params; };  // face, roughness, sourceLod, sourceSize
FRAG_TEX(0) samplerCube envMap;

void main() {
  vec3 N = normalize(cubeFaceDirection(int(params.x), vUv));
  float roughness = params.y;
  float sourceLod = params.z;
  int sourceSize = int(params.w);
  float alpha = roughness * roughness;
  float alpha2 = alpha * alpha;
  float texelSize = 2.0 / float(sourceSize);
  vec3 prefilteredColor = vec3(0.0);
  float totalWeight = 0.0;
  for (int face = 0; face < 3; face++) {
    for (int y = 0; y < sourceSize; y++) {
      for (int x = 0; x < sourceSize; x++) {
        vec2 uv = (vec2(x, y) + 0.5) * texelSize - 1.0;
        vec3 texelDirection = face == 0 ? vec3(1.0, uv) : (face == 1 ? vec3(uv.x, 1.0, uv.y) : vec3(uv, 1.0));
        float invDistance = inversesqrt(1.0 + dot(uv, uv));
        float NdotL = dot(N, texelDirection);
        texelDirection *= NdotL < 0.0 ? -1.0 : 1.0;
        NdotL = abs(NdotL) * invDistance;
        float d = 1.0 + alpha2 + (alpha2 - 1.0) * NdotL;
        float weight = NdotL * invDistance * invDistance * invDistance / (d * d);
        prefilteredColor += textureLod(envMap, texelDirection, sourceLod).rgb * weight;
        totalWeight += weight;
      }
    }
  }
  outColor = vec4(prefilteredColor / totalWeight, 1.0);
}
