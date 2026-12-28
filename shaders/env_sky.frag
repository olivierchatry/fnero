#version 450
#extension GL_GOOGLE_include_directive : require
// Venue IBL source: the gradient sky dome of voxelScene.ts buildEnvScene() (HDR sun, neon horizon
// bands), evaluated per cube texel for gfx::EnvironmentMap::fromShader().
#include "common.glsl"

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;
FRAG_UBO(1) PmremBlock { vec4 params; };  // params.x = cube face
FRAG_UBO(2) SkyBlock { vec4 uTop; vec4 uHorizon; vec4 uBottom; vec4 uSun; vec4 uSunDir; vec4 uGlow; };

void main() {
  vec3 d = normalize(cubeFaceDirection(int(params.x), vUv));
  vec3 c = d.y > 0.0 ? mix(uHorizon.rgb, uTop.rgb, smoothstep(0.0, 0.6, d.y)) : mix(uHorizon.rgb, uBottom.rgb, 1.0 - smoothstep(-0.25, 0.0, d.y));
  c += uSun.rgb * pow(max(dot(d, uSunDir.xyz), 0.0), 400.0) + uSun.rgb * 0.01 * pow(max(dot(d, uSunDir.xyz), 0.0), 8.0);
  float band = step(0.9, fract(atan(d.z, d.x) * 6.0)) * smoothstep(0.0, 0.06, d.y) * (1.0 - smoothstep(0.12, 0.3, d.y));
  c += uGlow.rgb * band;
  outColor = vec4(c, 1.0);
}
