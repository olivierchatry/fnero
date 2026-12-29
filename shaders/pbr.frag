#version 450
#extension GL_GOOGLE_include_directive : require
// gfx::StandardMaterial: port of three r188 MeshStandardMaterial / MeshPhysicalMaterial (clearcoat),
// lighting done in world space. Lights: hemisphere, 1 directional (+ PCF shadow), point, spot,
// PMREM environment (gfx::EnvironmentMap). Output: linear HDR radiance, alpha = opacity if transparent.
#include "common.glsl"

layout(location = 0) in vec3 vWorldPosition;
layout(location = 1) in vec3 vNormal;
layout(location = 2) in vec4 vColor;
layout(location = 3) in vec2 vUv;
layout(location = 0) out vec4 outColor;

#define MAX_POINT_LIGHTS 4
#define MAX_SPOT_LIGHTS 5

CAMERA_BLOCK(FRAG_UBO);

// Mirrors gfx::StandardMaterialUniforms
FRAG_UBO(1) MaterialBlock {
  vec4 diffuse;        // rgb = color, a = opacity
  vec4 emissive;       // rgb = emissive * emissiveIntensity
  vec4 pbr;            // roughness, metalness, clearcoat, clearcoatRoughness
  vec4 flags;          // receiveShadow, useMap (2: deck lookup), useEmissiveMap, transparent
  vec4 facetSize;      // x: voxel size of a hull, 0 for anything else
};

// Mirrors gfx::LightUniforms
struct PointLight { vec4 position; vec4 color; };
struct SpotLight { vec4 position; vec4 direction; vec4 color; };  // w: cosines of the cone, then of its full light
FRAG_UBO(2) LightBlock {
  vec4 hemiSkyColor;      // rgb = color * intensity
  vec4 hemiGroundColor;   // rgb = groundColor * intensity
  vec4 hemiDirection;     // xyz toward the sky
  vec4 dirColor;          // rgb = color * intensity
  vec4 dirDirection;      // xyz toward the light
  mat4 shadowMatrix;      // world -> shadow uv (top-left origin) + depth
  vec4 shadowParams;      // bias, texel size, enabled
  vec4 counts;            // numPoint, numSpot, hasEnvMap, envMapMaxLod
  PointLight pointLights[MAX_POINT_LIGHTS];
  SpotLight spotLights[MAX_SPOT_LIGHTS];
};

FRAG_TEX(0) sampler2D map;
FRAG_TEX(1) sampler2D emissiveMap;
FRAG_TEX(2) samplerCube envMap;
FRAG_TEX(3) sampler2D dfgLUT;
FRAG_TEX(4) sampler2DShadow shadowMap;

struct Surface {
  vec3 normal, viewDir;
  vec3 diffuse;       // base colour of the non-metal part
  vec3 specularF0;    // 0.04 for a dielectric, the base colour for a metal
  float roughness;
  vec2 dfg;
  vec3 energyCompensation;
  float clearcoatRoughness;
};
const float DIELECTRIC_F0 = 0.04;  // ior 1.5, also of the clear coat

vec3 diffuseLight = vec3(0.0), specularLight = vec3(0.0), clearcoatLight = vec3(0.0);

// --- bsdfs ---
vec3 F_Schlick(vec3 f0, float dotVH) {
  float fresnel = exp2((-5.55473 * dotVH - 6.98316) * dotVH);
  return f0 * (1.0 - fresnel) + fresnel;
}
float V_GGX_SmithCorrelated(float alpha, float dotNL, float dotNV) {
  float a2 = pow2(alpha);
  float gv = dotNL * sqrt(a2 + (1.0 - a2) * pow2(dotNV));
  float gl = dotNV * sqrt(a2 + (1.0 - a2) * pow2(dotNL));
  return 0.5 / max(gv + gl, EPSILON);
}
float D_GGX(float alpha, float dotNH) {
  float a2 = pow2(alpha);
  float denom = pow2(dotNH) * (a2 - 1.0) + 1.0;
  return RECIPROCAL_PI * a2 / pow2(denom);
}
// three's computeMultiscattering for one F0
void scatter(vec2 dfg, vec3 f0, out vec3 single, out vec3 multi) {
  single = f0 * dfg.x + dfg.y;
  float Ems = 1.0 - (dfg.x + dfg.y);
  vec3 Favg = f0 + (1.0 - f0) * 0.047619;
  multi = single * Favg / (1.0 - Ems * Favg) * Ems;
}

