#pragma once
// gfx::StandardMaterial / BasicMaterial, three.js lights, directional ShadowMap and the MeshRenderer
// that draws meshes with them (three's built-in material path).
//
// Contract:
// - StandardMaterial = the fields the TS sets on MeshStandardMaterial / MeshPhysicalMaterial (all
//   with three's defaults); clearcoat 0 is plain MeshStandardMaterial. Colours are linear (use
//   hexColor()). The shader is a port of three r188's physical lighting (see shaders/pbr.frag).
//   BasicMaterial = MeshBasicMaterial (unlit).
// - Lights follow three's physically-correct conventions (r155+): directional/hemisphere radiance is
//   colour * intensity (no PI factor), point/spot use intensity in candela with inverse-square
//   `decay` = 2 and optional cutoff `distance`. spot cone: coneCos = cos(angle),
//   penumbraCos = cos(angle * (1 - penumbra)). Positions/targets are world space. At most 4 point and
//   5 spot lights; extra ones are ignored. `environment` = scene.environment (PMREM), may be null.
// - ShadowMap = DirectionalLight.shadow with PCFShadowMap: an orthographic depth map rendered from the
//   light toward its target. Per frame: shadow.update(light) then render casters with
//   MeshRenderer::drawDepth in a Pass on shadow.target (clear depth 1); receivers pass
//   receiveShadow = true to draw().
// - MeshRenderer::setLights() pushes the light block for following draws; draw() picks (and caches)
//   the pipeline for the material + target formats of the open pass, so the pass's RenderTarget
//   must be given. Draw order is the caller's: opaque first, then transparent back to front
//   (three's renderOrder / depth sort). No frustum culling.
#include <array>
#include <cstdint>
#include <glm/glm.hpp>
#include <optional>
#include <unordered_map>
#include <vector>

#include "gfx/math.h"
#include "gfx/mesh.h"
#include "gfx/pass.h"
#include "gfx/pipeline.h"
#include "gfx/resources.h"

namespace fnero::gfx {

class EnvironmentMap;

struct StandardMaterial {
  glm::vec3 color{1.0f};
  glm::vec3 emissive{0.0f};
  float emissiveIntensity = 1;
  float roughness = 1, metalness = 0;
  float clearcoat = 0, clearcoatRoughness = 0;  // MeshPhysicalMaterial
  float envMapIntensity = 1;
  bool vertexColors = false;
  bool transparent = false;
  float opacity = 1;
  bool depthWrite = true;
  Side side = Side::front;
  const Texture* map = nullptr;          // sRGB colour texture (multiplies color)
  const Texture* emissiveMap = nullptr;  // sRGB or linear HDR texture (multiplies emissive)
  SDL_GPUSampler* mapSampler = nullptr;  // null: three default (linear mipmapped, clamp to edge)
  // Task 12 (track deck only): per-tile texture for pbr.frag's deckColor(); `map` is then the tile
  // atlas, both sampled with mapSampler, and emissiveMap must be null (they share a slot).
  const Texture* deckTiles = nullptr;
  // Voxel hulls: world size of one voxel (0: off). The mesh then carries a smooth normal and its face
  // shade in colour alpha; pbr.frag shades each face flat while a voxel spans a few pixels, and fades
  // to the smooth normal and shade as voxels shrink, so sub-pixel steps stop shimmering into moire.
  float facetSize = 0;
};

struct BasicMaterial {
  glm::vec3 color{1.0f};
  bool vertexColors = false;
  bool transparent = false;
  float opacity = 1;
  bool depthWrite = true;
  Side side = Side::front;
  const Texture* map = nullptr;
  SDL_GPUSampler* mapSampler = nullptr;
};

struct HemisphereLight {
  glm::vec3 color{1.0f}, groundColor{1.0f};
  float intensity = 1;
  glm::vec3 position{0, 1, 0};  // direction toward the sky colour
};
struct DirectionalLight {
  glm::vec3 color{1.0f};
  float intensity = 1;
  glm::vec3 position{0, 1, 0}, target{0.0f};
};
struct PointLight {
  glm::vec3 color{1.0f};
  float intensity = 1, distance = 0, decay = 2;
  glm::vec3 position{0.0f};
};
struct SpotLight {
  glm::vec3 color{1.0f};
  float intensity = 1, distance = 0, angle = 3.14159265f / 3, penumbra = 0, decay = 2;
  glm::vec3 position{0, 1, 0}, target{0.0f};
};

struct Lights {
  std::optional<HemisphereLight> hemisphere;
  std::optional<DirectionalLight> directional;
  std::vector<PointLight> points;
  std::vector<SpotLight> spots;
};

struct DirectionalLightShadow {
  uint32_t mapSize = 512;
  float cameraNear = 0.5f, cameraFar = 500, left = -5, right = 5, top = 5, bottom = -5;
  float bias = 0, radius = 1;
};

class ShadowMap {
 public:
  ShadowMap() = default;
  ShadowMap(Device& dev, const DirectionalLightShadow& shadow);
  void update(const DirectionalLight& light);  // places the camera, recomputes matrix

  DirectionalLightShadow shadow;
  Camera camera;
  glm::mat4 matrix{1.0f};  // world -> (u, v, depth), uv top-left origin
  RenderTarget target;     // depth only
};

class MeshRenderer {
 public:
  MeshRenderer() = default;
  explicit MeshRenderer(Device& dev);

  void setLights(Pass& pass, const Lights& lights, const EnvironmentMap* environment = nullptr,
                 const ShadowMap* shadow = nullptr);
  void draw(Pass& pass, const RenderTarget& target, const Mesh& mesh, const glm::mat4& model,
            const StandardMaterial& material, bool receiveShadow = false);
  void draw(Pass& pass, const RenderTarget& target, const InstancedMesh& mesh, const glm::mat4& model,
            const StandardMaterial& material, bool receiveShadow = false);
  void draw(Pass& pass, const RenderTarget& target, const Mesh& mesh, const glm::mat4& model,
            const BasicMaterial& material);
  void draw(Pass& pass, const RenderTarget& target, const InstancedMesh& mesh, const glm::mat4& model,
            const BasicMaterial& material);
  // Shadow casters (pass on ShadowMap::target, camera = shadow.camera). side = the material's side.
  void drawDepth(Pass& pass, const RenderTarget& target, const Mesh& mesh, const glm::mat4& model, Side side = Side::front);
  void drawDepth(Pass& pass, const RenderTarget& target, const InstancedMesh& mesh, const glm::mat4& model,
                 Side side = Side::front);

  // 1x1 fallbacks (also handy for ShaderMaterial ports with optional textures).
  Texture white, blackCube, dfgLut, depthOne;

 private:
  enum class Kind : uint8_t { standard, basic, depth };
  const Pipeline& pipeline(Kind kind, bool instanced, bool transparent, bool depthWrite, Side side,
                           const RenderTarget& target);
  void bindStandard(Pass& pass, const StandardMaterial& m, bool receiveShadow);
  void bindBasic(Pass& pass, const BasicMaterial& m);

  Device* dev_ = nullptr;
  std::unordered_map<uint64_t, Pipeline> pipelines_;
  const Texture* envTexture_ = nullptr;
  const Texture* shadowTexture_ = nullptr;
};

}  // namespace fnero::gfx
