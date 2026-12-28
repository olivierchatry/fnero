#version 450
#extension GL_GOOGLE_include_directive : require
// lightBeams.ts createBeamMaterial(): additive volumetric beam, fresnel edges, apex/base fades, dust.
#include "common.glsl"

layout(location = 0) in vec3 vN;
layout(location = 1) in vec3 vV;
layout(location = 2) in vec3 vW;
layout(location = 3) in vec3 vCol;
layout(location = 4) in float vT;
layout(location = 0) out vec4 outColor;

FRAG_UBO(1) BeamBlock { vec4 params; };  // uIntensity, uTime
#define uIntensity params.x
#define uTime params.y

void main() {
  float facing = abs(dot(normalize(vN), normalize(vV)));
  float along = smoothstep(0.0, 0.06, vT) * pow(max(1.0 - vT, 0.0), 1.3);
  float dust = 0.72 + 0.28 * sin(vW.x * 0.37 + uTime * 1.3) * sin(vW.y * 0.23 - uTime * 0.9) * sin(vW.z * 0.31 + uTime * 0.7);
  outColor = vec4(vCol * (facing * facing * along * dust * uIntensity), 1.0);
}
