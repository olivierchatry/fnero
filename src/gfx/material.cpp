#include "gfx/material.h"

#include <algorithm>
#include <cmath>

#include "gfx/device.h"
#include "gfx/dfg_lut.h"
#include "gfx/environment.h"
#include "shaders/basic_frag.h"
#include "shaders/depth_frag.h"
#include "shaders/instanced_vert.h"
#include "shaders/pbr_frag.h"
#include "shaders/pbr_vert.h"

namespace fnero::gfx {

namespace {

constexpr int kMaxPointLights = 4, kMaxSpotLights = 5;

// shaders/pbr.frag MaterialBlock / LightBlock, basic.frag MaterialBlock
struct StandardMaterialUniforms {
  glm::vec4 diffuse, emissive, pbr, flags, facet;
};
struct BasicMaterialUniforms {
  glm::vec4 diffuse, flags;
};
struct LightUniforms {
  glm::vec4 hemiSkyColor, hemiGroundColor, hemiDirection, dirColor, dirDirection;
  glm::mat4 shadowMatrix;
  glm::vec4 shadowParams, counts;
  struct {
    glm::vec4 position, color;
  } pointLights[kMaxPointLights];
  struct {
    glm::vec4 position, direction, color;
  } spotLights[kMaxSpotLights];
};

}  // namespace

ShadowMap::ShadowMap(Device& dev, const DirectionalLightShadow& s)
    : shadow(s), target(dev, {s.mapSize, s.mapSize, SDL_GPU_TEXTUREFORMAT_INVALID, true}) {
  camera.makeOrthographic(s.left, s.right, s.top, s.bottom, s.cameraNear, s.cameraFar);
}

void ShadowMap::update(const DirectionalLight& light) {
  // LightShadow.updateMatrices: camera at the light, looking at its target.
  camera.makeOrthographic(shadow.left, shadow.right, shadow.top, shadow.bottom, shadow.cameraNear, shadow.cameraFar);
  camera.position = light.position;
  camera.lookAt(light.target);
  camera.updateMatrixWorld();
  // NDC -> texture space with a top-left origin; zero-to-one depth passes through.
  const glm::mat4 bias(0.5f, 0.0f, 0.0f, 0.0f,  //
                       0.0f, -0.5f, 0.0f, 0.0f,  //
                       0.0f, 0.0f, 1.0f, 0.0f,   //
                       0.5f, 0.5f, 0.0f, 1.0f);
  matrix = bias * camera.projectionMatrix * camera.matrixWorldInverse;
}

MeshRenderer::MeshRenderer(Device& dev) : dev_(&dev) {
  const uint8_t whitePx[4] = {255, 255, 255, 255};
  white = Texture::rgba8(dev, 1, 1, whitePx, false);
  blackCube = Texture(dev, {1, 1, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, 1, true});
  const uint8_t blackPx[4] = {0, 0, 0, 255};
  for (uint32_t face = 0; face < 6; face++) blackCube.upload(blackPx, 0, face);
  dfgLut = Texture(dev, {kDfgLutSize, kDfgLutSize, SDL_GPU_TEXTUREFORMAT_R16G16_FLOAT});
  dfgLut.upload(kDfgLut);
  depthOne = Texture(dev, {1, 1, kDepthFormat, 1, false,
                           SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET});
  Pass clear(dev, nullptr, 1, 1, SDL_GPU_LOADOP_DONT_CARE, {}, 0, 0, depthOne.get());
}

const Pipeline& MeshRenderer::pipeline(Kind kind, bool instanced, bool transparent, bool depthWrite,
                                       const RenderTarget& target) {
  const RenderTargetDesc& t = target.desc();
  const uint64_t key = uint64_t(kind) | uint64_t(instanced) << 2 | uint64_t(transparent) << 3 |
                       uint64_t(depthWrite) << 4 | uint64_t(t.depth) << 5 | uint64_t(t.color) << 6;
  auto it = pipelines_.find(key);
  if (it != pipelines_.end()) return it->second;
  PipelineDesc d;
  d.vert = instanced ? FNERO_SHADER(instanced_vert) : FNERO_SHADER(pbr_vert);
  d.frag = kind == Kind::standard ? FNERO_SHADER(pbr_frag) : kind == Kind::basic ? FNERO_SHADER(basic_frag)
                                                                                  : FNERO_SHADER(depth_frag);
  d.vertexInput = instanced ? VertexInput::instanced : VertexInput::mesh;
  d.blending = transparent ? Blending::normal : Blending::none;
  d.depthWrite = depthWrite;
  if (kind == Kind::depth) d.side = Side::back;  // as WebGLShadowMap renders PCF casters
  d.target(target);
  return pipelines_.emplace(key, Pipeline(*dev_, d)).first->second;
}

void MeshRenderer::setLights(Pass& pass, const Lights& lights, const EnvironmentMap* environment,
                             const ShadowMap* shadow) {
  LightUniforms u{};
  if (lights.hemisphere) {
    const HemisphereLight& h = *lights.hemisphere;
    u.hemiSkyColor = glm::vec4(h.color * h.intensity, 0);
    u.hemiGroundColor = glm::vec4(h.groundColor * h.intensity, 0);
    u.hemiDirection = glm::vec4(glm::normalize(h.position), 0);
  }
  if (lights.directional) {
    const DirectionalLight& l = *lights.directional;
    u.dirColor = glm::vec4(l.color * l.intensity, 0);
    u.dirDirection = glm::vec4(glm::normalize(l.position - l.target), 0);
  }
  if (shadow) {
    u.shadowMatrix = shadow->matrix;
    u.shadowParams = {shadow->shadow.bias, 1.0f / float(shadow->shadow.mapSize), 1.0f, 0};
  }
  const int numPoint = std::min<int>(kMaxPointLights, int(lights.points.size()));
  for (int i = 0; i < numPoint; i++) {
    const PointLight& p = lights.points[i];
    u.pointLights[i].position = glm::vec4(p.position, 0);
    u.pointLights[i].color = glm::vec4(p.color * p.intensity, 0);
  }
  const int numSpot = std::min<int>(kMaxSpotLights, int(lights.spots.size()));
  for (int i = 0; i < numSpot; i++) {
    const SpotLight& s = lights.spots[i];
    u.spotLights[i].position = glm::vec4(s.position, std::cos(s.angle));
    u.spotLights[i].direction = glm::vec4(glm::normalize(s.position - s.target), std::cos(s.angle * (1 - s.penumbra)));
    u.spotLights[i].color = glm::vec4(s.color * s.intensity, 0);
  }
  u.counts = {float(numPoint), float(numSpot), environment ? 1.0f : 0.0f, float(EnvironmentMap::kMaxLod)};
  pass.fragmentUniforms(2, u);
  envTexture_ = environment ? &environment->texture : nullptr;
  shadowTexture_ = shadow ? &shadow->target.depth : nullptr;
}

void MeshRenderer::bind(Pass& pass, const RenderTarget& target, bool instanced, const StandardMaterial& m,
                        bool receiveShadow) {
  pass.bind(pipeline(Kind::standard, instanced, m.transparent, true, target));
  StandardMaterialUniforms u;
  u.diffuse = glm::vec4(m.color, m.opacity);
  u.emissive = glm::vec4(m.emissive * m.emissiveIntensity, 0);
  u.pbr = {m.roughness, m.metalness, m.clearcoat, m.clearcoatRoughness};
  u.flags = {receiveShadow ? 1.0f : 0.0f, m.deckTiles ? 2.0f : m.map ? 1.0f : 0.0f, m.emissiveMap ? 1.0f : 0.0f,
             m.transparent ? 1.0f : 0.0f};
  u.facet = {m.facetSize, 0, 0, 0};
  pass.fragmentUniforms(1, u);
  SDL_GPUSampler* mapSampler = m.mapSampler ? m.mapSampler : dev_->sampler(Filter::linear, Wrap::clamp, true);
  SDL_GPUSampler* linear = dev_->sampler(Filter::linear, Wrap::clamp, true);
  pass.fragmentTextures({{m.map ? m.map : &white, mapSampler},
                         {m.deckTiles ? m.deckTiles : m.emissiveMap ? m.emissiveMap : &white, mapSampler},
                         {envTexture_ ? envTexture_ : &blackCube, linear},
                         {&dfgLut, dev_->sampler(Filter::linear, Wrap::clamp)},
                         {shadowTexture_ ? shadowTexture_ : &depthOne, dev_->shadowSampler()}});
}

void MeshRenderer::bind(Pass& pass, const RenderTarget& target, bool instanced, const BasicMaterial& m, bool) {
  pass.bind(pipeline(Kind::basic, instanced, m.transparent, m.depthWrite, target));
  BasicMaterialUniforms u;
  u.diffuse = glm::vec4(m.color, m.opacity);
  u.flags = {m.transparent ? 1.0f : 0.0f, 0, 0, 0};
  pass.fragmentUniforms(1, u);
}

}  // namespace fnero::gfx
