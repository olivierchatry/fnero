#include "gfx/pass.h"

#include <vector>

#include "gfx/device.h"

namespace fnero::gfx {

Pass::Pass(Device& dev, RenderTarget& target, const Clear& clear)
    : width(target.width()), height(target.height()), dev_(dev) {
  SDL_GPUColorTargetInfo color{};
  const bool hasColor = target.desc().color != SDL_GPU_TEXTUREFORMAT_INVALID;
  if (hasColor) {
    const bool multisample = target.desc().samples != SDL_GPU_SAMPLECOUNT_1;
    color.texture = multisample ? target.msaa.get() : target.color.get();
    if (multisample) color.resolve_texture = target.color.get();
    color.load_op = clear.color ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD;
    color.store_op = multisample ? SDL_GPU_STOREOP_RESOLVE_AND_STORE : SDL_GPU_STOREOP_STORE;
    if (clear.color) color.clear_color = {clear.color->r, clear.color->g, clear.color->b, clear.color->a};
  }
  SDL_GPUDepthStencilTargetInfo depth{};
  if (target.desc().depth) {
    depth.texture = target.depth.get();
    depth.load_op = clear.depth ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD;
    depth.store_op = SDL_GPU_STOREOP_STORE;
    depth.clear_depth = clear.depth.value_or(1.0f);
    depth.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
    depth.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
  }
  begin(hasColor ? &color : nullptr, target.desc().depth ? &depth : nullptr);
}

Pass::Pass(Device& dev, SDL_GPUTexture* colorTex, uint32_t w, uint32_t h, const Clear& clear, uint32_t mipLevel,
           uint32_t layer, SDL_GPUTexture* depthTex)
    : width(w), height(h), dev_(dev) {
  SDL_GPUColorTargetInfo color{};
  color.texture = colorTex;
  color.mip_level = mipLevel;
  color.layer_or_depth_plane = layer;
  color.load_op = clear.color ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD;
  color.store_op = SDL_GPU_STOREOP_STORE;
  if (clear.color) color.clear_color = {clear.color->r, clear.color->g, clear.color->b, clear.color->a};
  SDL_GPUDepthStencilTargetInfo depth{};
  depth.texture = depthTex;
  depth.load_op = clear.depth ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD;
  depth.store_op = SDL_GPU_STOREOP_STORE;
  depth.clear_depth = clear.depth.value_or(1.0f);
  depth.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
  depth.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
  begin(colorTex ? &color : nullptr, depthTex ? &depth : nullptr);
}

void Pass::begin(SDL_GPUColorTargetInfo* color, SDL_GPUDepthStencilTargetInfo* depth) {
  raw = SDL_BeginGPURenderPass(dev_.cmd(), color, color ? 1 : 0, depth);
  if (!raw) SDL_Log("gfx: render pass begin failed: %s", SDL_GetError());
}

void Pass::end() {
  if (raw) SDL_EndGPURenderPass(raw);
  raw = nullptr;
}

void Pass::bind(const Pipeline& pipeline) { SDL_BindGPUGraphicsPipeline(raw, pipeline.get()); }

void Pass::vertexUniforms(uint32_t slot, const void* data, uint32_t size) {
  SDL_PushGPUVertexUniformData(dev_.cmd(), slot, data, size);
}

void Pass::fragmentUniforms(uint32_t slot, const void* data, uint32_t size) {
  SDL_PushGPUFragmentUniformData(dev_.cmd(), slot, data, size);
}

static std::vector<SDL_GPUTextureSamplerBinding> toSdl(const TextureBinding* textures, uint32_t count) {
  std::vector<SDL_GPUTextureSamplerBinding> out(count);
  for (uint32_t i = 0; i < count; i++) out[i] = {textures[i].texture->get(), textures[i].sampler};
  return out;
}

void Pass::vertexTextures(std::initializer_list<TextureBinding> textures) {
  auto b = toSdl(textures.begin(), uint32_t(textures.size()));
  SDL_BindGPUVertexSamplers(raw, 0, b.data(), uint32_t(b.size()));
}

void Pass::fragmentTextures(std::initializer_list<TextureBinding> textures) {
  fragmentTextures(textures.begin(), uint32_t(textures.size()));
}

void Pass::fragmentTextures(const TextureBinding* textures, uint32_t count) {
  auto b = toSdl(textures, count);
  SDL_BindGPUFragmentSamplers(raw, 0, b.data(), count);
}

void Pass::setCamera(const Camera& camera) {
  CameraUniforms u;
  u.viewMatrix = camera.matrixWorldInverse;
  u.projectionMatrix = camera.projectionMatrix;
  u.cameraPosition = glm::vec3(camera.matrixWorld[3]);
  u.cameraNear = camera.near;
  u.projectionMatrixInverse = camera.projectionMatrixInverse;
  u.cameraMatrixWorld = camera.matrixWorld;
  u.viewport = {float(width), float(height), 1.0f / float(width), 1.0f / float(height)};
  vertexUniforms(0, u);
  fragmentUniforms(0, u);
}

void Pass::pushModel(const glm::mat4& modelMatrix, bool vertexColors) {
  ModelUniforms u;
  u.modelMatrix = modelMatrix;
  u.normalMatrix = glm::mat4(glm::transpose(glm::inverse(glm::mat3(modelMatrix))));
  u.modelFlags = {vertexColors ? 1.0f : 0.0f, 0, 0, 0};
  vertexUniforms(1, u);
}

void Pass::draw(const Mesh& mesh, const glm::mat4& modelMatrix, bool vertexColors) {
  if (mesh.vertexCount == 0) return;
  pushModel(modelMatrix, vertexColors);
  SDL_GPUBufferBinding vb{mesh.vertices.get(), 0};
  SDL_BindGPUVertexBuffers(raw, 0, &vb, 1);
  if (mesh.indexCount) {
    SDL_GPUBufferBinding ib{mesh.indices.get(), 0};
    SDL_BindGPUIndexBuffer(raw, &ib, SDL_GPU_INDEXELEMENTSIZE_32BIT);
    SDL_DrawGPUIndexedPrimitives(raw, mesh.indexCount, 1, 0, 0, 0);
  } else {
    SDL_DrawGPUPrimitives(raw, mesh.vertexCount, 1, 0, 0);
  }
}

void Pass::draw(const InstancedMesh& im, const glm::mat4& modelMatrix, bool vertexColors) {
  if (im.count == 0 || im.mesh.vertexCount == 0) return;
  pushModel(modelMatrix, vertexColors);
  SDL_GPUBufferBinding vb[3] = {{im.mesh.vertices.get(), 0}, {im.instanceMatrix.get(), 0}, {im.instanceColor.get(), 0}};
  SDL_BindGPUVertexBuffers(raw, 0, vb, 3);
  if (im.mesh.indexCount) {
    SDL_GPUBufferBinding ib{im.mesh.indices.get(), 0};
    SDL_BindGPUIndexBuffer(raw, &ib, SDL_GPU_INDEXELEMENTSIZE_32BIT);
    SDL_DrawGPUIndexedPrimitives(raw, im.mesh.indexCount, im.count, 0, 0, 0);
  } else {
    SDL_DrawGPUPrimitives(raw, im.mesh.vertexCount, im.count, 0, 0);
  }
}

void Pass::drawFullscreen() { SDL_DrawGPUPrimitives(raw, 3, 1, 0, 0); }

ComputePass::ComputePass(Device& dev, std::initializer_list<const Texture*> rw) : dev_(dev) {
  std::vector<SDL_GPUStorageTextureReadWriteBinding> b;
  for (const Texture* t : rw) b.push_back({t->get(), 0, 0, false});
  raw = SDL_BeginGPUComputePass(dev.cmd(), b.data(), uint32_t(b.size()), nullptr, 0);
  if (!raw) SDL_Log("gfx: compute pass begin failed: %s", SDL_GetError());
}

void ComputePass::end() {
  if (raw) SDL_EndGPUComputePass(raw);
  raw = nullptr;
}

void ComputePass::bind(const ComputePipeline& pipeline) { SDL_BindGPUComputePipeline(raw, pipeline.get()); }

void ComputePass::uniforms(uint32_t slot, const void* data, uint32_t size) {
  SDL_PushGPUComputeUniformData(dev_.cmd(), slot, data, size);
}

void ComputePass::textures(std::initializer_list<TextureBinding> sampled) {
  auto b = toSdl(sampled.begin(), uint32_t(sampled.size()));
  SDL_BindGPUComputeSamplers(raw, 0, b.data(), uint32_t(b.size()));
}

void ComputePass::dispatch(uint32_t x, uint32_t y, uint32_t z) { SDL_DispatchGPUCompute(raw, x, y, z); }

}  // namespace fnero::gfx
