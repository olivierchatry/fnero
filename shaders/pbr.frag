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
  vec4 flags;          // envMapIntensity, useMap (2: deck lookup), useEmissiveMap, transparent
  vec4 flags2;         // side (0 front, 1 back, 2 double), receiveShadow, facetSize (voxel hulls)
};

// Mirrors gfx::LightUniforms
struct PointLight { vec4 position; vec4 color; };               // position.w = distance, color.w = decay
struct SpotLight { vec4 position; vec4 direction; vec4 color; }; // position.w = distance, direction.w = decay,
                                                                 // color.w unused; cone in spotCone
FRAG_UBO(2) LightBlock {
  vec4 hemiSkyColor;      // rgb = color * intensity
  vec4 hemiGroundColor;   // rgb = groundColor * intensity
  vec4 hemiDirection;     // xyz toward the sky
  vec4 dirColor;          // rgb = color * intensity
  vec4 dirDirection;      // xyz toward the light
  mat4 shadowMatrix;      // world -> shadow uv (top-left origin) + depth
  vec4 shadowParams;      // bias, radius, mapSize, enabled
  vec4 counts;            // numPoint, numSpot, hasEnvMap, envMapMaxLod
  PointLight pointLights[MAX_POINT_LIGHTS];
  SpotLight spotLights[MAX_SPOT_LIGHTS];
  vec4 spotCone[MAX_SPOT_LIGHTS]; // coneCos, penumbraCos
};

FRAG_TEX(0) sampler2D map;
FRAG_TEX(1) sampler2D emissiveMap;
FRAG_TEX(2) samplerCube envMap;
FRAG_TEX(3) sampler2D dfgLUT;
FRAG_TEX(4) sampler2DShadow shadowMap;

struct IncidentLight { vec3 color; vec3 direction; bool visible; };
struct ReflectedLight { vec3 directDiffuse; vec3 directSpecular; vec3 indirectDiffuse; vec3 indirectSpecular; };
struct PhysicalMaterial {
  vec3 diffuseColor; vec3 diffuseContribution; vec3 specularColor; vec3 specularColorBlended;
  float roughness; float metalness; float specularF90; vec2 dfg; vec3 multiScatteringCompensation;
  float clearcoat; float clearcoatRoughness; vec3 clearcoatF0; float clearcoatF90;
};

vec3 clearcoatSpecularDirect = vec3(0.0);
vec3 clearcoatSpecularIndirect = vec3(0.0);

// --- bsdfs ---
vec3 F_Schlick(const in vec3 f0, const in float f90, const in float dotVH) {
  float fresnel = exp2((-5.55473 * dotVH - 6.98316) * dotVH);
  return f0 * (1.0 - fresnel) + (f90 * fresnel);
}
vec3 BRDF_Lambert(const in vec3 diffuseColor) { return RECIPROCAL_PI * diffuseColor; }

