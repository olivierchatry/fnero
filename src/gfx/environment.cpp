#include "gfx/environment.h"

#include <algorithm>
#include <cmath>

#include "gfx/device.h"
#include "gfx/pass.h"
#include "shaders/pmrem_ggx_frag.h"
#include "shaders/pmrem_integrate_frag.h"

namespace fnero::gfx {

namespace {

constexpr int kGgxSamples = 256;
constexpr uint32_t kIntegrationSize = 16;
constexpr uint32_t kIntegrationLevels = 3;

// PMREMGenerator.lodToRoughness
float lodToRoughness(float lod, float maxLod) { return maxLod > 0 ? 1 - std::sqrt(1 - lod / maxLod) : 0; }

}  // namespace

EnvironmentMap::EnvironmentMap(Device& dev)
    : dev_(&dev),
      ggx_(dev, fullscreenPipeline(FNERO_SHADER(pmrem_ggx_frag))),
      integrate_(dev, fullscreenPipeline(FNERO_SHADER(pmrem_integrate_frag))) {
  const SDL_GPUTextureUsageFlags usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
  texture = Texture(dev, {kSize, kSize, kHdrFormat, kMaxLod + 1, true, usage});
  uint32_t levels = 1;
  while ((kSize >> levels) > 0) levels++;
  source_ = Texture(dev, {kSize, kSize, kHdrFormat, levels, true, usage});
}

void EnvironmentMap::renderFaces(Texture& target, uint32_t mip, const Pipeline& pipeline, glm::vec4 params,
                                 const Texture* source, const void* uniforms, uint32_t size) {
  const uint32_t s = std::max(1u, kSize >> mip);
  for (uint32_t face = 0; face < 6; face++) {
    Pass pass(*dev_, target.get(), s, s, SDL_GPU_LOADOP_DONT_CARE, {}, mip, face);
    pass.bind(pipeline);
    params.x = float(face);
    pass.fragmentUniforms(1, params);
    if (uniforms) pass.fragmentUniforms(2, uniforms, size);
    if (source) pass.fragmentTextures({{source, dev_->sampler(Filter::linear, Wrap::clamp, true)}});
    pass.drawFullscreen();
  }
}

void EnvironmentMap::fromShader(ShaderSource frag, const void* uniforms, uint32_t size) {
  Pipeline scene(*dev_, fullscreenPipeline(frag));
  renderFaces(source_, 0, scene, {}, nullptr, uniforms, size);
  source_.generateMipmaps();
  const float maxLod = float(kMaxLod);
  for (uint32_t lod = 0; lod <= kMaxLod; lod++) {
    const float roughness = lodToRoughness(float(lod), maxLod);
    if (lod > kMaxLod - kIntegrationLevels) {
      const float sourceLod = std::log2(float(kSize) / kIntegrationSize);
      renderFaces(texture, lod, integrate_, {0, roughness, sourceLod, float(kIntegrationSize)}, &source_);
    } else {
      const float lodBias =
          roughness > 0 ? std::log2(float(kSize)) +
                              0.5f * std::log2(6.0f / (kGgxSamples * std::pow(roughness, 4.0f))) + 0.5f
                        : 0.0f;
      renderFaces(texture, lod, ggx_, {0, roughness, lodBias, 0}, &source_);
    }
  }
}

}  // namespace fnero::gfx
