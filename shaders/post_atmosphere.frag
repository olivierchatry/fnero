#version 450
#extension GL_GOOGLE_include_directive : require
// postFx.ts AtmosphereShader. Depth-aware atmosphere: gradient sky + sun disc on background pixels,
// exp² distance fog plus analytic exponential height fog (dense haze filling the void under the
// elevated track) with forward Mie-like sun in-scattering, then screen-space volumetric light shafts
// (god rays) marched toward the sun through the sky mask so track, pylons and skyline occlude them.
#include "post_common.glsl"

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

FRAG_UBO(1) AtmosphereBlock {
  mat4 uInvProj;
  mat4 uCamWorld;
  vec4 uCamPosAspect;      // uCamPos, uAspect
  vec4 uSunDirVisible;     // uSunDir, uSunVisible
  vec4 uSunUVTarget;       // uSunUV (top-left origin), target height
  vec4 uSunColor4;
  vec4 uSkyTop4;
  vec4 uSkyHorizon4;
  vec4 uFogColor4;
  vec4 uHeightFogColor4;
  vec4 uFogParams;         // uFogDensity, uHeightFog, uHeightFalloff, uHeightBase
  vec4 uRayParams;         // uGodRays, uSunDisc
  vec4 uSkyBands[9];       // BG2 sky colours from the horizon upwards
};
#define uCamPos uCamPosAspect.xyz
#define uAspect uCamPosAspect.w
#define uSunDir uSunDirVisible.xyz
#define uSunVisible uSunDirVisible.w
#define uSunUV uSunUVTarget.xy
#define uSunColor uSunColor4.rgb
#define uSkyTop uSkyTop4.rgb
#define uSkyHorizon uSkyHorizon4.rgb
#define uFogColor uFogColor4.rgb
#define uHeightFogColor uHeightFogColor4.rgb
#define uFogDensity uFogParams.x
#define uHeightFog uFogParams.y
#define uHeightFalloff uFogParams.z
#define uHeightBase uFogParams.w
#define uGodRays uRayParams.x
#define uSunDisc uRayParams.y

FRAG_TEX(0) sampler2D tDiffuse;
FRAG_TEX(1) sampler2D tDepth;
FRAG_TEX(2) sampler2D tVolume;

vec3 worldAt(vec2 uv, float depth) { return worldAtMatrices(uInvProj, uCamWorld, uv, depth); }

vec3 skyGradient(float h) {
  if (uSkyBands[0].w == 0.0) {
    vec3 sky = mix(uSkyHorizon, uSkyTop, pow(clamp(h, 0.0, 1.0), 0.55));
    return mix(sky, uFogColor, clamp(-h * 4.0, 0.0, 1.0));
  }
  // Each stop spans five rows on the outer voxel ring.
  float band = clamp((h - 0.09) / 0.05, 0.0, 8.0);
  int i = min(int(band), 7);
  vec3 gradient = mix(uSkyBands[i].rgb, uSkyBands[i + 1].rgb, band - float(i));
  vec3 sky = mix(uFogColor, gradient, smoothstep(0.0, 0.15, h));
  return mix(sky, uSkyTop, smoothstep(0.46, 1.0, h));
}

void main() {
  vec3 col = texture(tDiffuse, vUv).rgb;
  float depth = texture(tDepth, vUv).r;
  vec3 dir = normalize(worldAt(vUv, 1.0) - uCamPos);
  float mu = max(dot(dir, uSunDir), 0.0);
  vec3 scatter = uSunColor * (pow(mu, 12.0) * 0.25 + pow(mu, 96.0) * 0.8);
  float jitter = fract(52.9829189 * fract(dot(glFragCoord(uSunUVTarget.z), vec2(0.06711056, 0.00583715))));
  bool isSky = depth >= 0.99999;

  if (isSky) {
    col = skyGradient(dir.y) + scatter * 0.3 + uSunColor * uSunDisc * smoothstep(0.9994, 0.9998, mu);
  } else {
    vec3 d = worldAt(vUv, depth) - uCamPos;
    float dist = length(d);
    float fd = uFogDensity * dist;
    float distTrans = exp(-fd * fd);
    // Closed-form integral of density = a * exp(-b * (y - base)) along the view ray.
    float b = uHeightFalloff;
    float by = b * d.y;
    float line = abs(by) > 1e-4 ? (1.0 - exp(-by)) / by : 1.0;
    float heightOpt = uHeightFog * exp(-b * (uCamPos.y - uHeightBase)) * line * dist;
    float heightTrans = exp(-min(heightOpt, 30.0));
    vec3 fogged = mix(uHeightFogColor + scatter * 0.35, col, heightTrans);
    fogged = mix(uFogColor + scatter * 0.25, fogged, distTrans);
    // At the two backdrop radii the track's exp² fog would be opaque.
    // Fade distant silhouettes into the sky, with more haze on the outer ring.
    float horizon = uSkyBands[0].w * smoothstep(1100.0, 1300.0, dist) * smoothstep(0.0, 0.03, dir.y);
    if (horizon > 0.0) {
      float clarity = mix(0.87, 0.67, smoothstep(1750.0, 1900.0, dist));
      vec3 backdrop = mix(skyGradient(dir.y) + scatter * 0.3, col + scatter * 0.15,
                          clarity * smoothstep(0.03, 0.135, dir.y));
      fogged = mix(fogged, backdrop, horizon);
    }
    col = fogged;
  }

  // Temporally accumulated participating medium (fog + floodlight shafts), see VolumetricPass.
  vec4 vol = texture(tVolume, vUv);
  col = col * vol.a + vol.rgb;

  if (uGodRays > 0.0 && uSunVisible > 0.0) {
    const int STEPS = 40;
    vec2 delta = (uSunUV - vUv) / float(STEPS);
    vec2 uv = vUv + delta * jitter;
    float decay = 1.0;
    float shafts = 0.0;
    for (int i = 0; i < STEPS; i++) {
      vec2 o = (uv - uSunUV) * vec2(uAspect, 1.0);
      float sky = step(0.99999, texture(tDepth, clamp(uv, 0.001, 0.999)).r);
      shafts += sky * exp(-dot(o, o) * 22.0) * decay;
      decay *= 0.965;
      uv += delta;
    }
    col += uSunColor * (shafts / float(STEPS)) * uGodRays * uSunVisible;
  }

  outColor = vec4(col, 1.0);
}
