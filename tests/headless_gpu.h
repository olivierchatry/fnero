#pragma once
// A GPU without a window, for the tests that run shaders.
#include <SDL3/SDL.h>

#include "gfx/device.h"

struct HeadlessGpu {
  bool video;
  fnero::gfx::Device dev;  // dev.gpu is null where there is no GPU: skip the test
  HeadlessGpu() {
    SDL_SetHint(SDL_HINT_MAC_BACKGROUND_APP, "1");
    video = SDL_InitSubSystem(SDL_INIT_VIDEO);
    if (video) dev.gpu = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_MSL, false, nullptr);
    if (dev.gpu) dev.msl = (SDL_GetGPUShaderFormats(dev.gpu) & SDL_GPU_SHADERFORMAT_MSL) != 0;
  }
  ~HeadlessGpu() {
    dev.shutdown();
    if (video) SDL_QuitSubSystem(SDL_INIT_VIDEO);
  }
};
