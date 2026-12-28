#version 450
#extension GL_GOOGLE_include_directive : require
// postFx.ts LensShader: heat shimmer (lava, desert), boost chromatic aberration + radial speed blur,
// vignette. Computed in WebGL's bottom-left uv (the shimmer fades toward the top of the screen).
#include "common.glsl"

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

FRAG_UBO(1) LensBlock { vec4 params; };  // uTime, uHaze, uBoost
#define uTime params.x
#define uHaze params.y
#define uBoost params.z
FRAG_TEX(0) sampler2D tDiffuse;

vec4 sampleGL(vec2 uv) { return texture(tDiffuse, vec2(uv.x, 1.0 - uv.y)); }

void main() {
  vec2 uv = vec2(vUv.x, 1.0 - vUv.y);
  if (uHaze > 0.0) {
    float n = sin(uv.y * 95.0 + uTime * 6.3) * sin(uv.x * 37.0 + uTime * 3.1)
            + sin((uv.x + uv.y) * 61.0 - uTime * 4.7) * 0.6;
    uv += vec2(n * 0.0011, n * 0.0006) * uHaze * (1.0 - smoothstep(0.05, 0.85, uv.y));
  }
  vec2 dc = uv - 0.5;
  float r2 = dot(dc, dc);
  vec2 ca = dc * r2 * 0.05 * uBoost;
  vec3 col = vec3(
    sampleGL(uv + ca).r,
    sampleGL(uv).g,
    sampleGL(uv - ca).b
  );
  if (uBoost > 0.01) {
    vec3 blur = col;
    for (int i = 1; i <= 6; i++) blur += sampleGL(uv - dc * float(i) * 0.012 * uBoost).rgb;
    col = mix(col, blur / 7.0, smoothstep(0.02, 0.2, r2));
  }
  col *= 1.0 - r2 * 0.55;
  outColor = vec4(col, 1.0);
}
