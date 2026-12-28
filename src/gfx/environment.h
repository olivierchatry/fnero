#pragma once
// gfx::EnvironmentMap — three r188 PMREMGenerator: a prefiltered, mipmapped radiance cube map used as
// scene.environment by StandardMaterial.
//
// Contract:
// - fromShader(frag, uniforms, size, sigma) = pmrem.fromScene(envScene, sigma): `frag` (a fullscreen
//   fragment shader, see shaders/env_sky.frag) is evaluated for every texel of a 256² source cube;
//   it gets the cube face in FRAG_UBO(1) params.x and must call cubeFaceDirection(face, vUv) for the
//   world direction; `uniforms` (size bytes) are pushed to FRAG_UBO(2). sigma > 0 applies three's
//   spherical gaussian pre-blur (radians). The source gets mipmaps, then lods 0..2 are GGX VNDF
//   filtered and lods 3..5 integrated, exactly like three.
// - texture: 256² R16G16B16A16_FLOAT cube with kMaxLod + 1 mips; mip m holds roughness
//   1 - sqrt(1 - m / kMaxLod); sample with roughnessToMip(r) = kMaxLod * r * (2 - r).
// - Records into Device::cmd() (outside any Pass); the result is ready for later passes of the frame.
#include <glm/glm.hpp>

#include "gfx/pipeline.h"
#include "gfx/resources.h"

namespace fnero::gfx {

class EnvironmentMap {
 public:
  static constexpr uint32_t kSize = 256;
  static constexpr uint32_t kMaxLod = 5;  // log2(256) - LOD_MIN(3)

  EnvironmentMap() = default;
  explicit EnvironmentMap(Device& dev);
  void fromShader(ShaderSource frag, const void* uniforms, uint32_t size, float sigma = 0);

  Texture texture;

 private:
  void renderFaces(Texture& target, uint32_t mip, const Pipeline& pipeline, glm::vec4 params,
                   const Texture* source, const void* uniforms = nullptr, uint32_t size = 0);
  Device* dev_ = nullptr;
  Texture source_;
  Pipeline ggx_, integrate_, blur_;
};

}  // namespace fnero::gfx
