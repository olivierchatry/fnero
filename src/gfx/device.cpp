#include "gfx/device.h"

#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_sdlgpu3.h>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
// The browser only shows a frame, and only delivers input, once the page's code returns to it: the
// game keeps its own loop, and Asyncify suspends it here until the next animation frame (vsync).
EM_ASYNC_JS(void, fneroWaitForAnimationFrame, (), { await new Promise(requestAnimationFrame); });
#endif

namespace fnero::gfx {

bool Device::init(const char* title, int width, int height) {
  const bool debug = SDL_getenv("FNERO_GPU_DEBUG") != nullptr;  // SDL_GPU validation
#ifdef __EMSCRIPTEN__
  gpu = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_WGSL, debug, nullptr);
#else
  gpu = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_MSL, debug, nullptr);
#endif
  SDL_WindowFlags flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;
#ifdef __EMSCRIPTEN__
  flags |= SDL_WINDOW_FILL_DOCUMENT;  // the canvas follows the browser window
#endif
  window = SDL_CreateWindow(title, width, height, flags);
  if (!gpu || !window || !SDL_ClaimWindowForGPUDevice(gpu, window)) {
    const char* err = SDL_GetError();
    SDL_Log("gfx: GPU init failed: %s", err);
    if (gpu) SDL_DestroyGPUDevice(gpu);
    if (window) SDL_DestroyWindow(window);
    gpu = nullptr;
    window = nullptr;
#ifdef __EMSCRIPTEN__
    // main() returning 1 after an Asyncify suspend does not trigger onAbort, leaving a blank page.
    EM_ASM({ Module.onAbort?.(UTF8ToString($0) || 'WebGPU initialization failed'); }, err ? err : "");
#endif
    return false;
  }
  msl = (SDL_GetGPUShaderFormats(gpu) & SDL_GPU_SHADERFORMAT_MSL) != 0;
#ifdef __EMSCRIPTEN__
  wgsl = (SDL_GetGPUShaderFormats(gpu) & SDL_GPU_SHADERFORMAT_WGSL) != 0;
#endif
  swapchainFormat = SDL_GetGPUSwapchainTextureFormat(gpu, window);
  SDL_Log("gfx: GPU driver %s, swapchain format %d", SDL_GetGPUDeviceDriver(gpu), int(swapchainFormat));
  return true;
}

void Device::shutdown() {
  if (!gpu) return;
  if (cmd_) SDL_SubmitGPUCommandBuffer(cmd_);
  cmd_ = nullptr;
  SDL_WaitForGPUIdle(gpu);
  if (imgui_) {
    ImGui_ImplSDL3_Shutdown();
    ImGui_ImplSDLGPU3_Shutdown();
    ImGui::DestroyContext();
    imgui_ = false;
  }
  for (auto& [key, s] : samplers_) SDL_ReleaseGPUSampler(gpu, s);
  samplers_.clear();
  if (window) SDL_ReleaseWindowFromGPUDevice(gpu, window);
  SDL_DestroyGPUDevice(gpu);
  gpu = nullptr;
  if (window) SDL_DestroyWindow(window);
  window = nullptr;
}

SDL_GPUCommandBuffer* Device::cmd() {
  if (!cmd_) cmd_ = SDL_AcquireGPUCommandBuffer(gpu);
  return cmd_;
}

bool Device::beginFrame() {
  swapchain = nullptr;
  if (!SDL_WaitAndAcquireGPUSwapchainTexture(cmd(), window, &swapchain, &swapchainWidth, &swapchainHeight)) {
    SDL_Log("gfx: swapchain acquire failed: %s", SDL_GetError());
    swapchain = nullptr;
  }
  return swapchain != nullptr;
}

void Device::endFrame() {
  if (cmd_) SDL_SubmitGPUCommandBuffer(cmd_);
  cmd_ = nullptr;
  swapchain = nullptr;
#ifdef __EMSCRIPTEN__
  fneroWaitForAnimationFrame();
#endif
}

