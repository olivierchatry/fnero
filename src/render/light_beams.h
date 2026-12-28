#pragma once
// Port of src/render/lightBeams.ts: additive volumetric light cones and road light pools.
//
// Contract:
// - createBeamGeometry() = the unit cone (apex at the origin, radius 1 at y = -1), orient/scale per
//   instance. createBeamMaterial() / createPoolMaterial() return the ShaderMaterial uniforms.
// - LightBeamRenderer owns the two ShaderMaterial pipelines (additive, depthWrite false; beams double
//   sided, pools polygonOffset -2/-2) and draws InstancedMeshes with them inside an open gfx::Pass whose
//   camera is set. Pipelines are created on first use per target format.
#include <glm/glm.hpp>
#include <map>
#include <utility>

#include "gfx/mesh.h"
#include "gfx/pass.h"
#include "gfx/pipeline.h"

namespace fnero {

gfx::Geometry createBeamGeometry();

struct BeamMaterial {  // uniforms { uIntensity, uTime }
  float uIntensity = 1;
  float uTime = 0;
};
struct PoolMaterial {  // uniforms { uIntensity, uColor }
  float uIntensity = 1;
  glm::vec3 uColor{1.0f};
};

inline BeamMaterial createBeamMaterial() { return {}; }
inline PoolMaterial createPoolMaterial() { return {}; }

class LightBeamRenderer {
 public:
  LightBeamRenderer() = default;
  explicit LightBeamRenderer(gfx::Device& dev) : dev_(&dev) {}
  void drawBeams(gfx::Pass& pass, const gfx::RenderTarget& target, const gfx::InstancedMesh& mesh,
                 const BeamMaterial& material, const glm::mat4& model = glm::mat4(1.0f));
  void drawPools(gfx::Pass& pass, const gfx::RenderTarget& target, const gfx::InstancedMesh& mesh,
                 const PoolMaterial& material, const glm::mat4& model = glm::mat4(1.0f));

 private:
  const gfx::Pipeline& pipeline(bool pool, const gfx::RenderTarget& target);
  gfx::Device* dev_ = nullptr;
  std::map<std::pair<bool, int>, gfx::Pipeline> pipelines_;
};

}  // namespace fnero
