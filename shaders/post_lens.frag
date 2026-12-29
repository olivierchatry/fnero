#version 450
#extension GL_GOOGLE_include_directive : require
// Heat shimmer (lava, desert), boost chromatic aberration + radial speed blur,
// vignette, and the colour that drains away when the player crashes out. Computed in WebGL's bottom-left
// uv (the shimmer fades toward the top of the screen).
#include "common.glsl"

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

FRAG_UBO(1) LensBlock { vec4 params; };  // uTime, uHaze, uBoost, uLoss
#define uTime params.x
#define uHaze params.y
#define uBoost params.z
#define uLoss params.w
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
  vec3 col = sampleGL(uv).rgb;
  if (uBoost > 1e-5) {  // fades out long after a boost, until bright edges no longer show it
    vec2 ca = dc * r2 * 0.05 * uBoost;
    col.r = sampleGL(uv + ca).r;
    col.b = sampleGL(uv - ca).b;
  }
  if (uBoost > 0.01) {
    vec3 blur = col;
    for (int i = 1; i <= 6; i++) blur += sampleGL(uv - dc * float(i) * 0.012 * uBoost).rgb;
    col = mix(col, blur / 7.0, smoothstep(0.02, 0.2, r2));
  }
  if (uLoss > 0.0) {
    // Fire is hotter than any sunlit sand, or a purer red.
    float warm = (col.r - col.b) / max(max(col.r, col.b), 1e-3);
    float fire = max(smoothstep(0.88, 0.97, warm) * smoothstep(0.25, 0.9, col.r), smoothstep(0.4, 0.8, warm) * smoothstep(1.2, 2.2, col.r));
    vec3 dusk = mix(col, mix(luminance(col), max3(col), 0.35) * vec3(0.72, 0.88, 1.15), 0.72);
    col = mix(col, dusk * dusk / (dusk + 0.45) * 0.75, uLoss * (1.0 - fire)) * (1.0 - uLoss * r2 * 0.9);
  }
  col *= 1.0 - r2 * 0.55;
  outColor = vec4(col, 1.0);
}
