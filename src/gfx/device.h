#pragma once
// gfx::Device — the one SDL_GPU device + window + swapchain of the app.
//
// Contract:
// - Call SDL_Init(SDL_INIT_VIDEO) before init(). init() creates the window, the GPU device (MSL on
//   Metal, WGSL in the browser, SPIR-V elsewhere) and claims the window for presentation. Env FNERO_GPU_DEBUG=1 turns on
//   SDL_GPU debug mode (pair with MTL_DEBUG_LAYER=1 on macOS).
// - All GPU work of a frame (uploads, compute, render passes, ImGui) is recorded into ONE command
//   buffer, cmd(), acquired lazily. Copy passes (Buffer/Texture uploads, mip generation) are recorded
//   in call order, so they must not be issued while a gfx::Pass is open.
// - Frame: beginFrame() acquires the swapchain texture (returns false when minimized: skip drawing to
//   it but still call endFrame()); endFrame() submits cmd(). Work recorded outside a frame (load time)
//   rides along with the next submit, or call submitAndWait() to flush it (also used for readbacks).
// - Every gfx resource keeps the raw SDL_GPUDevice*: destroy them all before shutdown()/~Device.
// - sampler() returns cached samplers matching three's texture filter/wrap settings.
// - ImGui hook: initImGui() once, imguiNewFrame() each frame before ImGui calls, renderImGui(target)
//   draws the ImGui draw data on top of `target` (usually the swapchain texture).
#include <SDL3/SDL.h>

#include <cstdint>
#include <map>

#ifndef SDL_GPU_SHADERFORMAT_WGSL  // SDL 3.4 on desktop: request only the native formats.
#define SDL_GPU_SHADERFORMAT_WGSL SDL_GPU_SHADERFORMAT_INVALID
#endif

namespace fnero::gfx {

enum class Filter { nearest, linear };
enum class Wrap { clamp, repeat, mirror };

class Device {
 public:
  Device() = default;
  Device(const Device&) = delete;
  Device& operator=(const Device&) = delete;
  ~Device() { shutdown(); }

  bool init(const char* title, int width, int height);
  void shutdown();

  SDL_GPUDevice* gpu = nullptr;
  SDL_Window* window = nullptr;
  SDL_GPUTextureFormat swapchainFormat = SDL_GPU_TEXTUREFORMAT_INVALID;
  bool msl = false;  // shader format in use (true: Metal source, false: SPIR-V)
  bool wgsl = false;  // the browser build's WebGPU (takes precedence over msl)

  SDL_GPUCommandBuffer* cmd();
  bool beginFrame();
  SDL_GPUTexture* swapchain = nullptr;  // valid between a successful beginFrame() and endFrame()
  uint32_t swapchainWidth = 0, swapchainHeight = 0;
  void endFrame();
  // False when the submission or the fence wait failed (the GPU work may not have run).
  bool submitAndWait();

  // mipmaps: trilinear between mip levels (three's LinearMipmapLinearFilter) when filter is linear.
  SDL_GPUSampler* sampler(Filter filter, Wrap wrap, bool mipmaps = false);
  SDL_GPUSampler* shadowSampler();  // LessEqual compare + linear (PCFShadowMap)

  void initImGui();
  void imguiNewFrame();
  void renderImGui(SDL_GPUTexture* target);

 private:
  SDL_GPUCommandBuffer* cmd_ = nullptr;
  std::map<int, SDL_GPUSampler*> samplers_;
  bool imgui_ = false;
};

}  // namespace fnero::gfx
