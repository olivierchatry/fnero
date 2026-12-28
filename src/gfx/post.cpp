#include "gfx/post.h"

#include <cmath>

#include "gfx/device.h"
#include "shaders/bloom_blur_frag.h"
#include "shaders/bloom_composite_frag.h"
#include "shaders/bloom_highpass_frag.h"
#include "shaders/copy_frag.h"
#include "shaders/fullscreen_vert.h"
#include "shaders/tonemap_frag.h"

namespace fnero::gfx {

namespace {

constexpr int kKernelSizeArray[Bloom::nMips] = {6, 10, 14, 18, 22};
constexpr float kBloomFactors[Bloom::nMips] = {1.0f, 0.8f, 0.6f, 0.4f, 0.2f};

PipelineDesc fullscreenPipeline(ShaderSource frag, SDL_GPUTextureFormat format, Blending blending = Blending::none) {
  PipelineDesc d;
  d.vert = FNERO_SHADER(fullscreen_vert);
  d.frag = frag;
  d.vertexInput = VertexInput::none;
  d.depthTest = d.depthWrite = false;
  d.side = Side::double_side;
  d.colorFormat = format;
  d.depthFormat = SDL_GPU_TEXTUREFORMAT_INVALID;
  d.blending = blending;
  d.premultipliedAlpha = true;
  return d;
}

struct BlurUniforms {
  glm::vec4 invSizeDirection;
  glm::vec4 params;  // centerWeight, kernelPairs
  float gaussianOffsets[12];
  float gaussianWeights[12];
};

struct CompositeUniforms {
  glm::vec4 params;  // bloomStrength, bloomRadius, bloomFactors[4]
  glm::vec4 bloomFactors;
  glm::vec4 bloomTintColors[Bloom::nMips];
};

// UnrealBloomPass._getSeparableBlurMaterial(kernelRadius)
BlurUniforms blurUniforms(int kernelRadius) {
  BlurUniforms u{};
  const float sigma = kernelRadius / 3.0f;
  float coefficients[32];
  for (int i = 0; i < kernelRadius; i++)
    coefficients[i] = 0.39894f * std::exp(-0.5f * i * i / (sigma * sigma)) / sigma;
  int pairs = 0;
  for (int i = 1; i < kernelRadius; i += 2) {
    const float wa = coefficients[i];
    const float wb = i + 1 < kernelRadius ? coefficients[i + 1] : 0;
    const float w = wa + wb;
    u.gaussianOffsets[pairs] = (i * wa + (i + 1) * wb) / w;
    u.gaussianWeights[pairs] = w;
    pairs++;
  }
  u.params = {coefficients[0], float(pairs), 0, 0};
  return u;
}

uint32_t jsRound(float v) { return uint32_t(std::floor(v + 0.5f)); }

}  // namespace

Bloom::Bloom(Device& dev, uint32_t width, uint32_t height, float strength_, float radius_, float threshold_)
    : strength(strength_),
      radius(radius_),
      threshold(threshold_),
      dev_(&dev),
      highPass_(dev, fullscreenPipeline(FNERO_SHADER(bloom_highpass_frag), kHdrFormat)),
      blur_(dev, fullscreenPipeline(FNERO_SHADER(bloom_blur_frag), kHdrFormat)),
      composite_(dev, fullscreenPipeline(FNERO_SHADER(bloom_composite_frag), kHdrFormat)) {
  renderTargetBright = RenderTarget(dev, {1, 1});
  for (int i = 0; i < nMips; i++) {
    renderTargetsHorizontal[i] = RenderTarget(dev, {1, 1});
    renderTargetsVertical[i] = RenderTarget(dev, {1, 1});
  }
  setSize(width, height);
}

void Bloom::setSize(uint32_t width, uint32_t height) {
  uint32_t resx = jsRound(width / 2.0f), resy = jsRound(height / 2.0f);
  renderTargetBright.setSize(resx, resy);
  for (int i = 0; i < nMips; i++) {
    renderTargetsHorizontal[i].setSize(resx, resy);
    renderTargetsVertical[i].setSize(resx, resy);
    resx = jsRound(resx / 2.0f);
    resy = jsRound(resy / 2.0f);
  }
}

void Bloom::render(RenderTarget& readBuffer) {
  Device& dev = *dev_;
  SDL_GPUSampler* linear = dev.sampler(Filter::linear, Wrap::clamp);
  const glm::vec4 clearColor(0.0f);
  {
    Pass pass(dev, renderTargetBright, {clearColor});
    pass.bind(highPass_);
    pass.fragmentUniforms(1, glm::vec4(threshold, 0.01f, 0, 0));  // smoothWidth 0.01
    pass.fragmentTextures({{&readBuffer.color, linear}});
    pass.drawFullscreen();
  }
  RenderTarget* input = &renderTargetBright;
  for (int i = 0; i < nMips; i++) {
    BlurUniforms u = blurUniforms(kKernelSizeArray[i]);
    const glm::vec2 invSize(1.0f / renderTargetsHorizontal[i].width(), 1.0f / renderTargetsHorizontal[i].height());
    for (int dir = 0; dir < 2; dir++) {
      RenderTarget& out = dir == 0 ? renderTargetsHorizontal[i] : renderTargetsVertical[i];
      const Texture& src = dir == 0 ? input->color : renderTargetsHorizontal[i].color;
      u.invSizeDirection = {invSize.x, invSize.y, dir == 0 ? 1.0f : 0.0f, dir == 0 ? 0.0f : 1.0f};
      Pass pass(dev, out, {clearColor});
      pass.bind(blur_);
      pass.fragmentUniforms(1, u);
      pass.fragmentTextures({{&src, linear}});
      pass.drawFullscreen();
    }
    input = &renderTargetsVertical[i];
  }
  {
    CompositeUniforms u;
    u.params = {strength, radius, kBloomFactors[4], 0};
    u.bloomFactors = {kBloomFactors[0], kBloomFactors[1], kBloomFactors[2], kBloomFactors[3]};
    for (int i = 0; i < nMips; i++) u.bloomTintColors[i] = glm::vec4(bloomTintColors[i], 0);
    Pass pass(dev, renderTargetsHorizontal[0], {clearColor});
    pass.bind(composite_);
    pass.fragmentUniforms(1, u);
    pass.fragmentTextures({{&renderTargetsVertical[0].color, linear},
                           {&renderTargetsVertical[1].color, linear},
                           {&renderTargetsVertical[2].color, linear},
                           {&renderTargetsVertical[3].color, linear},
                           {&renderTargetsVertical[4].color, linear}});
    pass.drawFullscreen();
  }
  if (!blend_ || compositeFormat_ != readBuffer.desc().color) {
    compositeFormat_ = readBuffer.desc().color;
    blend_ = Pipeline(dev, fullscreenPipeline(FNERO_SHADER(copy_frag), compositeFormat_, Blending::additive));
  }
  Pass pass(dev, readBuffer.color.get(), readBuffer.width(), readBuffer.height());
  pass.bind(blend_);
  pass.fragmentUniforms(1, glm::vec4(1.0f, 0, 0, 0));
  pass.fragmentTextures({{&renderTargetsHorizontal[0].color, linear}});
  pass.drawFullscreen();
}

OutputPass::OutputPass(Device& dev, SDL_GPUTextureFormat targetFormat)
    : dev_(&dev), pipeline_(dev, fullscreenPipeline(FNERO_SHADER(tonemap_frag), targetFormat)) {}

void OutputPass::render(Pass& pass, const Texture& hdr) {
  pass.bind(pipeline_);
  pass.fragmentUniforms(1, glm::vec4(toneMappingExposure, toneMapping ? 1.0f : 0.0f, unpremultiply ? 1.0f : 0.0f, 0));
  pass.fragmentTextures({{&hdr, dev_->sampler(Filter::linear, Wrap::clamp)}});
  pass.drawFullscreen();
}

}  // namespace fnero::gfx
