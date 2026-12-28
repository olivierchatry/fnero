#version 450
#extension GL_GOOGLE_include_directive : require
// gfx::EnvironmentMap: three r188 PMREMGenerator fromScene(sigma) spherical gaussian pre-blur.
#include "common.glsl"

#define SAMPLES 20
#define GOLDEN_ANGLE 2.39996322973
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;
FRAG_UBO(1) PmremBlock { vec4 params; };  // face, -, -, sigma
FRAG_TEX(0) samplerCube envMap;

void main() {
  vec3 outputDirection = normalize(cubeFaceDirection(int(params.x), vUv));
  float sigma = params.w;
  vec3 up = abs(outputDirection.z) < 0.999 ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0);
  vec3 tangent = normalize(cross(up, outputDirection));
  vec3 bitangent = cross(outputDirection, tangent);
  float thetaMax = min(3.0 * sigma, PI);
  float truncation = 1.0 - exp(-0.5 * thetaMax * thetaMax / (sigma * sigma));
  vec3 accumColor = vec3(0.0);
  float accumWeight = 0.0;
  for (int i = 0; i < SAMPLES; i++) {
    float stratum = (float(i) + 0.5) / float(SAMPLES);
    float theta = sigma * sqrt(-2.0 * log(1.0 - stratum * truncation));
    float phi = float(i) * GOLDEN_ANGLE;
    vec3 offset = cos(phi) * tangent + sin(phi) * bitangent;
    vec3 sampleDirection = cos(theta) * outputDirection + sin(theta) * offset;
    float weight = sin(theta) / theta;
    accumColor += weight * textureLod(envMap, sampleDirection, 0.0).rgb;
    accumWeight += weight;
  }
  outColor = vec4(accumColor / accumWeight, 1.0);
}
