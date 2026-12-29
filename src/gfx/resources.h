#pragma once
// gfx::Buffer, gfx::Texture, gfx::RenderTarget — move-only RAII wrappers over SDL_GPU resources.
//
// Contract:
// - upload()/generateMipmaps() record a copy pass into Device::cmd() (never inside an open gfx::Pass);
//   the data is copied into a transient transfer buffer immediately, so the source may be freed.
//   Cycling: Buffer::upload at offset 0 and Texture::upload of mip 0 / layer 0 (face +X) cycle the
//   resource: in-flight frames keep the old contents, and every other byte / mip / layer of the new
//   instance is UNDEFINED until rewritten. So a (re)fill writes offset 0 (resp. mip 0 layer 0) first,
//   then the remaining ranges / mips / faces in the same frame (or calls generateMipmaps()). Uploads
//   at offset > 0 or to other subresources never cycle: they patch the current instance in place, so
//   only do that within the frame that cycled it, never to data an in-flight frame still reads.
// - Texture rows are uploaded top row first, i.e. row 0 is v = 0 (top-left UV origin). three's
//   DataTexture (flipY = false) uploads as is; CanvasTexture-style flipY = true sources pass flipY.
// - sRGB colour textures (three `colorSpace = SRGBColorSpace`) use an *_UNORM_SRGB format so sampling
//   returns linear values, like WebGL's SRGB8_ALPHA8.
// - RenderTarget = THREE.WebGLRenderTarget: `color` (default R16G16B16A16_FLOAT, HalfFloatType) and
//   optional `depth` (D32_FLOAT, sampleable like a DepthTexture: it stores NDC z in [0, 1]).
//   samples > 1 renders into `msaa` and resolves into `color`; SDL_GPU cannot resolve or sample
//   multisampled depth, so `depth` is then a plain (unsampleable) MSAA depth buffer.
#include <SDL3/SDL.h>

#include <cstdint>
#include <utility>

namespace fnero::gfx {

class Device;

template <class T, void (*Release)(SDL_GPUDevice*, T*)>
class GpuHandle {
 public:
  GpuHandle() = default;
  GpuHandle(SDL_GPUDevice* dev, T* ptr) : dev_(dev), ptr_(ptr) {}
  GpuHandle(GpuHandle&& o) noexcept : dev_(o.dev_), ptr_(std::exchange(o.ptr_, nullptr)) {}
  GpuHandle& operator=(GpuHandle&& o) noexcept {
    if (this != &o) {
      reset();
      dev_ = o.dev_;
      ptr_ = std::exchange(o.ptr_, nullptr);
    }
    return *this;
  }
  ~GpuHandle() { reset(); }
  void reset() {
    if (ptr_) Release(dev_, ptr_);
    ptr_ = nullptr;
  }
  T* get() const { return ptr_; }
  SDL_GPUDevice* device() const { return dev_; }
  explicit operator bool() const { return ptr_ != nullptr; }

 private:
  SDL_GPUDevice* dev_ = nullptr;
  T* ptr_ = nullptr;
};

class Buffer {
 public:
  Buffer() = default;
  Buffer(Device& dev, SDL_GPUBufferUsageFlags usage, uint32_t size);
  void upload(const void* data, uint32_t size, uint32_t offset = 0);
  SDL_GPUBuffer* get() const { return handle_.get(); }
  uint32_t size() const { return size_; }

 private:
  Device* dev_ = nullptr;
  GpuHandle<SDL_GPUBuffer, SDL_ReleaseGPUBuffer> handle_;
  uint32_t size_ = 0;
};

struct TextureDesc {
  uint32_t width = 1, height = 1;
  SDL_GPUTextureFormat format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
  uint32_t mipLevels = 1;
  bool cube = false;
  SDL_GPUTextureUsageFlags usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
  SDL_GPUSampleCount samples = SDL_GPU_SAMPLECOUNT_1;
  uint32_t depth = 1;  // > 1: a 3D texture (sampler3D / image3D)
};

class Texture {
 public:
  Texture() = default;
  Texture(Device& dev, const TextureDesc& desc);
  // Tightly packed pixels of mip `mip`, cube face / layer `layer`. WebGPU needs four-byte aligned rows.
  // flipY reverses rows within each slice and requires uncompressed pixels.
  void upload(const void* pixels, uint32_t mip = 0, uint32_t layer = 0, bool flipY = false);
  void generateMipmaps();  // needs SAMPLER | COLOR_TARGET usage and mipLevels > 1
  // RGBA8 helper (three DataTexture / CanvasTexture): srgb picks R8G8B8A8_UNORM_SRGB; mipmaps
  // allocates a full chain and generates it (three's default generateMipmaps).
  static Texture rgba8(Device& dev, uint32_t width, uint32_t height, const void* pixels, bool srgb,
                       bool flipY = false, bool mipmaps = false);
  SDL_GPUTexture* get() const { return handle_.get(); }
  const TextureDesc& desc() const { return desc_; }
  uint32_t width() const { return desc_.width; }
  uint32_t height() const { return desc_.height; }

 private:
  Device* dev_ = nullptr;
  GpuHandle<SDL_GPUTexture, SDL_ReleaseGPUTexture> handle_;
  TextureDesc desc_;
};

struct RenderTargetDesc {
  uint32_t width = 1, height = 1;
  SDL_GPUTextureFormat color = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;  // INVALID: depth only
  bool depth = false;
  SDL_GPUSampleCount samples = SDL_GPU_SAMPLECOUNT_1;
};

inline constexpr SDL_GPUTextureFormat kDepthFormat = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
inline constexpr SDL_GPUTextureFormat kHdrFormat = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;

class RenderTarget {
 public:
  RenderTarget() = default;
  RenderTarget(Device& dev, const RenderTargetDesc& desc);
  void setSize(uint32_t width, uint32_t height);  // reallocates (contents lost), no-op if unchanged
  uint32_t width() const { return desc_.width; }
  uint32_t height() const { return desc_.height; }
  const RenderTargetDesc& desc() const { return desc_; }

  Texture color;  // sampleable result
  Texture depth;
  Texture msaa;   // only when samples > 1

 private:
  Device* dev_ = nullptr;
  RenderTargetDesc desc_;
};

}  // namespace fnero::gfx