// --- lights_pars_begin ---
float falloff(vec3 toLight) { return 1.0 / max(dot(toLight, toLight), 0.01); }
vec3 getHemisphereLightIrradiance(vec3 normal) {
  float dotNL = dot(normal, hemiDirection.xyz);
  float hemiDiffuseWeight = 0.5 * dotNL + 0.5;
  return mix(hemiGroundColor.rgb, hemiSkyColor.rgb, hemiDiffuseWeight);
}
vec3 getHemisphereLightRadiance(vec3 radianceVec, float roughness) {
  float alpha = pow2(roughness);
  float t = 2.0 * alpha / (1.0 + alpha);
  float dotRL = dot(radianceVec, hemiDirection.xyz);
  float pixelHalfWidth = 0.5 * length(vec2(dFdx(dotRL), dFdy(dotRL)));
  float lobeWidth2 = pow2(t) * (1.0 - pow2(dotRL));
  float upper = sqrt(pow2(dotRL + pixelHalfWidth) + lobeWidth2);
  float lower = sqrt(pow2(dotRL - pixelHalfWidth) + lobeWidth2);
  float hemiSpecularWeight = saturate(dotRL / max(upper + lower, 2e-4) + 0.5);
  return mix(hemiGroundColor.rgb, hemiSkyColor.rgb, hemiSpecularWeight) * RECIPROCAL_PI;
}
// What the sky and the venue send from the mirror direction, blurred by the roughness (PMREM cube with
// Filament LOD mapping).
vec3 indirectSpecular(vec3 reflected, vec3 normal, float roughness) {
  vec3 dir = normalize(mix(reflected, normal, pow4(roughness)));
  vec3 light = getHemisphereLightRadiance(dir, roughness);
  if (counts.z > 0.5) light += textureLod(envMap, dir, counts.w * roughness * (2.0 - roughness)).rgb;
  return light;
}

// --- shadowmap_pars_fragment (PCF: 5 Vogel-disk hardware-compare taps) ---
vec2 vogelDiskSample(int sampleIndex, int samplesCount, float phi) {
  const float goldenAngle = 2.399963229728653;
  float r = sqrt((float(sampleIndex) + 0.5) / float(samplesCount));
  float theta = float(sampleIndex) * goldenAngle + phi;
  return vec2(cos(theta), sin(theta)) * r;
}
float getShadow(vec4 shadowCoord) {
  float shadow = 1.0;
  shadowCoord.xyz /= shadowCoord.w;
  shadowCoord.z += shadowParams.x;
  bool inFrustum = shadowCoord.x >= 0.0 && shadowCoord.x <= 1.0 && shadowCoord.y >= 0.0 && shadowCoord.y <= 1.0;
  if (inFrustum && shadowCoord.z <= 1.0) {
    vec2 radius = vec2(shadowParams.y);
    float phi = interleavedGradientNoise(gl_FragCoord.xy) * PI2;
    shadow = (
      texture(shadowMap, vec3(shadowCoord.xy + vogelDiskSample(0, 5, phi) * radius, shadowCoord.z)) +
      texture(shadowMap, vec3(shadowCoord.xy + vogelDiskSample(1, 5, phi) * radius, shadowCoord.z)) +
      texture(shadowMap, vec3(shadowCoord.xy + vogelDiskSample(2, 5, phi) * radius, shadowCoord.z)) +
      texture(shadowMap, vec3(shadowCoord.xy + vogelDiskSample(3, 5, phi) * radius, shadowCoord.z)) +
      texture(shadowMap, vec3(shadowCoord.xy + vogelDiskSample(4, 5, phi) * radius, shadowCoord.z))
    ) * 0.2;
  }
  return shadow;
}