float V_GGX_SmithCorrelated(const in float alpha, const in float dotNL, const in float dotNV) {
  float a2 = pow2(alpha);
  float gv = dotNL * sqrt(a2 + (1.0 - a2) * pow2(dotNV));
  float gl = dotNV * sqrt(a2 + (1.0 - a2) * pow2(dotNL));
  return 0.5 / max(gv + gl, EPSILON);
}
float D_GGX(const in float alpha, const in float dotNH) {
  float a2 = pow2(alpha);
  float denom = pow2(dotNH) * (a2 - 1.0) + 1.0;
  return RECIPROCAL_PI * a2 / pow2(denom);
}
vec3 BRDF_GGX_Clearcoat(const in vec3 lightDir, const in vec3 viewDir, const in vec3 normal, const in PhysicalMaterial material) {
  vec3 f0 = material.clearcoatF0;
  float f90 = material.clearcoatF90;
  float roughness = max(material.clearcoatRoughness, 0.045);
  float alpha = pow2(roughness);
  vec3 halfDir = normalize(lightDir + viewDir);
  float dotNL = saturate(dot(normal, lightDir));
  float dotNV = saturate(dot(normal, viewDir));
  float dotNH = saturate(dot(normal, halfDir));
  float dotVH = saturate(dot(viewDir, halfDir));
  vec3 F = F_Schlick(f0, f90, dotVH);
  return F * (V_GGX_SmithCorrelated(alpha, dotNL, dotNV) * D_GGX(alpha, dotNH));
}
vec3 BRDF_GGX(const in vec3 lightDir, const in vec3 viewDir, const in vec3 normal, const in PhysicalMaterial material) {
  vec3 f0 = material.specularColorBlended;
  float f90 = material.specularF90;
  float roughness = max(material.roughness, 0.045);
  float alpha = pow2(roughness);
  vec3 halfDir = normalize(lightDir + viewDir);
  float dotNL = saturate(dot(normal, lightDir));
  float dotNV = saturate(dot(normal, viewDir));
  float dotNH = saturate(dot(normal, halfDir));
  float dotVH = saturate(dot(viewDir, halfDir));
  vec3 F = F_Schlick(f0, f90, dotVH);
  return F * (V_GGX_SmithCorrelated(alpha, dotNL, dotNV) * D_GGX(alpha, dotNH));
}
vec3 EnvironmentBRDF(const in vec3 normal, const in vec3 viewDir, const in vec3 specularColor, const in float specularF90, const in float roughness) {
  float dotNV = saturate(dot(normal, viewDir));
  vec2 fab = textureLod(dfgLUT, vec2(roughness, dotNV), 0.0).rg;
  return specularColor * fab.x + specularF90 * fab.y;
}
void computeMultiscattering(const in vec2 fab, const in vec3 specularColor, const in float specularF90, inout vec3 singleScatter, inout vec3 multiScatter) {
  vec3 Fr = specularColor;
  vec3 FssEss = Fr * fab.x + specularF90 * fab.y;
  float Ess = fab.x + fab.y;
  float Ems = 1.0 - Ess;
  vec3 Favg = Fr + (1.0 - Fr) * 0.047619;
  vec3 Fms = FssEss * Favg / (1.0 - Ems * Favg);
  singleScatter += FssEss;
  multiScatter += Fms * Ems;
}

