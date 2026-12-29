#include "gfx/resources.h"

#include <algorithm>
#include <cstring>

#include "gfx/device.h"

namespace fnero::gfx {

namespace {

// Copies `size` bytes into a fresh upload transfer buffer; `fill` writes them. Null (logged, nothing
// leaked) when the buffer cannot be created or mapped, e.g. under memory pressure.
template <class Fill>
SDL_GPUTransferBuffer* stage(Device& dev, uint32_t size, Fill fill) {
  SDL_GPUTransferBufferCreateInfo info{};
  info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
  info.size = size;
  SDL_GPUTransferBuffer* tb = SDL_CreateGPUTransferBuffer(dev.gpu, &info);
  if (!tb) {
    SDL_Log("gfx: upload buffer create failed: %s", SDL_GetError());
    return nullptr;
  }
  auto* dst = static_cast<uint8_t*>(SDL_MapGPUTransferBuffer(dev.gpu, tb, false));
  if (!dst) {
    SDL_Log("gfx: upload map failed: %s", SDL_GetError());
    SDL_ReleaseGPUTransferBuffer(dev.gpu, tb);
    return nullptr;
  }
  fill(dst);
  SDL_UnmapGPUTransferBuffer(dev.gpu, tb);
  return tb;
}

}  // namespace

Buffer::Buffer(Device& dev, SDL_GPUBufferUsageFlags usage, uint32_t size) : dev_(&dev), size_(size) {
  SDL_GPUBufferCreateInfo info{};
  info.usage = usage;
  info.size = size;
  handle_ = {dev.gpu, SDL_CreateGPUBuffer(dev.gpu, &info)};
  if (!handle_) SDL_Log("gfx: buffer create failed: %s", SDL_GetError());
}

void Buffer::upload(const void* data, uint32_t size, uint32_t offset) {
  if (!handle_ || size == 0) return;
  SDL_GPUTransferBuffer* tb = stage(*dev_, size, [&](uint8_t* dst) { std::memcpy(dst, data, size); });
  if (!tb) return;
  SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(dev_->cmd());
  SDL_GPUTransferBufferLocation src{tb, 0};
  SDL_GPUBufferRegion region{handle_.get(), offset, size};
  SDL_UploadToGPUBuffer(copy, &src, &region, offset == 0);  // see contract in resources.h
  SDL_EndGPUCopyPass(copy);
  SDL_ReleaseGPUTransferBuffer(dev_->gpu, tb);
}

Texture::Texture(Device& dev, const TextureDesc& desc) : dev_(&dev), desc_(desc) {
  SDL_GPUTextureCreateInfo info{};
  info.type = desc.depth > 1 ? SDL_GPU_TEXTURETYPE_3D : desc.cube ? SDL_GPU_TEXTURETYPE_CUBE : SDL_GPU_TEXTURETYPE_2D;
  info.format = desc.format;
  info.usage = desc.usage;
  info.width = desc.width;
  info.height = desc.height;
  info.layer_count_or_depth = desc.cube ? 6 : desc.depth;
  info.num_levels = desc.mipLevels;
  info.sample_count = desc.samples;
  handle_ = {dev.gpu, SDL_CreateGPUTexture(dev.gpu, &info)};
  if (!handle_) SDL_Log("gfx: texture create failed: %s", SDL_GetError());
}

void Texture::upload(const void* pixels, uint32_t mip, uint32_t layer, bool flipY) {
  if (!handle_) return;
  const uint32_t w = std::max(1u, desc_.width >> mip), h = std::max(1u, desc_.height >> mip), d = std::max(1u, desc_.depth >> mip);
  const uint32_t slice = SDL_CalculateGPUTextureFormatSize(desc_.format, w, h, 1);
  const uint32_t align = std::max(4u, SDL_GPUTextureFormatTexelBlockSize(desc_.format));
  // WebGPU requires buffer copy offsets aligned to 4 bytes and the format's texel block size.
  const uint32_t stride = (dev_->wgsl && d > 1) ? ((slice + align - 1) / align) * align : slice;
  const uint32_t size = stride * d;
  const uint32_t row = slice / h;
  SDL_GPUTransferBuffer* tb = stage(*dev_, size, [&](uint8_t* dst) {
    const auto* src = static_cast<const uint8_t*>(pixels);
    if (!flipY && stride == slice) {
      std::memcpy(dst, src, size);
    } else {
      for (uint32_t z = 0; z < d; z++) {
        uint8_t* dstSlice = dst + size_t(z) * stride;
        const uint8_t* srcSlice = src + size_t(z) * slice;
        if (!flipY) std::memcpy(dstSlice, srcSlice, slice);
        else
          for (uint32_t y = 0; y < h; y++) std::memcpy(dstSlice + y * row, srcSlice + (h - 1 - y) * row, row);
      }
    }
  });
  if (!tb) return;
  SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(dev_->cmd());
  SDL_GPUTextureTransferInfo src{};
  src.transfer_buffer = tb;
  SDL_GPUTextureRegion region{};
  region.texture = handle_.get();
  region.mip_level = mip;
  region.layer = layer;
  region.w = w;
  region.h = h;
  region.d = d;
  // Cycle on the first subresource (see contract in resources.h).
  if (dev_->wgsl && d > 1) {
    // SDL's WebGPU backend (3.5.2) copies one slice's worth of a 3D upload: send the slices one by one.
    region.d = 1;
    for (uint32_t z = 0; z < d; z++) {
      src.offset = z * stride;
      region.z = z;
      SDL_UploadToGPUTexture(copy, &src, &region, mip == 0 && layer == 0 && z == 0);
    }
  } else {
    SDL_UploadToGPUTexture(copy, &src, &region, mip == 0 && layer == 0);
  }
  SDL_EndGPUCopyPass(copy);
  SDL_ReleaseGPUTransferBuffer(dev_->gpu, tb);
}

void Texture::generateMipmaps() {
  if (!handle_ || desc_.mipLevels <= 1) return;
  if (!dev_->wgsl || !desc_.cube) {
    SDL_GenerateMipmapsForGPUTexture(dev_->cmd(), handle_.get());
    return;
  }
  // SDL's WebGPU backend only generates the mips of plain 2D textures: each face goes through one.
  TextureDesc flat = desc_;
  flat.cube = false;
  flat.depth = 1;
  Texture face2d(*dev_, flat);
  if (!face2d.get()) return;
  const auto copy = [&](SDL_GPUTexture* from, uint32_t fromLayer, SDL_GPUTexture* to, uint32_t toLayer, uint32_t first,
                        uint32_t last) {
    SDL_GPUCopyPass* pass = SDL_BeginGPUCopyPass(dev_->cmd());
    for (uint32_t mip = first; mip < last; mip++) {
      const SDL_GPUTextureLocation src{from, mip, fromLayer, 0, 0, 0}, dst{to, mip, toLayer, 0, 0, 0};
      SDL_CopyGPUTextureToTexture(pass, &src, &dst, std::max(desc_.width >> mip, 1u), std::max(desc_.height >> mip, 1u),
                                  1, false);
    }
    SDL_EndGPUCopyPass(pass);
  };
  for (uint32_t face = 0; face < 6; face++) {
    copy(handle_.get(), face, face2d.get(), 0, 0, 1);
    SDL_GenerateMipmapsForGPUTexture(dev_->cmd(), face2d.get());
    copy(face2d.get(), 0, handle_.get(), face, 1, desc_.mipLevels);
  }
}

Texture Texture::rgba8(Device& dev, uint32_t width, uint32_t height, const void* pixels, bool srgb, bool flipY,
                       bool mipmaps) {
  TextureDesc desc;
  desc.width = width;
  desc.height = height;
  desc.format = srgb ? SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM_SRGB : SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
  if (mipmaps) {
    uint32_t levels = 1;
    while ((std::max(width, height) >> levels) > 0) levels++;
    desc.mipLevels = levels;
    desc.usage |= SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
  }
  Texture tex(dev, desc);
  tex.upload(pixels, 0, 0, flipY);
  tex.generateMipmaps();
  return tex;
}

RenderTarget::RenderTarget(Device& dev, const RenderTargetDesc& desc) : dev_(&dev), desc_(desc) {
  desc_.width = 0;  // force allocation
  setSize(desc.width, desc.height);
}

void RenderTarget::setSize(uint32_t width, uint32_t height) {
  width = std::max(1u, width);
  height = std::max(1u, height);
  if (width == desc_.width && height == desc_.height) return;
  desc_.width = width;
  desc_.height = height;
  const bool multisample = desc_.samples != SDL_GPU_SAMPLECOUNT_1;
  if (desc_.color != SDL_GPU_TEXTUREFORMAT_INVALID) {
    color = Texture(*dev_, {width, height, desc_.color, 1, false,
                            SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, SDL_GPU_SAMPLECOUNT_1});
    if (multisample)
      msaa = Texture(*dev_, {width, height, desc_.color, 1, false, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, desc_.samples});
  }
  if (desc_.depth) {
    SDL_GPUTextureUsageFlags usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
    if (!multisample) usage |= SDL_GPU_TEXTUREUSAGE_SAMPLER;
    depth = Texture(*dev_, {width, height, kDepthFormat, 1, false, usage, desc_.samples});
  }
}

}  // namespace fnero::gfx
