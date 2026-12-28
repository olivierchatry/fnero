#pragma once
// Port of src/ui/machinePreview.ts: the spinning showroom turntable of the Machine Select menu.
//
// Contract:
// - The TS WebGLRenderer({ canvas 320x190, alpha, antialias }) with setPixelRatio(2) becomes an
//   offscreen 640x380 HDR target with 4x MSAA. Each frame renders the scene into it, then an
//   OutputPass (NeutralToneMapping + sRGB, the TS renderer.toneMapping) writes texture(): RGBA8 with
//   alpha (the canvas is transparent outside the machine and pedestal), drawn with ImGui::Image.
//   Rendering through the OutputPass keeps the thruster shaders' TS encode() (tone map + sRGB of the
//   canvas) out of the shaders, as in the race.
// - frame(nowSec) is the requestAnimationFrame loop: it advances the angle while started and
//   renders. Call it outside any open gfx::Pass, before ImGui renders.
#include <SDL3/SDL.h>

#include <memory>

#include "gfx/environment.h"
#include "gfx/material.h"
#include "gfx/math.h"
#include "gfx/post.h"
#include "render/voxel_machines.h"
#include "rom/fzero_rom_parser.h"

namespace fnero::ui {

class MachineTurntablePreview {
 public:
  static constexpr uint32_t kCanvasWidth = 320, kCanvasHeight = 190;
  explicit MachineTurntablePreview(gfx::Device& dev);
  ~MachineTurntablePreview();
  MachineTurntablePreview(const MachineTurntablePreview&) = delete;
  MachineTurntablePreview& operator=(const MachineTurntablePreview&) = delete;

  void setMachine(const FZeroRomData& rom, int machineIndex);
  // A new ROM is coming: the next setMachine() rebuilds even if the new ROM reuses the old address.
  void forgetMachine() { currentRom_ = nullptr; }
  void start();
  void stop();
  void frame(double nowSec);
  bool active() const { return active_; }
  SDL_GPUTexture* texture() const { return ldr_.color.get(); }
  const gfx::RenderTarget& hdrTarget() const { return hdr_; }

 private:
  void renderOnce(double nowSec);

  gfx::Device& dev_;
  gfx::RenderTarget hdr_, ldr_;
  gfx::MeshRenderer renderer_;
  gfx::EnvironmentMap environment_;
  gfx::OutputPass output_;
  gfx::Camera camera_;
  gfx::Lights lights_;
  gfx::Mesh base_;
  gfx::StandardMaterial baseMat_;
  MachineRenderer machines_;
  std::unique_ptr<VoxelHovercraftRig> currentRig_;
  double angle_ = 0.6;
  int machineIndex_ = -1;
  const FZeroRomData* currentRom_ = nullptr;
  bool active_ = false;
  double last_ = -1;
};

}  // namespace fnero::ui
