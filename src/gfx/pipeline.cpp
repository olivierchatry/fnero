#include "gfx/pipeline.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

#include "gfx/device.h"

namespace fnero::gfx {

namespace {

struct Reflection {
  uint32_t uniformBuffers = 0, samplers = 0;
  uint32_t roStorageTextures = 0, rwStorageTextures = 0, roStorageBuffers = 0, rwStorageBuffers = 0;
  uint32_t threads[3] = {1, 1, 1};
};

// Reads resource usage off the entry point signature that SPIRV-Cross generated (main0).
Reflection reflect(const char* msl) {
  Reflection r;
  std::string_view src(msl);
  size_t begin = src.find(" main0(");
  if (begin == std::string_view::npos) {  // a SPIRV-Cross format change would otherwise bind nothing
    SDL_LogError(SDL_LOG_CATEGORY_GPU, "shader reflection: no main0 entry point in the MSL; resources unbound");
    return r;
  }
  std::string_view sig = src.substr(begin, src.find('\n', begin) - begin);
  size_t segStart = 0;
  for (size_t at = sig.find("[["); at != std::string_view::npos; at = sig.find("[[", at + 2)) {
    std::string_view seg = sig.substr(segStart, at - segStart);
    std::string_view attr = sig.substr(at + 2);
    segStart = sig.find("]]", at) + 2;
    uint32_t index = 0;
    auto parse = [&](std::string_view prefix) {
      if (attr.substr(0, prefix.size()) != prefix) return false;
      index = uint32_t(std::atoi(std::string(attr.substr(prefix.size(), 4)).c_str()));
      return true;
    };
    if (parse("buffer(")) {
      if (seg.find("constant ") != std::string_view::npos) r.uniformBuffers = std::max(r.uniformBuffers, index + 1);
      else if (seg.find("const device") != std::string_view::npos) r.roStorageBuffers++;
      else if (seg.find("device ") != std::string_view::npos) r.rwStorageBuffers++;
    } else if (parse("texture(")) {
      if (seg.find("access::read>") != std::string_view::npos) r.roStorageTextures++;
      else if (seg.find("access::") != std::string_view::npos) r.rwStorageTextures++;
    } else if (parse("sampler(")) {
      r.samplers = std::max(r.samplers, index + 1);
    }
  }
  if (size_t wg = src.find("gl_WorkGroupSize [[maybe_unused]] = uint3("); wg != std::string_view::npos)
    std::sscanf(msl + wg + std::strlen("gl_WorkGroupSize [[maybe_unused]] = uint3("), "%uu, %uu, %uu", &r.threads[0],
                &r.threads[1], &r.threads[2]);
  return r;
}

SDL_GPUShader* makeShader(Device& dev, SDL_GPUShaderStage stage, ShaderSource src) {
  const Reflection r = reflect(src.msl);
  SDL_GPUShaderCreateInfo info{};
  info.stage = stage;
  info.num_samplers = r.samplers;
  info.num_storage_textures = r.roStorageTextures + r.rwStorageTextures;
  info.num_storage_buffers = r.roStorageBuffers + r.rwStorageBuffers;
  info.num_uniform_buffers = r.uniformBuffers;
#ifdef __EMSCRIPTEN__
  if (dev.wgsl) {
    info.format = SDL_GPU_SHADERFORMAT_WGSL;
    info.code = reinterpret_cast<const Uint8*>(src.wgsl);
    info.code_size = std::strlen(src.wgsl);
    info.entrypoint = "main";
  } else
#endif
  if (dev.msl) {
    info.format = SDL_GPU_SHADERFORMAT_MSL;
    info.code = reinterpret_cast<const Uint8*>(src.msl);
    info.code_size = std::strlen(src.msl);
    info.entrypoint = "main0";
  } else {
    info.format = SDL_GPU_SHADERFORMAT_SPIRV;
    info.code = src.spv;
    info.code_size = src.spvSize;
    info.entrypoint = "main";
  }
  SDL_GPUShader* shader = SDL_CreateGPUShader(dev.gpu, &info);
  if (!shader) SDL_Log("gfx: shader create failed: %s", SDL_GetError());
  return shader;
}

void addAttributes(std::vector<SDL_GPUVertexAttribute>& out, uint32_t slot,
                   std::initializer_list<std::pair<SDL_GPUVertexElementFormat, uint32_t>> elems, uint32_t& location) {
  uint32_t offset = 0;
  for (auto [format, size] : elems) {
    out.push_back({location++, slot, format, offset});
    offset += size;
  }
}

}  // namespace

PipelineDesc& PipelineDesc::target(const RenderTarget& rt) {
  colorFormat = rt.desc().color;
  depthFormat = rt.desc().depth ? kDepthFormat : SDL_GPU_TEXTUREFORMAT_INVALID;
  samples = rt.desc().samples;
  return *this;
}

Pipeline::Pipeline(Device& dev, const PipelineDesc& d) {
  SDL_GPUShader* vs = makeShader(dev, SDL_GPU_SHADERSTAGE_VERTEX, d.vert);
  SDL_GPUShader* fs = makeShader(dev, SDL_GPU_SHADERSTAGE_FRAGMENT, d.frag);

  // Vertex layouts: slot 0 = Mesh vertices (pos, normal, color, uv), slot 1 = instance matrices,
  // slot 2 = instance colors.
  std::vector<SDL_GPUVertexBufferDescription> buffers;
  std::vector<SDL_GPUVertexAttribute> attrs;
  uint32_t location = 0;
  if (d.vertexInput != VertexInput::none) {
    buffers.push_back({0, 48, SDL_GPU_VERTEXINPUTRATE_VERTEX, 0});
    addAttributes(attrs, 0,
                  {{SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, 12},
                   {SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, 12},
                   {SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, 16},
                   {SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, 8}},
                  location);
  }
  if (d.vertexInput == VertexInput::instanced) {
    buffers.push_back({1, 64, SDL_GPU_VERTEXINPUTRATE_INSTANCE, 0});
    buffers.push_back({2, 12, SDL_GPU_VERTEXINPUTRATE_INSTANCE, 0});
    addAttributes(attrs, 1,
                  {{SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, 16},
                   {SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, 16},
                   {SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, 16},
                   {SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, 16}},
                  location);
    addAttributes(attrs, 2, {{SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, 12}}, location);
  }

  SDL_GPUColorTargetDescription color{};
  color.format = d.colorFormat;
  SDL_GPUColorTargetBlendState& b = color.blend_state;
  if (d.blending != Blending::none) {
    b.enable_blend = true;
    b.color_blend_op = b.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
    const SDL_GPUBlendFactor src = d.premultipliedAlpha ? SDL_GPU_BLENDFACTOR_ONE : SDL_GPU_BLENDFACTOR_SRC_ALPHA;
    if (d.blending == Blending::normal) {
      b.src_color_blendfactor = src;
      b.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
      b.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
      b.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    } else {
      b.src_color_blendfactor = src;
      b.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
      b.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
      b.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
    }
  }

  SDL_GPUGraphicsPipelineCreateInfo info{};
  info.vertex_shader = vs;
  info.fragment_shader = fs;
  info.vertex_input_state.vertex_buffer_descriptions = buffers.data();
  info.vertex_input_state.num_vertex_buffers = uint32_t(buffers.size());
  info.vertex_input_state.vertex_attributes = attrs.data();
  info.vertex_input_state.num_vertex_attributes = uint32_t(attrs.size());
  info.primitive_type = d.primitive;
  info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
  info.rasterizer_state.cull_mode = d.side == Side::front  ? SDL_GPU_CULLMODE_BACK
                                    : d.side == Side::back ? SDL_GPU_CULLMODE_FRONT
                                                           : SDL_GPU_CULLMODE_NONE;
  info.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
  if (d.polygonOffsetFactor != 0 || d.polygonOffsetUnits != 0) {
    info.rasterizer_state.enable_depth_bias = true;
    info.rasterizer_state.depth_bias_constant_factor = d.polygonOffsetUnits;
    info.rasterizer_state.depth_bias_slope_factor = d.polygonOffsetFactor;
  }
  info.multisample_state.sample_count = d.samples;
  if (d.depthFormat != SDL_GPU_TEXTUREFORMAT_INVALID) {
    info.depth_stencil_state.enable_depth_test = d.depthTest;
    info.depth_stencil_state.enable_depth_write = d.depthWrite;
    info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
    info.target_info.has_depth_stencil_target = true;
    info.target_info.depth_stencil_format = d.depthFormat;
  }
  if (d.colorFormat != SDL_GPU_TEXTUREFORMAT_INVALID) {
    info.target_info.color_target_descriptions = &color;
    info.target_info.num_color_targets = 1;
  }
  if (vs && fs) handle_ = {dev.gpu, SDL_CreateGPUGraphicsPipeline(dev.gpu, &info)};
  if (!handle_) SDL_Log("gfx: pipeline create failed: %s", SDL_GetError());
  if (vs) SDL_ReleaseGPUShader(dev.gpu, vs);
  if (fs) SDL_ReleaseGPUShader(dev.gpu, fs);
}

ComputePipeline::ComputePipeline(Device& dev, ShaderSource src) {
  const Reflection r = reflect(src.msl);
  SDL_GPUComputePipelineCreateInfo info{};
#ifdef __EMSCRIPTEN__
  if (dev.wgsl) {
    info.format = SDL_GPU_SHADERFORMAT_WGSL;
    info.code = reinterpret_cast<const Uint8*>(src.wgsl);
    info.code_size = std::strlen(src.wgsl);
    info.entrypoint = "main";
  } else
#endif
  if (dev.msl) {
    info.format = SDL_GPU_SHADERFORMAT_MSL;
    info.code = reinterpret_cast<const Uint8*>(src.msl);
    info.code_size = std::strlen(src.msl);
    info.entrypoint = "main0";
  } else {
    info.format = SDL_GPU_SHADERFORMAT_SPIRV;
    info.code = src.spv;
    info.code_size = src.spvSize;
    info.entrypoint = "main";
  }
  info.num_samplers = r.samplers;
  info.num_readonly_storage_textures = r.roStorageTextures;
  info.num_readonly_storage_buffers = r.roStorageBuffers;
  info.num_readwrite_storage_textures = r.rwStorageTextures;
  info.num_readwrite_storage_buffers = r.rwStorageBuffers;
  info.num_uniform_buffers = r.uniformBuffers;
  info.threadcount_x = threadsX = r.threads[0];
  info.threadcount_y = threadsY = r.threads[1];
  info.threadcount_z = threadsZ = r.threads[2];
  handle_ = {dev.gpu, SDL_CreateGPUComputePipeline(dev.gpu, &info)};
  if (!handle_) SDL_Log("gfx: compute pipeline create failed: %s", SDL_GetError());
}

}  // namespace fnero::gfx