// three's RE_Direct
void addLight(vec3 color, vec3 lightDir, Surface s) {
  vec3 halfDir = normalize(lightDir + s.viewDir);
  float dotNL = saturate(dot(s.normal, lightDir)), dotNV = saturate(dot(s.normal, s.viewDir));
  float dotNH = saturate(dot(s.normal, halfDir)), dotVH = saturate(dot(s.viewDir, halfDir));
  vec3 irradiance = dotNL * color;
  float alpha = pow2(s.roughness);
  specularLight += irradiance * F_Schlick(s.specularF0, dotVH) *
                   (V_GGX_SmithCorrelated(alpha, dotNL, dotNV) * D_GGX(alpha, dotNH)) * s.energyCompensation;
  vec3 dielectric = F_Schlick(vec3(DIELECTRIC_F0), dotVH);
  diffuseLight += irradiance * (RECIPROCAL_PI * s.diffuse) * (1.0 - dielectric);
  if (pbr.z > 0.0) {
    alpha = pow2(s.clearcoatRoughness);
    clearcoatLight += irradiance * dielectric * (V_GGX_SmithCorrelated(alpha, dotNL, dotNV) * D_GGX(alpha, dotNH));
  }
}

// Deck lookup (StandardMaterial::deckTiles; flags.y = 2): vUv is the deck position in tiles
// from the track bounds' top-left tile (x < 0: untextured, white). emissiveMap holds per tile the
// average colour (rgb, mipmapped) and the tile's atlas block (a, mip 0). map is the atlas of the
// distinct 8x8 tiles: 4 mips, each block self-contained, so it is sampled at an explicit LOD (no
// anisotropy) with the footprint clamped inside its block. From one tile per pixel on, the averages
// take over with hardware trilinear + anisotropic filtering.
vec3 deckColor() {
  vec2 dx = dFdx(vUv), dy = dFdy(vUv);
  if (vUv.x < -0.5) return vec3(1.0);
  vec2 grid = vec2(textureSize(emissiveMap, 0));
  // Atlas texels per pixel along the longer axis, allowing 2:1 anisotropy.
  float lod = log2(max(max(length(dx), length(dy)) * 8.0, 1e-8)) - 1.0;  // log2(0) is undefined
  if (lod >= 3.0) return textureGrad(emissiveMap, vUv / grid, dx / grid, dy / grid).rgb;
  ivec2 tile = clamp(ivec2(floor(vUv)), ivec2(0), ivec2(grid) - 1);
  float block = floor(texelFetch(emissiveMap, tile, 0).a + 0.5);
  vec2 atlas = vec2(textureSize(map, 0));
  float perRow = atlas.x / 8.0;
  vec2 origin = vec2(mod(block, perRow), floor(block / perRow)) * 8.0;
  float m = max(lod, 0.0);
  float h = 0.5 * exp2(ceil(m));  // half a texel of the coarser mip, in level-0 texels
  vec2 local = clamp((vUv - vec2(tile)) * 8.0, vec2(h), vec2(8.0 - h));
  return textureLod(map, (origin + local) / atlas, m).rgb;
}

