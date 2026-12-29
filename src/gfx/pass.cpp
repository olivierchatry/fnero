#include "gfx/pass.h"

#include <array>

#include "gfx/device.h"

namespace fnero::gfx {

Pass::Pass(Device& dev, RenderTarget& target, SDL_GPULoadOp load, const glm::vec4& clear)
    : Pass(dev, target.color.get(), target.width(), target.height(), load, clear, 0, 0, target.depth.get()) {}

Pass::Pass(Device& dev, SDL_GPUTexture* colorTex, uint32_t w, uint32_t h, SDL_GPULoadOp load, const glm::vec4& clear,
           uint32_t mipLevel, uint32_t layer, SDL_GPUTexture* depthTex)
    : width(w), height(h), dev_(dev) {
  SDL_GPUColorTargetInfo color{};
  color.texture = colorTex;
  color.mip_level = mipLevel;
  color.layer_or_depth_plane = layer;
  color.load_op = load;
  color.store_op = SDL_GPU_STOREOP_STORE;
  color.clear_color = {clear.r, clear.g, clear.b, clear.a};
  SDL_GPUDepthStencilTargetInfo depth{};
  depth.texture = depthTex;
  depth.load_op = SDL_GPU_LOADOP_CLEAR;
  depth.store_op = SDL_GPU_STOREOP_STORE;
  depth.clear_depth = 1;
  depth.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
  depth.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
  raw = SDL_BeginGPURenderPass(dev.cmd(), &color, colorTex ? 1 : 0, depthTex ? &depth : nullptr);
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

static_assert(sizeof(TextureBinding) == sizeof(SDL_GPUTextureSamplerBinding), "arrays of it go to SDL as they are");

void Pass::fragmentTextures(std::initializer_list<TextureBinding> textures) {
  SDL_BindGPUFragmentSamplers(raw, 0, textures.begin(), uint32_t(textures.size()));
}

void Pass::setCamera(const Camera& camera) {
  CameraUniforms u{};
  u.viewMatrix = camera.matrixWorldInverse;
  u.projectionMatrix = camera.projectionMatrix;
  u.cameraPosition = glm::vec3(camera.matrixWorld[3]);
  viewProjection_ = camera.projectionMatrix * camera.matrixWorldInverse;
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

void Pass::bindMesh(const Mesh& mesh) {
  SDL_GPUBufferBinding vb{mesh.vertices.get(), 0};
  SDL_BindGPUVertexBuffers(raw, 0, &vb, 1);
  if (!mesh.indexCount) return;
  SDL_GPUBufferBinding ib{mesh.indices.get(), 0};
  SDL_BindGPUIndexBuffer(raw, &ib, SDL_GPU_INDEXELEMENTSIZE_32BIT);
}

void Pass::draw(const Mesh& mesh, const glm::mat4& modelMatrix, bool vertexColors) {
  if (mesh.vertexCount == 0) return;
  pushModel(modelMatrix, vertexColors);
  bindMesh(mesh);
  if (mesh.indexCount) SDL_DrawGPUIndexedPrimitives(raw, mesh.indexCount, 1, 0, 0, 0);
  else SDL_DrawGPUPrimitives(raw, mesh.vertexCount, 1, 0, 0);
}

// Is the box on the inner side of every edge of the screen, at least in part? Depth does not count: the
// pipelines clamp it, so what lies past the near or far plane is still drawn.
static bool inView(const glm::mat4& clip, const glm::vec3& low, const glm::vec3& high) {
  glm::vec4 inside(-INFINITY);
  for (int i = 0; i < 8; i++) {
    const glm::vec4 p = clip * glm::vec4(i & 1 ? high.x : low.x, i & 2 ? high.y : low.y, i & 4 ? high.z : low.z, 1);
    inside = glm::max(inside, glm::vec4(p.w + p.x, p.w - p.x, p.w + p.y, p.w - p.y));
  }
  return glm::all(glm::greaterThanEqual(inside, glm::vec4(0.0f)));
}

void Pass::drawVisible(const Mesh& mesh, const glm::mat4& modelMatrix, bool vertexColors) {
  if (mesh.sectors.empty()) return draw(mesh, modelMatrix, vertexColors);
  const glm::mat4 clip = viewProjection_ * modelMatrix;
  uint32_t first = 0, count = 0;
  bool bound = false;
  const auto flush = [&] {  // neighbours in the index buffer go out in one draw
    if (!count) return;
    if (!bound) pushModel(modelMatrix, vertexColors), bindMesh(mesh), bound = true;
    SDL_DrawGPUIndexedPrimitives(raw, count, 1, first, 0, 0);
    count = 0;
  };
  for (const Mesh::Sector& s : mesh.sectors) {
    if (!inView(clip, s.low, s.high)) {
      flush();
      continue;
    }
    if (!count) first = s.firstIndex;
    count += s.indexCount;
  }
  flush();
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
  std::array<SDL_GPUStorageTextureReadWriteBinding, 8> b;
  uint32_t n = 0;
  for (const Texture* t : rw) b.at(n++) = {t->get(), 0, 0, false};
  raw = SDL_BeginGPUComputePass(dev.cmd(), b.data(), n, nullptr, 0);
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
  SDL_BindGPUComputeSamplers(raw, 0, sampled.begin(), uint32_t(sampled.size()));
}

void ComputePass::dispatch(uint32_t x, uint32_t y, uint32_t z) { SDL_DispatchGPUCompute(raw, x, y, z); }

}  // namespace fnero::gfx
