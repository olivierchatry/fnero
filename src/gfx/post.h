#pragma once
// gfx::Bloom (three's UnrealBloomPass) and gfx::OutputPass (three's OutputPass) for the HDR chain.
//
// Contract:
// - Bloom(dev, width, height, strength, radius, threshold) = new UnrealBloomPass(resolution, strength,
//   radius, threshold). It keeps 5 mips starting at half resolution (Math.round), uses kernel sizes
//   6/10/14/18/22, bloomFactors 1.0..0.2 and white tints. render(readBuffer) adds the bloom into
//   readBuffer.color in place (needsSwap = false): bright pass -> separable blurs -> composite at half
//   resolution -> CopyShader added ONE, ONE onto the scene. strength/radius/threshold are public, as in three. Call setSize() with the
//   full drawing-buffer size when the scene target resizes.
// - OutputPass(dev, targetFormat): NeutralToneMapping (renderer.toneMapping of the TS) with
//   toneMappingExposure, then the sRGB OETF. render(pass, hdr) draws a fullscreen triangle into an
//   open Pass whose colour format is targetFormat (swapchain is UNORM, so the shader encodes sRGB).
#include <array>
#include <glm/glm.hpp>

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
  std::array<glm::vec3, nMips> bloomTintColors{glm::vec3(1), glm::vec3(1), glm::vec3(1), glm::vec3(1), glm::vec3(1)};

 private:
  Device* dev_ = nullptr;
  RenderTarget renderTargetBright;
  std::array<RenderTarget, nMips> renderTargetsHorizontal, renderTargetsVertical;
  Pipeline highPass_, blur_, composite_, blend_;
  SDL_GPUTextureFormat compositeFormat_ = kHdrFormat;
};

class OutputPass {
 public:
  OutputPass() = default;
  OutputPass(Device& dev, SDL_GPUTextureFormat targetFormat);
  void render(Pass& pass, const Texture& hdr);

  float toneMappingExposure = 1;
  bool toneMapping = true;  // false: NoToneMapping (sRGB encode only)
  // Premultiplied HDR in, straight alpha out, for targets ImGui composites with SRC_ALPHA (the menu
  // turntable; gemini final review, finding 10). A browser composites the TS canvas premultiplied.
  bool unpremultiply = false;

 private:
  Device* dev_ = nullptr;
  Pipeline pipeline_;
};

}  // namespace fnero::gfx