void main() {
  vec4 diffuseColor = diffuse;
  if (flags.y > 1.5) diffuseColor.rgb *= deckColor();
  else if (flags.y > 0.5) diffuseColor *= texture(map, vUv);  // map_fragment (sRGB textures decode in hardware)
  // Voxel hull (StandardMaterial::facetSize): vNormal is smooth, vColor = paint * face shade, a = shade.
  // Flat faces while a voxel covers 8+ pixels; under 3 the steps blend to the smooth hull, as an
  // average of the faces would look, instead of aliasing into moire.
  float facet = 1.0;
  vec3 facetNormal = vec3(0.0);
  vec4 vertexColor = vColor;
  if (facetSize.x > 0.0) {
    vec3 dx = dFdx(vWorldPosition), dy = dFdy(vWorldPosition);
    facetNormal = normalize(cross(dx, dy));
    facetNormal *= dot(facetNormal, vNormal) < 0.0 ? -1.0 : 1.0;
    facet = smoothstep(3.0, 8.0, facetSize.x / max(min(length(dx), length(dy)), 1e-6));
    vec3 n = normalize(vNormal);
    float smoothShade = mix(0.88, n.y > 0.0 ? 1.0 : 0.65, n.y * n.y);  // hullGeometry's face shades
    vertexColor.rgb = mix(vColor.rgb / max(vColor.a, 0.01) * smoothShade, vColor.rgb, facet);
    vertexColor.a = 1.0;
  }
  diffuseColor *= vertexColor;                             // color_fragment (vertex and/or instance color)
  float metalness = pbr.y;

  vec3 normal = normalize(vNormal);
  if (facetSize.x > 0.0) normal = normalize(mix(normal, facetNormal, facet));
  vec3 emitted = emissive.rgb;
  if (flags.z > 0.5) emitted *= texture(emissiveMap, vUv).rgb;

  // lights_physical_fragment. Curved surfaces are rougher, so that sub-pixel highlights do not sparkle.
  Surface s;
  s.normal = normal;
  s.viewDir = normalize(cameraPosition - vWorldPosition);
  s.diffuse = diffuseColor.rgb * (1.0 - metalness);
  s.specularF0 = mix(vec3(DIELECTRIC_F0), diffuseColor.rgb, metalness);
  float curvature = max3(max(abs(dFdx(normal)), abs(dFdy(normal))));
  s.roughness = min(max(pbr.x, 0.045) + curvature, 1.0);
  s.clearcoatRoughness = min(max(pbr.w, 0.045) + curvature, 1.0);
  float dotNV = saturate(dot(normal, s.viewDir));
  s.dfg = textureLod(dfgLUT, vec2(s.roughness, dotNV), 0.0).rg;
  s.energyCompensation = 1.0 + s.specularF0 * (1.0 / (s.dfg.x + s.dfg.y) - 1.0);

  // lights_fragment_begin
  for (int i = 0; i < int(counts.x); i++) {
    vec3 toLight = pointLights[i].position.xyz - vWorldPosition;
    addLight(pointLights[i].color.rgb * falloff(toLight), normalize(toLight), s);
  }
  for (int i = 0; i < int(counts.y); i++) {
    vec3 toLight = spotLights[i].position.xyz - vWorldPosition, dir = normalize(toLight);
    float cone = smoothstep(spotLights[i].position.w, spotLights[i].direction.w, dot(dir, spotLights[i].direction.xyz));
    if (cone > 0.0) addLight(spotLights[i].color.rgb * cone * falloff(toLight), dir, s);
  }
  if (dot(dirColor.rgb, dirColor.rgb) > 0.0) {
    vec3 color = dirColor.rgb;
    if (shadowParams.z > 0.5 && flags.x > 0.5) color *= getShadow(shadowMatrix * vec4(vWorldPosition, 1.0));
    addLight(color, dirDirection.xyz, s);
  }

  // lights_fragment_maps + lights_fragment_end
  vec3 irradiance = getHemisphereLightIrradiance(normal);
  if (counts.z > 0.5) irradiance += PI * textureLod(envMap, normal, counts.w).rgb;
  vec3 single, multi, metalSingle, metalMulti;
  scatter(s.dfg, vec3(DIELECTRIC_F0), single, multi);
  scatter(s.dfg, diffuseColor.rgb, metalSingle, metalMulti);
  diffuseLight += irradiance * (RECIPROCAL_PI * s.diffuse) * (1.0 - single - multi);
  vec3 reflected = reflect(-s.viewDir, normal);
  specularLight += indirectSpecular(reflected, normal, s.roughness) * (mix(single, metalSingle, metalness) + mix(multi, metalMulti, metalness));

  vec3 outgoingLight = diffuseLight + specularLight + emitted;
  if (pbr.z > 0.0) {
    vec2 fab = textureLod(dfgLUT, vec2(s.clearcoatRoughness, dotNV), 0.0).rg;
    clearcoatLight += indirectSpecular(reflected, normal, s.clearcoatRoughness) * (DIELECTRIC_F0 * fab.x + fab.y);
    outgoingLight = outgoingLight * (1.0 - pbr.z * F_Schlick(vec3(DIELECTRIC_F0), dotNV)) + clearcoatLight * pbr.z;
  }

  // opaque_fragment
  outColor = vec4(outgoingLight, flags.w > 0.5 ? diffuseColor.a : 1.0);
}
