#include "render/light_beams.h"

#include "shaders/beam_frag.h"
#include "shaders/beam_vert.h"
#include "shaders/pool_frag.h"
#include "shaders/pool_vert.h"

namespace fnero {

namespace {
struct BeamBlock {
  glm::vec4 params;  // uIntensity, uTime
};
}  // namespace

gfx::Geometry createBeamGeometry() { return gfx::cylinderGeometry(0.12f, 1, 1, 24, 1, true).translate(0, -0.5f, 0); }

const gfx::Pipeline& LightBeamRenderer::pipeline(bool pool, const gfx::RenderTarget& target) {
  gfx::Pipeline& p = pool ? pool_ : beam_;
  if (p) return p;
  gfx::PipelineDesc d;
  d.vertexInput = gfx::VertexInput::instanced;
  d.blending = gfx::Blending::additive;
  d.depthWrite = false;
  if (pool) {
    d.vert = FNERO_SHADER(pool_vert);
    d.frag = FNERO_SHADER(pool_frag);
    d.polygonOffsetFactor = -2;
    d.polygonOffsetUnits = -2;
  } else {
    d.vert = FNERO_SHADER(beam_vert);
    d.frag = FNERO_SHADER(beam_frag);
    d.side = gfx::Side::double_side;
  }
  return p = gfx::Pipeline(*dev_, d.target(target));
}

void LightBeamRenderer::drawBeams(gfx::Pass& pass, const gfx::RenderTarget& target, const gfx::InstancedMesh& mesh,
                                  const BeamMaterial& m) {
  if (mesh.count == 0) return;
  pass.bind(pipeline(false, target));
  pass.fragmentUniforms(1, BeamBlock{{m.uIntensity, m.uTime, 0, 0}});
  pass.draw(mesh, glm::mat4(1.0f));
}

void LightBeamRenderer::drawPools(gfx::Pass& pass, const gfx::RenderTarget& target, const gfx::InstancedMesh& mesh) {
  if (mesh.count == 0) return;
  pass.bind(pipeline(true, target));
  pass.draw(mesh, glm::mat4(1.0f));
}

}  // namespace fnero
