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
struct PoolBlock {
  glm::vec4 uColor;  // rgb, a = uIntensity
};
}  // namespace

gfx::Geometry createBeamGeometry() { return gfx::cylinderGeometry(0.12f, 1, 1, 24, 1, true).translate(0, -0.5f, 0); }

const gfx::Pipeline& LightBeamRenderer::pipeline(bool pool, const gfx::RenderTarget& target) {
  const auto key = std::make_pair(pool, int(target.desc().color) * 64 + int(target.desc().samples));
  if (auto it = pipelines_.find(key); it != pipelines_.end()) return it->second;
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
  return pipelines_[key] = gfx::Pipeline(*dev_, d.target(target));
}

void LightBeamRenderer::drawBeams(gfx::Pass& pass, const gfx::RenderTarget& target, const gfx::InstancedMesh& mesh,
                                  const BeamMaterial& m, const glm::mat4& model) {
  if (mesh.count == 0) return;
  pass.bind(pipeline(false, target));
  pass.fragmentUniforms(1, BeamBlock{{m.uIntensity, m.uTime, 0, 0}});
  pass.draw(mesh, model);
}

void LightBeamRenderer::drawPools(gfx::Pass& pass, const gfx::RenderTarget& target, const gfx::InstancedMesh& mesh,
                                  const PoolMaterial& m, const glm::mat4& model) {
  if (mesh.count == 0) return;
  pass.bind(pipeline(true, target));
  pass.fragmentUniforms(1, PoolBlock{glm::vec4(m.uColor, m.uIntensity)});
  pass.draw(mesh, model);
}

}  // namespace fnero
