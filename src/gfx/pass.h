#pragma once
// gfx::Pass / gfx::ComputePass — scoped SDL_GPU render / compute passes on Device::cmd().
//
// Contract:
// - Pass(dev, target, clear) renders into a RenderTarget (colour + depth if present; MSAA targets
//   resolve into target.color at the end). Clear{} = load existing contents; set clear.color /
//   clear.depth to clear (three's renderer.clear()). The other constructor targets any texture
//   subresource (swapchain, a cube face mip, a bloom mip) without depth unless one is given.
// - The pass ends in the destructor or at end(). No uploads may be recorded while it is open.
// - Typical ShaderMaterial port:
//     Pass pass(dev, hdr, {});
//     pass.bind(beamPipeline);
//     pass.setCamera(camera);                         // CameraBlock -> vertex + fragment slot 0
//     pass.fragmentUniforms(1, BeamUniforms{...});    // the material's `uniforms`
//     pass.fragmentTextures({{tex, dev.sampler(Filter::linear, Wrap::clamp)}});
//     pass.draw(instancedMesh, modelMatrix);         // ModelBlock -> vertex slot 1, then draw
//   Fullscreen (three's ShaderPass / FullScreenQuad): bind + uniforms/textures + drawFullscreen().
// - Uniform structs must follow std140 (use vec4 / mat4 members; vec3 only when followed by a float).
//   Pushed uniform data stays bound for later draws in the same command buffer.
// - ComputePass(dev, {rw textures}) binds read-write storage textures (mip 0) for the whole pass;
//   dispatch() takes workgroup counts (use groupsFor() to cover a size with the shader's local_size).
#include <SDL3/SDL.h>

#include <glm/glm.hpp>
#include <initializer_list>
#include <optional>

#include "gfx/math.h"
#include "gfx/mesh.h"
#include "gfx/pipeline.h"
#include "gfx/resources.h"

namespace fnero::gfx {

// shaders/common.glsl CameraBlock
struct CameraUniforms {
  glm::mat4 viewMatrix, projectionMatrix;
  glm::vec3 cameraPosition;
  float cameraNear;
  glm::mat4 projectionMatrixInverse, cameraMatrixWorld;
  glm::vec4 viewport;  // width, height, 1/width, 1/height of the pass
};
static_assert(sizeof(CameraUniforms) == 288);

// shaders/common.glsl ModelBlock
struct ModelUniforms {
  glm::mat4 modelMatrix, normalMatrix;
  glm::vec4 modelFlags;  // x = vertexColors
};

struct Clear {
  std::optional<glm::vec4> color;
  std::optional<float> depth;
};

struct TextureBinding {
  const Texture* texture;
  SDL_GPUSampler* sampler;
};

class Pass {
 public:
  Pass(Device& dev, RenderTarget& target, const Clear& clear = {});
  Pass(Device& dev, SDL_GPUTexture* color, uint32_t width, uint32_t height, const Clear& clear = {},
       uint32_t mipLevel = 0, uint32_t layer = 0, SDL_GPUTexture* depth = nullptr);
  ~Pass() { end(); }
  Pass(const Pass&) = delete;
  Pass& operator=(const Pass&) = delete;
  void end();

  void bind(const Pipeline& pipeline);
  void vertexUniforms(uint32_t slot, const void* data, uint32_t size);
  void fragmentUniforms(uint32_t slot, const void* data, uint32_t size);
  template <class T>
  void vertexUniforms(uint32_t slot, const T& block) { vertexUniforms(slot, &block, sizeof(T)); }
  template <class T>
  void fragmentUniforms(uint32_t slot, const T& block) { fragmentUniforms(slot, &block, sizeof(T)); }
  void vertexTextures(std::initializer_list<TextureBinding> textures);
  void fragmentTextures(std::initializer_list<TextureBinding> textures);
  void fragmentTextures(const TextureBinding* textures, uint32_t count);

  void setCamera(const Camera& camera);
  void draw(const Mesh& mesh, const glm::mat4& modelMatrix, bool vertexColors = false);
  void draw(const InstancedMesh& mesh, const glm::mat4& modelMatrix, bool vertexColors = false);
  void drawFullscreen();

  SDL_GPURenderPass* raw = nullptr;
  uint32_t width, height;

 private:
  void pushModel(const glm::mat4& modelMatrix, bool vertexColors);
  void begin(SDL_GPUColorTargetInfo* color, SDL_GPUDepthStencilTargetInfo* depth);
  Device& dev_;
};

class ComputePass {
 public:
  ComputePass(Device& dev, std::initializer_list<const Texture*> readWriteTextures);
  ~ComputePass() { end(); }
  ComputePass(const ComputePass&) = delete;
  ComputePass& operator=(const ComputePass&) = delete;
  void end();

  void bind(const ComputePipeline& pipeline);
  template <class T>
  void uniforms(uint32_t slot, const T& block) { uniforms(slot, &block, sizeof(T)); }
  void uniforms(uint32_t slot, const void* data, uint32_t size);
  void textures(std::initializer_list<TextureBinding> sampled);
  void dispatch(uint32_t groupsX, uint32_t groupsY = 1, uint32_t groupsZ = 1);
  static uint32_t groupsFor(uint32_t size, uint32_t localSize) { return (size + localSize - 1) / localSize; }

  SDL_GPUComputePass* raw = nullptr;

 private:
  Device& dev_;
};

}  // namespace fnero::gfx
