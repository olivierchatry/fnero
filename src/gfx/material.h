#pragma once
// gfx::StandardMaterial / BasicMaterial, three.js lights, directional ShadowMap and the MeshRenderer
// that draws meshes with them (three's built-in material path).
//
// Contract:
// - StandardMaterial = three's MeshStandardMaterial, or MeshPhysicalMaterial with a clearcoat. Colours are linear (use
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
//   (three's renderOrder / depth sort). Meshes with sectors skip those out of view.
#include <cstdint>
#include <glm/glm.hpp>
#include <numbers>
#include <optional>
#include <type_traits>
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
  bool vertexColors = false;
  bool transparent = false;
  float opacity = 1;
  const Texture* map = nullptr;          // sRGB colour texture (multiplies color)
  const Texture* emissiveMap = nullptr;  // sRGB or linear HDR texture (multiplies emissive)
  SDL_GPUSampler* mapSampler = nullptr;  // null: three default (linear mipmapped, clamp to edge)
  // Per-tile texture for pbr.frag's deckColor(); `map` is then the tile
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
  float intensity = 1;
  glm::vec3 position{0.0f};
};
struct SpotLight {
  glm::vec3 color{1.0f};
  float intensity = 1, angle = std::numbers::pi_v<float> / 3, penumbra = 0;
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
  float bias = 0;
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
  // mesh: a Mesh or an InstancedMesh; material: a StandardMaterial or a BasicMaterial.
  template <class M, class Material>
  void draw(Pass& pass, const RenderTarget& target, const M& mesh, const glm::mat4& model, const Material& material,
            bool receiveShadow = false) {
    if (empty(mesh)) return;
    bind(pass, target, std::is_same_v<M, InstancedMesh>, material, receiveShadow);
    drawMesh(pass, mesh, model, material.vertexColors);
  }
  // Shadow casters (pass on ShadowMap::target, camera = shadow.camera).
  template <class M>
  void drawDepth(Pass& pass, const RenderTarget& target, const M& mesh, const glm::mat4& model) {
    if (empty(mesh)) return;
    pass.bind(pipeline(Kind::depth, std::is_same_v<M, InstancedMesh>, false, true, target));
    drawMesh(pass, mesh, model, false);
  }

  // 1x1 fallbacks (also handy for ShaderMaterial ports with optional textures).
  Texture white, blackCube, dfgLut, depthOne;

 private:
  static bool empty(const Mesh& mesh) { return mesh.vertexCount == 0; }
  static bool empty(const InstancedMesh& mesh) { return mesh.count == 0; }
  static void drawMesh(Pass& pass, const Mesh& mesh, const glm::mat4& model, bool vertexColors) {
    pass.drawVisible(mesh, model, vertexColors);
  }
  static void drawMesh(Pass& pass, const InstancedMesh& mesh, const glm::mat4& model, bool vertexColors) {
    pass.draw(mesh, model, vertexColors);
  }
  enum class Kind : uint8_t { standard, basic, depth };
  const Pipeline& pipeline(Kind kind, bool instanced, bool transparent, bool depthWrite, const RenderTarget& target);
  void bind(Pass& pass, const RenderTarget& target, bool instanced, const StandardMaterial& m, bool receiveShadow);
  void bind(Pass& pass, const RenderTarget& target, bool instanced, const BasicMaterial& m, bool);

  Device* dev_ = nullptr;
  std::unordered_map<uint64_t, Pipeline> pipelines_;
  const Texture* envTexture_ = nullptr;
  const Texture* shadowTexture_ = nullptr;
};

}  // namespace fnero::gfx
