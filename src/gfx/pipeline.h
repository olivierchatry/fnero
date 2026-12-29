#pragma once
// gfx::Pipeline / gfx::ComputePipeline — a three.js ShaderMaterial's fixed-function state + shaders.
//
// Contract:
// - Shaders are the embedded headers generated from shaders/<name>.<stage>:
//     #include "shaders/beam_frag.h"   ->   FNERO_SHADER(beam_frag)
//   Resource counts (samplers, uniform blocks, storage resources, compute workgroup size) are read
//   from the generated MSL, so shaders only follow the slot rules documented in shaders/common.glsl.
// - PipelineDesc has the fields of a ShaderMaterial: blending (+ premultipliedAlpha),
//   depthTest, depthWrite, side, polygonOffset{Factor,Units}. Default depth compare is LessEqual,
//   front faces are counter-clockwise, like three.
//   Blending follows WebGLState.setBlending: normal = SRC_ALPHA, 1-SRC_ALPHA (premultiplied: ONE, ...),
//   additive = SRC_ALPHA, ONE (premultiplied: ONE, ONE). three only blends NormalBlending materials
//   when transparent, so pass Blending::none for opaque ones.
// - vertexInput selects the vertex layout: mesh (gfx::Mesh attributes 0-3), instanced (+ 4-8, see
//   InstancedMesh) or none (fullscreen / procedural, gl_VertexIndex only).
// - target(rt) copies the colour/depth formats of the RenderTarget the pipeline draws into; a pipeline
//   only works with targets of the same formats.
// - fullscreenPipeline(frag) is the state of every Pass::drawFullscreen(): no vertex buffer, depth or culling.
#include <SDL3/SDL.h>

#include <cstddef>

#include "gfx/resources.h"

namespace fnero::gfx {

struct ShaderSource {
  const unsigned char* spv = nullptr;
  size_t spvSize = 0;
  const char* msl = nullptr;
  const char* wgsl = nullptr;  // empty outside the browser build
};
#define FNERO_SHADER(id) (::fnero::gfx::ShaderSource{id##_spv, sizeof(id##_spv), id##_msl, id##_wgsl})

enum class Blending { none, normal, additive };     // THREE.NoBlending / NormalBlending / AdditiveBlending
enum class Side { front, back, double_side };       // THREE.FrontSide / BackSide / DoubleSide
enum class VertexInput { none, mesh, instanced };

struct PipelineDesc {
  ShaderSource vert, frag;
  VertexInput vertexInput = VertexInput::mesh;
  Blending blending = Blending::none;
  bool premultipliedAlpha = false;
  bool depthTest = true, depthWrite = true;
  Side side = Side::front;
  float polygonOffsetFactor = 0, polygonOffsetUnits = 0;
  SDL_GPUTextureFormat colorFormat = kHdrFormat;   // INVALID: no colour target (shadow depth)
  SDL_GPUTextureFormat depthFormat = kDepthFormat; // INVALID: no depth attachment

  PipelineDesc& target(const RenderTarget& rt);
};
PipelineDesc fullscreenPipeline(ShaderSource frag, SDL_GPUTextureFormat color = kHdrFormat,
                                Blending blending = Blending::none);  // premultiplied

class Pipeline {
 public:
  Pipeline() = default;
  Pipeline(Device& dev, const PipelineDesc& desc);
  SDL_GPUGraphicsPipeline* get() const { return handle_.get(); }
  explicit operator bool() const { return bool(handle_); }

 private:
  GpuHandle<SDL_GPUGraphicsPipeline, SDL_ReleaseGPUGraphicsPipeline> handle_;
};

class ComputePipeline {
 public:
  ComputePipeline() = default;
  ComputePipeline(Device& dev, ShaderSource comp);
  SDL_GPUComputePipeline* get() const { return handle_.get(); }
  uint32_t threadsX = 1, threadsY = 1, threadsZ = 1;  // local_size from the shader

 private:
  GpuHandle<SDL_GPUComputePipeline, SDL_ReleaseGPUComputePipeline> handle_;
};

}  // namespace fnero::gfx
