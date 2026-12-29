#include "gfx/material.h"

#include <algorithm>
#include <cmath>
#include <cstring>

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
  glm::vec4 diffuse, emissive, pbr, flags, flags2;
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
  glm::vec4 spotCone[kMaxSpotLights];
};

float sideValue(Side s) { return s == Side::front ? 0.0f : s == Side::back ? 1.0f : 2.0f; }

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
  Pass clear(dev, nullptr, 1, 1, {std::nullopt, 1.0f}, 0, 0, depthOne.get());
}

const Pipeline& MeshRenderer::pipeline(Kind kind, bool instanced, bool transparent, bool depthWrite, Side side,
                                       const RenderTarget& target) {
  const RenderTargetDesc& t = target.desc();
  const uint64_t key = uint64_t(kind) | uint64_t(instanced) << 2 | uint64_t(transparent) << 3 |
                       uint64_t(depthWrite) << 4 | uint64_t(side) << 5 | uint64_t(t.depth) << 7 |
                       uint64_t(t.samples) << 8 | uint64_t(t.color) << 16;
  auto it = pipelines_.find(key);
  if (it != pipelines_.end()) return it->second;
  PipelineDesc d;
  d.vert = instanced ? FNERO_SHADER(instanced_vert) : FNERO_SHADER(pbr_vert);
  d.frag = kind == Kind::standard ? FNERO_SHADER(pbr_frag) : kind == Kind::basic ? FNERO_SHADER(basic_frag)
                                                                                  : FNERO_SHADER(depth_frag);
  d.vertexInput = instanced ? VertexInput::instanced : VertexInput::mesh;
  d.blending = transparent ? Blending::normal : Blending::none;
  d.depthWrite = depthWrite;
  // WebGLShadowMap renders PCF casters with the opposite side (shadowSide[material.side]).
  d.side = kind != Kind::depth ? side : side == Side::front ? Side::back : side == Side::back ? Side::front : side;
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
    u.shadowParams = {shadow->shadow.bias, shadow->shadow.radius, float(shadow->shadow.mapSize), 1.0f};
  }
  const int numPoint = std::min<int>(kMaxPointLights, int(lights.points.size()));
  for (int i = 0; i < numPoint; i++) {
    const PointLight& p = lights.points[i];
    u.pointLights[i].position = glm::vec4(p.position, p.distance);
    u.pointLights[i].color = glm::vec4(p.color * p.intensity, p.decay);
  }
  const int numSpot = std::min<int>(kMaxSpotLights, int(lights.spots.size()));
  for (int i = 0; i < numSpot; i++) {
    const SpotLight& s = lights.spots[i];
    u.spotLights[i].position = glm::vec4(s.position, s.distance);
    u.spotLights[i].direction = glm::vec4(glm::normalize(s.position - s.target), s.decay);
    u.spotLights[i].color = glm::vec4(s.color * s.intensity, 0);
    u.spotCone[i] = {std::cos(s.angle), std::cos(s.angle * (1 - s.penumbra)), 0, 0};
  }
  u.counts = {float(numPoint), float(numSpot), environment ? 1.0f : 0.0f, float(EnvironmentMap::kMaxLod)};
  pass.fragmentUniforms(2, u);
  envTexture_ = environment ? &environment->texture : nullptr;
  shadowTexture_ = shadow ? &shadow->target.depth : nullptr;
}

void MeshRenderer::bindStandard(Pass& pass, const StandardMaterial& m, bool receiveShadow) {
  StandardMaterialUniforms u;
  u.diffuse = glm::vec4(m.color, m.opacity);
  u.emissive = glm::vec4(m.emissive * m.emissiveIntensity, 0);
  u.pbr = {m.roughness, m.metalness, m.clearcoat, m.clearcoatRoughness};
  u.flags = {m.envMapIntensity, m.deckTiles ? 2.0f : m.map ? 1.0f : 0.0f, m.emissiveMap ? 1.0f : 0.0f,
             m.transparent ? 1.0f : 0.0f};
  u.flags2 = {sideValue(m.side), receiveShadow ? 1.0f : 0.0f, m.facetSize, 0};
  pass.fragmentUniforms(1, u);
  SDL_GPUSampler* mapSampler = m.mapSampler ? m.mapSampler : dev_->sampler(Filter::linear, Wrap::clamp, true);
  SDL_GPUSampler* linear = dev_->sampler(Filter::linear, Wrap::clamp, true);
  pass.fragmentTextures({{m.map ? m.map : &white, mapSampler},
                         {m.deckTiles ? m.deckTiles : m.emissiveMap ? m.emissiveMap : &white, mapSampler},
                         {envTexture_ ? envTexture_ : &blackCube, linear},
                         {&dfgLut, dev_->sampler(Filter::linear, Wrap::clamp)},
                         {shadowTexture_ ? shadowTexture_ : &depthOne, dev_->shadowSampler()}});
}

void MeshRenderer::bindBasic(Pass& pass, const BasicMaterial& m) {
  BasicMaterialUniforms u;
  u.diffuse = glm::vec4(m.color, m.opacity);
  u.flags = {m.map ? 1.0f : 0.0f, m.transparent ? 1.0f : 0.0f, 0, 0};
  pass.fragmentUniforms(1, u);
  pass.fragmentTextures(
      {{m.map ? m.map : &white, m.mapSampler ? m.mapSampler : dev_->sampler(Filter::linear, Wrap::clamp, true)}});
}

void MeshRenderer::draw(Pass& pass, const RenderTarget& target, const Mesh& mesh, const glm::mat4& model,
                        const StandardMaterial& m, bool receiveShadow) {
  pass.bind(pipeline(Kind::standard, false, m.transparent, m.depthWrite, m.side, target));
  bindStandard(pass, m, receiveShadow);
  pass.draw(mesh, model, m.vertexColors);
}

void MeshRenderer::draw(Pass& pass, const RenderTarget& target, const InstancedMesh& mesh, const glm::mat4& model,
                        const StandardMaterial& m, bool receiveShadow) {
  pass.bind(pipeline(Kind::standard, true, m.transparent, m.depthWrite, m.side, target));
  bindStandard(pass, m, receiveShadow);
  pass.draw(mesh, model, m.vertexColors);
}

void MeshRenderer::draw(Pass& pass, const RenderTarget& target, const Mesh& mesh, const glm::mat4& model,
                        const BasicMaterial& m) {
  pass.bind(pipeline(Kind::basic, false, m.transparent, m.depthWrite, m.side, target));
  bindBasic(pass, m);
  pass.draw(mesh, model, m.vertexColors);
}

void MeshRenderer::draw(Pass& pass, const RenderTarget& target, const InstancedMesh& mesh, const glm::mat4& model,
                        const BasicMaterial& m) {
  pass.bind(pipeline(Kind::basic, true, m.transparent, m.depthWrite, m.side, target));
  bindBasic(pass, m);
  pass.draw(mesh, model, m.vertexColors);
}

void MeshRenderer::drawDepth(Pass& pass, const RenderTarget& target, const Mesh& mesh, const glm::mat4& model, Side side) {
  pass.bind(pipeline(Kind::depth, false, false, true, side, target));
  pass.draw(mesh, model);
}

void MeshRenderer::drawDepth(Pass& pass, const RenderTarget& target, const InstancedMesh& mesh, const glm::mat4& model,
                             Side side) {
  pass.bind(pipeline(Kind::depth, true, false, true, side, target));
  pass.draw(mesh, model);
}

}  // namespace fnero::gfx
