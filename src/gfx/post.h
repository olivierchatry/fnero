#pragma once
// gfx::Bloom (three's UnrealBloomPass) and gfx::OutputPass (three's OutputPass) for the HDR chain.
//
// Contract:
// - Bloom keeps 5 mips starting at half resolution, blurred with growing kernels. render(readBuffer) adds the
//   bloom into readBuffer.color in place: bright pass -> separable blurs -> composite at half resolution ->
//   added onto the scene. Call setSize() with the full drawing-buffer size when the scene target resizes.
// - OutputPass(dev, targetFormat): Khronos PBR Neutral tone mapping, then the sRGB
//   OETF. render(pass, hdr) draws a fullscreen triangle into an open Pass whose colour format is
//   targetFormat (swapchain is UNORM, so the shader encodes sRGB).
#include <array>

#include "gfx/pass.h"
#include "gfx/pipeline.h"
#include "gfx/resources.h"

namespace fnero::gfx {

class Bloom {
 public:
  static constexpr int nMips = 5;
  Bloom() = default;
  Bloom(Device& dev, uint32_t width, uint32_t height, float strength = 1, float radius = 0, float threshold = 0);
  void setSize(uint32_t width, uint32_t height);
  void render(RenderTarget& readBuffer);

  float strength = 1, radius = 0, threshold = 0;

 private:
  Device* dev_ = nullptr;
  RenderTarget renderTargetBright;
  std::array<RenderTarget, nMips> renderTargetsHorizontal, renderTargetsVertical;
  Pipeline highPass_, blur_, composite_, blend_;
};

class OutputPass {
 public:
  OutputPass() = default;
  OutputPass(Device& dev, SDL_GPUTextureFormat targetFormat);
  void render(Pass& pass, const Texture& hdr);

 private:
  Device* dev_ = nullptr;
  Pipeline pipeline_;
};

}  // namespace fnero::gfx
