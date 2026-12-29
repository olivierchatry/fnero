#pragma once
// Port of src/render/postFx.ts: HDR scene -> volumetric march (half res) + temporal resolve ->
// atmosphere (sky, fog, height fog, god rays) -> UnrealBloom -> lens (shimmer, boost CA/blur,
// vignette) -> Neutral tone mapping + sRGB (gfx::OutputPass).
//
// Contract:
// - PostFx(dev, camera, outputFormat) = new PostFx(renderer, scene, camera). The scene itself is drawn
//   by the caller (three's RenderPass): each frame, render the scene into sceneTarget() (HDR colour +
//   sampleable depth, 1 sample: SDL_GPU cannot sample MSAA depth, so the TS samples: 4 is dropped),
//   then call render(fx, output, width, height), which records the rest of the chain and writes the
//   tone-mapped result into `output` (a texture of outputFormat, e.g. the swapchain).
// - setSize(width, height) takes drawing-buffer pixels (call it on resize, before the scene pass).
// - render() reads camera matrices as they are (update the camera before drawing the scene).
#include <SDL3/SDL.h>

#include <glm/glm.hpp>
#include <vector>

#include "gfx/math.h"
#include "gfx/pipeline.h"
#include "gfx/post.h"
#include "gfx/resources.h"
#include "render/fog_fluid.h"
#include "render/voxel_environment.h"

namespace fnero {

/** Lights scattered by the participating medium: player + 4 rival exhausts, the 4 start
 * signals, all 16 floodlights of a track. */
inline constexpr int MAX_VOLUME_LIGHTS = 25;

/** A light scattered by the haze/fog. cosOuter < -1 means omnidirectional (point light). */
struct VolumeLight {
  glm::vec3 pos{0.0f};
  glm::vec3 dir{0, -1, 0};
  glm::vec3 color{0.0f};
  float cosOuter = 1;
};

struct FrameFx {
  glm::vec3 sunDir;
  double boost;
  double timeSec;
  const FogFluid* fog;
  std::vector<VolumeLight> lights;
  HorizonBeam skullBeam{};
  double loss = 0;  // 1: the player's machine is gone, and with it the colour of all but the fire
};

class PostFx {
 public:
  PostFx(gfx::Device& dev, gfx::Camera& camera, SDL_GPUTextureFormat outputFormat);

  void setAtmosphere(const VenueAtmosphere& a, const glm::vec3& sunColor);
  void setSize(uint32_t width, uint32_t height);
  gfx::RenderTarget& sceneTarget() { return scene_; }
  void render(const FrameFx& fx, SDL_GPUTexture* output, uint32_t width, uint32_t height);

  // Read-only views for checks (HDR after atmosphere + bloom, temporal volume history).
  const gfx::RenderTarget& hdrTarget() const { return fx_; }
  const gfx::Texture& volumeTexture() const { return history_.color; }

 private:
  gfx::Device& dev_;
  gfx::Camera& camera_;
  gfx::RenderTarget scene_, fx_;
  // VolumetricPass
  gfx::RenderTarget raw_, history_, next_;
  gfx::Texture noise_;
  glm::mat4 prevViewProj_{1.0f};
  bool fresh_ = true;
  uint32_t frame_ = 0;  // wraps; the shader only reads it mod 64 (a float stalls at 2^24)
  float blend_ = 0.1f;
  // Pipelines
  gfx::Pipeline march_, resolve_, atmosphere_, lens_;
  gfx::Bloom bloom_;
  gfx::OutputPass output_;
  // Atmosphere / volume uniforms set by setAtmosphere.
  VenueAtmosphere atm_{};
  glm::vec3 sunColor_{0.0f};
  float lensBoost_ = 0;
};

}  // namespace fnero
