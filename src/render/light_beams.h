#pragma once
// Additive volumetric light cones and road light pools.
//
// Contract:
// - createBeamGeometry() = the unit cone (apex at the origin, radius 1 at y = -1), orient/scale per
//   instance.
// - LightBeamRenderer owns the two ShaderMaterial pipelines (additive, depthWrite false; beams double
//   sided, pools polygonOffset -2/-2) and draws InstancedMeshes with them inside an open gfx::Pass whose
//   camera is set. Pipelines are created on first use, for that target's formats.
#include "gfx/mesh.h"
#include "gfx/pass.h"
#include "gfx/pipeline.h"

namespace fnero {

gfx::Geometry createBeamGeometry();

struct BeamMaterial {  // uniforms { uIntensity, uTime }
  float uIntensity = 1;
  float uTime = 0;
};

class LightBeamRenderer {
 public:
  LightBeamRenderer() = default;
  explicit LightBeamRenderer(gfx::Device& dev) : dev_(&dev) {}
  void drawBeams(gfx::Pass& pass, const gfx::RenderTarget& target, const gfx::InstancedMesh& mesh,
                 const BeamMaterial& material);
  void drawPools(gfx::Pass& pass, const gfx::RenderTarget& target, const gfx::InstancedMesh& mesh);

 private:
  const gfx::Pipeline& pipeline(bool pool, const gfx::RenderTarget& target);
  gfx::Device* dev_ = nullptr;
  gfx::Pipeline beam_, pool_;
};

}  // namespace fnero
