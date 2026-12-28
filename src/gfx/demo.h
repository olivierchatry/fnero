#pragma once
// `fnero --gfx-demo`: smoke scene exercising the whole gfx layer — PMREM environment from the venue
// sky shader, StandardMaterial instanced boxes (clearcoat) and metal spheres (roughness 0..1),
// BasicMaterial HDR emitters, hemisphere +
// directional (PCF shadow) + spot + point lights, a compute-generated emissive floor texture,
// UnrealBloom, Neutral tone mapping + sRGB output and the ImGui hook.
//
// Contract: dev is initialised (init + initImGui). frames < 0 runs until the window closes. With a
// screenshot path the clock is fixed at 60 Hz steps, the last frame (frames, default 90) is written
// as PNG and the HDR target is read back and checked for NaN/Inf; returns non-zero if that check or
// the PNG write fails.
#include <string>

namespace fnero::gfx {

class Device;

struct GfxDemoOptions {
  int frames = -1;
  std::string screenshot;
};

int runGfxDemo(Device& dev, const GfxDemoOptions& options);

}  // namespace fnero::gfx