// --- lights_pars_begin ---
float getDistanceAttenuation(const in float lightDistance, const in float cutoffDistance, const in float decayExponent) {
  float distanceFalloff = 1.0 / max(pow(lightDistance, decayExponent), 0.01);
  if (cutoffDistance > 0.0) distanceFalloff *= pow2(saturate(1.0 - pow4(lightDistance / cutoffDistance)));
  return distanceFalloff;
}
vec3 getHemisphereLightIrradiance(const in vec3 normal) {
  float dotNL = dot(normal, hemiDirection.xyz);
  float hemiDiffuseWeight = 0.5 * dotNL + 0.5;
  return mix(hemiGroundColor.rgb, hemiSkyColor.rgb, hemiDiffuseWeight);
}
vec3 getHemisphereLightRadiance(const in vec3 radianceVec, const in float roughness) {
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
vec3 getIndirectLightRadiance(const in vec3 lookupVec, const in vec3 lookupNormal, const in float roughness) {
  vec3 radianceVec = normalize(mix(lookupVec, lookupNormal, pow4(roughness)));
  return getHemisphereLightRadiance(radianceVec, roughness);
}

// --- envmap_physical_pars (PMREM cube with Filament LOD mapping) ---
float roughnessToMip(const in float roughness) {
  float r = clamp(roughness, 0.0, 1.0);
  return counts.w * r * (2.0 - r);
}
vec3 getIBLIrradiance(const in vec3 normal) {
  if (counts.z < 0.5) return vec3(0.0);
  return PI * textureLod(envMap, normal, counts.w).rgb * flags.x;
}
vec3 getIBLRadiance(const in vec3 viewDir, const in vec3 normal, const in float roughness) {
  if (counts.z < 0.5) return vec3(0.0);
  vec3 reflectVec = reflect(-viewDir, normal);
  reflectVec = normalize(mix(reflectVec, normal, pow4(roughness)));
  return textureLod(envMap, reflectVec, roughnessToMip(roughness)).rgb * flags.x;
}

// --- shadowmap_pars_fragment (PCF: 5 Vogel-disk hardware-compare taps) ---
float interleavedGradientNoise(vec2 position) {
  return fract(52.9829189 * fract(dot(position, vec2(0.06711056, 0.00583715))));
}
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
    vec2 radius = vec2(shadowParams.y / shadowParams.z);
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

// --- lights_physical_pars_fragment: RE_Direct / RE_Indirect* ---
void RE_Direct(const in IncidentLight directLight, const in vec3 geometryNormal, const in vec3 geometryViewDir,
               const in vec3 geometryClearcoatNormal, const in PhysicalMaterial material, inout ReflectedLight reflectedLight) {
  float dotNL = saturate(dot(geometryNormal, directLight.direction));
  vec3 irradiance = dotNL * directLight.color;
  float dotNLcc = saturate(dot(geometryClearcoatNormal, directLight.direction));
  vec3 ccIrradiance = dotNLcc * directLight.color;
  clearcoatSpecularDirect += ccIrradiance * BRDF_GGX_Clearcoat(directLight.direction, geometryViewDir, geometryClearcoatNormal, material);
  vec3 specularBRDF = BRDF_GGX(directLight.direction, geometryViewDir, geometryNormal, material);
  reflectedLight.directSpecular += irradiance * specularBRDF * material.multiScatteringCompensation;
  vec3 halfDir = normalize(directLight.direction + geometryViewDir);
  float dotVH = saturate(dot(geometryViewDir, halfDir));
  vec3 F = F_Schlick(material.specularColor, material.specularF90, dotVH);
  reflectedLight.directDiffuse += irradiance * BRDF_Lambert(material.diffuseContribution) * (1.0 - F);
}
void RE_IndirectDiffuse(const in vec3 irradiance, const in PhysicalMaterial material, inout ReflectedLight reflectedLight) {
  vec3 singleScattering = vec3(0.0);
  vec3 multiScattering = vec3(0.0);
  computeMultiscattering(material.dfg, material.specularColor, material.specularF90, singleScattering, multiScattering);
  reflectedLight.indirectDiffuse += irradiance * BRDF_Lambert(material.diffuseContribution) * (1.0 - singleScattering - multiScattering);
}
void RE_IndirectSpecular(const in vec3 radiance, const in vec3 clearcoatRadiance, const in vec3 geometryViewDir,
                         const in vec3 geometryClearcoatNormal, const in PhysicalMaterial material, inout ReflectedLight reflectedLight) {
  clearcoatSpecularIndirect += clearcoatRadiance * EnvironmentBRDF(geometryClearcoatNormal, geometryViewDir, material.clearcoatF0, material.clearcoatF90, material.clearcoatRoughness);
  vec3 singleScatteringDielectric = vec3(0.0), multiScatteringDielectric = vec3(0.0);
  vec3 singleScatteringMetallic = vec3(0.0), multiScatteringMetallic = vec3(0.0);
  computeMultiscattering(material.dfg, material.specularColor, material.specularF90, singleScatteringDielectric, multiScatteringDielectric);
  computeMultiscattering(material.dfg, material.diffuseColor, material.specularF90, singleScatteringMetallic, multiScatteringMetallic);
  vec3 singleScattering = mix(singleScatteringDielectric, singleScatteringMetallic, material.metalness);
  vec3 multiScattering = mix(multiScatteringDielectric, multiScatteringMetallic, material.metalness);
  reflectedLight.indirectSpecular += radiance * (singleScattering + multiScattering);
}

// Task 12 deck lookup (StandardMaterial::deckTiles; flags.y = 2): vUv is the deck position in tiles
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
  ReflectedLight reflectedLight = ReflectedLight(vec3(0.0), vec3(0.0), vec3(0.0), vec3(0.0));
  vec3 totalEmissiveRadiance = emissive.rgb;
  if (flags.y > 1.5) diffuseColor.rgb *= deckColor();
  else if (flags.y > 0.5) diffuseColor *= texture(map, vUv);  // map_fragment (sRGB textures decode in hardware)
  // Voxel hull (StandardMaterial::facetSize): vNormal is smooth, vColor = paint * face shade, a = shade.
  // Flat faces while a voxel covers 8+ pixels; under 3 the steps blend to the smooth hull, as an
  // average of the faces would look, instead of aliasing into moire.
  float facet = 1.0;
  vec3 facetNormal = vec3(0.0);
  vec4 vertexColor = vColor;
  if (flags2.z > 0.0) {
    vec3 dx = dFdx(vWorldPosition), dy = dFdy(vWorldPosition);
    facetNormal = normalize(cross(dx, dy));
    facetNormal *= dot(facetNormal, vNormal) < 0.0 ? -1.0 : 1.0;
    facet = smoothstep(3.0, 8.0, flags2.z / max(min(length(dx), length(dy)), 1e-6));
    vec3 n = normalize(vNormal);
    float smoothShade = mix(0.88, n.y > 0.0 ? 1.0 : 0.65, n.y * n.y);  // hullGeometry's face shades
    vertexColor.rgb = mix(vColor.rgb / max(vColor.a, 0.01) * smoothShade, vColor.rgb, facet);
    vertexColor.a = 1.0;
  }
  diffuseColor *= vertexColor;                             // color_fragment (vertex and/or instance color)
  float roughnessFactor = pbr.x;
  float metalnessFactor = pbr.y;

  // normal_fragment_begin
  float faceDirection = gl_FrontFacing ? 1.0 : -1.0;
  vec3 normal = normalize(vNormal);
  if (flags2.z > 0.0) normal = normalize(mix(normal, facetNormal, facet));
  if (flags2.x > 1.5) normal *= faceDirection;   // DoubleSide
  else if (flags2.x > 0.5) normal = -normal;      // BackSide (FLIP_SIDED)
  vec3 nonPerturbedNormal = normal;
  vec3 clearcoatNormal = nonPerturbedNormal;
  if (flags.z > 0.5) totalEmissiveRadiance *= texture(emissiveMap, vUv).rgb;

  // lights_physical_fragment
  PhysicalMaterial material;
  material.diffuseColor = diffuseColor.rgb;
  material.diffuseContribution = diffuseColor.rgb * (1.0 - metalnessFactor);
  material.metalness = metalnessFactor;
  vec3 dxy = max(abs(dFdx(nonPerturbedNormal)), abs(dFdy(nonPerturbedNormal)));
  float geometryRoughness = max(max(dxy.x, dxy.y), dxy.z);
  material.roughness = max(roughnessFactor, 0.045);
  material.roughness += geometryRoughness;
  material.roughness = min(material.roughness, 1.0);
  material.specularColor = vec3(0.04);   // ior 1.5, specularIntensity 1
  material.specularColorBlended = mix(material.specularColor, diffuseColor.rgb, metalnessFactor);
  material.specularF90 = 1.0;
  material.clearcoat = saturate(pbr.z);
  material.clearcoatRoughness = max(pbr.w, 0.045);
  material.clearcoatRoughness += geometryRoughness;
  material.clearcoatRoughness = min(material.clearcoatRoughness, 1.0);
  material.clearcoatF0 = vec3(0.04);
  material.clearcoatF90 = 1.0;

  // lights_fragment_begin
  vec3 geometryNormal = normal;
  vec3 geometryViewDir = normalize(cameraPosition - vWorldPosition);
  vec3 geometryClearcoatNormal = clearcoatNormal;
  float dotNVms = saturate(dot(geometryNormal, geometryViewDir));
  material.dfg = textureLod(dfgLUT, vec2(material.roughness, dotNVms), 0.0).rg;
  float EssMs = material.dfg.x + material.dfg.y;
  material.multiScatteringCompensation = 1.0 + material.specularColorBlended * (1.0 / EssMs - 1.0);

  IncidentLight directLight;
  for (int i = 0; i < int(counts.x); i++) {
    vec3 lVector = pointLights[i].position.xyz - vWorldPosition;
    directLight.direction = normalize(lVector);
    directLight.color = pointLights[i].color.rgb * getDistanceAttenuation(length(lVector), pointLights[i].position.w, pointLights[i].color.w);
    RE_Direct(directLight, geometryNormal, geometryViewDir, geometryClearcoatNormal, material, reflectedLight);
  }
  for (int i = 0; i < int(counts.y); i++) {
    vec3 lVector = spotLights[i].position.xyz - vWorldPosition;
    directLight.direction = normalize(lVector);
    float angleCos = dot(directLight.direction, spotLights[i].direction.xyz);
    float spotAttenuation = smoothstep(spotCone[i].x, spotCone[i].y, angleCos);
    if (spotAttenuation > 0.0) {
      directLight.color = spotLights[i].color.rgb * spotAttenuation *
        getDistanceAttenuation(length(lVector), spotLights[i].position.w, spotLights[i].direction.w);
      RE_Direct(directLight, geometryNormal, geometryViewDir, geometryClearcoatNormal, material, reflectedLight);
    }
  }
  if (dot(dirColor.rgb, dirColor.rgb) > 0.0) {
    directLight.color = dirColor.rgb;
    directLight.direction = dirDirection.xyz;
    if (shadowParams.w > 0.5 && flags2.y > 0.5) directLight.color *= getShadow(shadowMatrix * vec4(vWorldPosition, 1.0));
    RE_Direct(directLight, geometryNormal, geometryViewDir, geometryClearcoatNormal, material, reflectedLight);
  }
  vec3 irradiance = getHemisphereLightIrradiance(geometryNormal);
  vec3 radiance = getIndirectLightRadiance(reflect(-geometryViewDir, geometryNormal), geometryNormal, material.roughness);
  vec3 clearcoatRadiance = getIndirectLightRadiance(reflect(-geometryViewDir, geometryClearcoatNormal), geometryClearcoatNormal, material.clearcoatRoughness);

  // lights_fragment_maps
  irradiance += getIBLIrradiance(geometryNormal);
  radiance += getIBLRadiance(geometryViewDir, geometryNormal, material.roughness);
  clearcoatRadiance += getIBLRadiance(geometryViewDir, geometryClearcoatNormal, material.clearcoatRoughness);

  // lights_fragment_end
  RE_IndirectDiffuse(irradiance, material, reflectedLight);
  RE_IndirectSpecular(radiance, clearcoatRadiance, geometryViewDir, geometryClearcoatNormal, material, reflectedLight);

  vec3 totalDiffuse = reflectedLight.directDiffuse + reflectedLight.indirectDiffuse;
  vec3 totalSpecular = reflectedLight.directSpecular + reflectedLight.indirectSpecular;
  vec3 outgoingLight = totalDiffuse + totalSpecular + totalEmissiveRadiance;
  float dotNVcc = saturate(dot(geometryClearcoatNormal, geometryViewDir));
  vec3 Fcc = F_Schlick(material.clearcoatF0, material.clearcoatF90, dotNVcc);
  outgoingLight = outgoingLight * (1.0 - material.clearcoat * Fcc) + (clearcoatSpecularDirect + clearcoatSpecularIndirect) * material.clearcoat;

  // opaque_fragment
  outColor = vec4(outgoingLight, flags.w > 0.5 ? diffuseColor.a : 1.0);
}