bool Device::submitAndWait() {
  if (!cmd_) return true;
  SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd_);
  cmd_ = nullptr;
  swapchain = nullptr;
  if (!fence) {
    SDL_Log("gfx: submit failed: %s", SDL_GetError());
    return false;
  }
  const bool waited = SDL_WaitForGPUFences(gpu, true, &fence, 1);
  if (!waited) SDL_Log("gfx: fence wait failed: %s", SDL_GetError());
  SDL_ReleaseGPUFence(gpu, fence);
  return waited;
}

SDL_GPUSampler* Device::sampler(Filter filter, Wrap wrap, bool mipmaps) {
  const int key = int(filter) | int(wrap) << 2 | int(mipmaps) << 4;
  if (auto it = samplers_.find(key); it != samplers_.end()) return it->second;
  SDL_GPUSamplerCreateInfo info{};
  info.min_filter = info.mag_filter = filter == Filter::linear ? SDL_GPU_FILTER_LINEAR : SDL_GPU_FILTER_NEAREST;
  info.mipmap_mode = filter == Filter::linear ? SDL_GPU_SAMPLERMIPMAPMODE_LINEAR : SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
  const SDL_GPUSamplerAddressMode mode = wrap == Wrap::clamp    ? SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE
                                         : wrap == Wrap::repeat ? SDL_GPU_SAMPLERADDRESSMODE_REPEAT
                                                                : SDL_GPU_SAMPLERADDRESSMODE_MIRRORED_REPEAT;
  info.address_mode_u = info.address_mode_v = info.address_mode_w = mode;
  info.min_lod = 0;
  info.max_lod = mipmaps ? 1000.0f : 0.0f;
  return samplers_[key] = SDL_CreateGPUSampler(gpu, &info);
}

SDL_GPUSampler* Device::shadowSampler() {
  const int key = 1 << 8;
  if (auto it = samplers_.find(key); it != samplers_.end()) return it->second;
  SDL_GPUSamplerCreateInfo info{};
  info.min_filter = info.mag_filter = SDL_GPU_FILTER_LINEAR;
  info.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
  info.address_mode_u = info.address_mode_v = info.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
  info.enable_compare = true;
  info.compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
  if (wgsl) {
    // SDL's WebGPU backend binds depth textures as unfilterable, without comparison: the WGSL build of
    // the shaders compares by hand (cmake/wgsl_source.cmake), one nearest texel per tap.
    info.min_filter = info.mag_filter = SDL_GPU_FILTER_NEAREST;
    info.enable_compare = false;
  }
  return samplers_[key] = SDL_CreateGPUSampler(gpu, &info);
}

void Device::initImGui() {
  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGui_ImplSDL3_InitForSDLGPU(window);
  ImGui_ImplSDLGPU3_InitInfo info{};
  info.Device = gpu;
  info.ColorTargetFormat = swapchainFormat;
  ImGui_ImplSDLGPU3_Init(&info);
  imgui_ = true;
}

void Device::imguiNewFrame() {
  ImGui_ImplSDLGPU3_NewFrame();
  ImGui_ImplSDL3_NewFrame();
  ImGui::NewFrame();
}

void Device::renderImGui(SDL_GPUTexture* target) {
  ImGui::Render();
  ImDrawData* draw = ImGui::GetDrawData();
  if (!target) return;
  ImGui_ImplSDLGPU3_PrepareDrawData(draw, cmd());
  SDL_GPUColorTargetInfo color{};
  color.texture = target;
  color.load_op = SDL_GPU_LOADOP_LOAD;
  color.store_op = SDL_GPU_STOREOP_STORE;
  SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(cmd(), &color, 1, nullptr);
  ImGui_ImplSDLGPU3_RenderDrawData(draw, cmd(), pass);
  SDL_EndGPURenderPass(pass);
}

}  // namespace fnero::gfx
