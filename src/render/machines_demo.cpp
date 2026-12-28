#include "render/machines_demo.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

#include "engine/fzero_physics.h"
#include "gfx/capture.h"
#include "gfx/device.h"
#include "gfx/environment.h"
#include "gfx/material.h"
#include "gfx/post.h"
#include "render/voxel_machines.h"
#include "render/voxel_mesher.h"
#include "render/voxel_particles.h"
#include "rom/fzero_rom_parser.h"
#include "rom/machine_hulls.h"
#include "shaders/env_sky_frag.h"

namespace fnero {

namespace {

struct SkyUniforms {
  glm::vec4 uTop, uHorizon, uBottom, uSun, uSunDir, uGlow;
};

bool capture(gfx::Device& dev, gfx::RenderTarget& ldr, gfx::RenderTarget& hdr, const std::string& path) {
  std::vector<uint8_t> px = gfx::downloadTexture(dev, ldr.color);
  const bool bgra = dev.swapchainFormat == SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM ||
                    dev.swapchainFormat == SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM_SRGB;
  uint64_t black = 0;
  for (size_t i = 0; i < px.size(); i += 4) {
    if (bgra) std::swap(px[i], px[i + 2]);
    px[i + 3] = 255;
    if (px[i] == 0 && px[i + 1] == 0 && px[i + 2] == 0) black++;
  }
  const bool written = gfx::writePng(path, ldr.width(), ldr.height(), px.data());
  const gfx::HalfFloatStats s = gfx::checkHalfFloat(gfx::downloadTexture(dev, hdr.color));
  SDL_Log("machines-demo: screenshot %s %s (%ux%u, %llu pure black pixels)", path.c_str(),
          written ? "written" : "FAILED", ldr.width(), ldr.height(), (unsigned long long)black);
  SDL_Log("machines-demo: HDR check %llu values, NaN %llu, Inf %llu, negative %llu, max %.3f",
          (unsigned long long)s.values, (unsigned long long)s.nan, (unsigned long long)s.inf,
          (unsigned long long)s.negative, s.maxValue);
  return written && !s.nan && !s.inf;
}

int run(gfx::Device& dev, const FZeroRomData& rom, int frames, const std::string& screenshot) {
  const bool capturing = !screenshot.empty();
  if (frames < 0 && capturing) frames = 270;
  const int phaseLen = capturing ? std::max(1, frames / 3) : 240;  // interactive: 4 s per phase
  const char* const phaseNames[3] = {"_cruise.png", "_boost.png", "_race.png"};
  std::string stem = screenshot;
  if (stem.size() > 4 && stem.substr(stem.size() - 4) == ".png") stem.resize(stem.size() - 4);

  gfx::MeshRenderer renderer(dev);

  // Venue IBL from the TS sky dome shader (night-city palette), like loadRaceSession().
  const float el = 0.3f;
  const glm::vec2 az = glm::normalize(glm::vec2(75, -65));
  const glm::vec3 sunDir(az.x * std::cos(el), std::sin(el), az.y * std::cos(el));
  const glm::vec3 skyHorizon = gfx::hexColor(0x3e4288);
  SkyUniforms sky{glm::vec4(gfx::hexColor(0x070b24), 0), glm::vec4(skyHorizon, 0), glm::vec4(gfx::hexColor(0x151826), 0),
                  glm::vec4(gfx::hexColor(0xffe2b0) * 30.0f * 0.6f, 0), glm::vec4(sunDir, 0),
                  glm::vec4(gfx::hexColor(0x44ccff) * 3.0f, 0)};
  gfx::EnvironmentMap environment(dev);
  environment.fromShader(FNERO_SHADER(env_sky_frag), &sky, sizeof sky);

  // Mute City I deck around the start line.
  const DecodedTrack& track = rom.decodeTrack(0);
  const BuiltVoxelTrack built = buildVoxelTrack(track);
  const VoxelTrackRenderer trackRenderer(dev, built);

  // Four turntables across the road a little past the start line, noses east like the grid.
  const int32_t tx = ((track.startX >> 3) + 6) & 1023, startTy = (track.startY >> 3) & 511;
  int32_t topTy = startTy, botTy = startTy;
  while (topTy > 0 && classifyTile(track.tiles[(topTy - 1) * 1024 + tx]) == SurfaceType::road) topTy--;
  while (botTy < 511 && classifyTile(track.tiles[(botTy + 1) * 1024 + tx]) == SurfaceType::road) botTy++;
  const double roadZ0 = topTy * TILE_WORLD_SIZE, roadZ1 = (botTy + 1) * TILE_WORLD_SIZE;
  const double cx = (tx + 0.5) * TILE_WORLD_SIZE, cz = (roadZ0 + roadZ1) / 2;
  const double spacing = (roadZ1 - roadZ0) / 4;
  SDL_Log("machines-demo: road z %.1f..%.1f (spacing %.2f)", roadZ0, roadZ1, spacing);

  std::vector<std::unique_ptr<VoxelHovercraftRig>> rigs;
  for (int m = 0; m < 4; m++) rigs.push_back(buildVoxelHovercraft(rom, 4 + m, false, MACHINE_WIDTH * WORLD_SCALE));
  std::vector<const VoxelHovercraftRig*> rigPtrs;
  for (const auto& rig : rigs) rigPtrs.push_back(rig.get());

  VoxelParticleSystem particles;
  VoxelParticleMesh particleMesh(dev);

  gfx::Lights lights;
  lights.hemisphere = gfx::HemisphereLight{gfx::hexColor(0xaad4ff), gfx::hexColor(0x555882), 0.35f};
  lights.directional = gfx::DirectionalLight{gfx::hexColor(0xfff4df), 1.55f};
  gfx::DirectionalLightShadow shadowDesc;  // voxelScene sun shadow
  shadowDesc.mapSize = 1024;
  shadowDesc.cameraNear = 10;
  shadowDesc.cameraFar = 420;
  shadowDesc.left = shadowDesc.bottom = -115;
  shadowDesc.right = shadowDesc.top = 115;
  shadowDesc.bias = -0.0005f;
  gfx::ShadowMap shadow(dev, shadowDesc);

  int pw = 0, ph = 0;
  SDL_GetWindowSizeInPixels(dev.window, &pw, &ph);
  gfx::RenderTarget hdr(dev, {uint32_t(pw), uint32_t(ph), gfx::kHdrFormat, true});
  gfx::RenderTarget ldr(dev, {uint32_t(pw), uint32_t(ph), dev.swapchainFormat, false});
  MachineRenderer machines(dev, hdr);
  gfx::Bloom bloom(dev, uint32_t(pw), uint32_t(ph), 0.3f, 0.35f, 3.0f);  // PostFx: a.bloom * 0.3, 0.35, 3.0
  gfx::OutputPass output(dev, dev.swapchainFormat);
  gfx::Camera camera(64, float(pw) / float(ph), 0.5f, 2600);
  int result = 0;

  bool running = true;
  for (int frame = 0; running && frame != frames; frame++) {
    SDL_Event e;
    while (SDL_PollEvent(&e))
      if (e.type == SDL_EVENT_QUIT) running = false;
    const double t = capturing ? frame / 60.0 : SDL_GetTicks() / 1000.0;
    const int tick = capturing ? frame : int(t * 60);
    const int phase = (tick / phaseLen) % 3;  // 0 cruise turntables, 1 boost turntables, 2 race
    const int phaseTick = tick % phaseLen;
    const double toEnd = (phaseTick - (phaseLen - 1)) / 60.0;  // <= 0: seconds before the phase's last frame
    const double speed = 90;  // race phase, world units per second (~ 1.0 throttle)
    const double raceX = cx + speed * phaseTick / 60.0;
    const double focusX = phase == 2 ? raceX : cx;
    SDL_GetWindowSizeInPixels(dev.window, &pw, &ph);
    if (uint32_t(pw) != hdr.width() || uint32_t(ph) != hdr.height()) {
      hdr.setSize(pw, ph);
      ldr.setSize(pw, ph);
      bloom.setSize(pw, ph);
    }

    for (int m = 0; m < 4; m++) {
      VoxelHovercraftRig& rig = *rigs[m];
      bool boost = phase == 1;
      if (phase < 2) {
        // Turntables end the phase at rear three-quarter views, from left to right.
        rig.root.position = {cx, 0, cz + (m - 1.5) * spacing};
        rig.root.rotation.y = -fzeroAngleToRadians(0x3000) + (m - 1.5) * 0.45 + 0.72 * toEnd;  // machinePreview spin
      } else {
        // Weaving down the straight lays the trails and sweeps the plumes; two machines boost.
        const double w = 2.2, phaseT = phaseTick / 60.0, vz = 1.4 * w * std::cos(phaseT * w + m);
        rig.root.position = {raceX, 0, cz + (m - 1.5) * spacing + 1.4 * std::sin(phaseT * w + m)};
        rig.root.rotation.y = -fzeroAngleToRadians(0x3000) + std::atan2(-vz, speed);
        boost = m % 2 == 1;
      }
      rig.body.position.y = 0.44 + std::sin(t * 6 + m * 1.7) * 0.05;  // race hover height and bob
      rig.setThrust(1.0, boost, t, 0);
      rig.updateMatrixWorld();
      machines.upload(rig);
    }
    if (frame % 12 == 0) {  // rail sparks beside the outer machines
      const Carry carry{phase == 2 ? speed : 0, 0};
      particles.emitSparks(focusX + 1.5, 1.2, roadZ0 + 0.6, 14, carry, 0.8);
      particles.emitSparks(focusX - 1.5, 1.2, roadZ1 - 0.6, 14, carry, 0.8);
    }
    particles.update(1 / 60.0);
    particleMesh.upload(particles);

    camera.aspect = float(pw) / float(ph);
    camera.updateProjectionMatrix();
    camera.position = glm::vec3(focusX - 20, 8.5, cz);
    camera.lookAt(glm::vec3(focusX + 4, 0.8, cz));
    camera.updateMatrixWorld();

    lights.directional->position = glm::vec3(focusX + 75, 135, cz - 65);
    lights.directional->target = glm::vec3(focusX, 0, cz);
    shadow.update(*lights.directional);
    {
      gfx::Pass pass(dev, shadow.target, {std::nullopt, 1.0f});
      pass.setCamera(shadow.camera);
      trackRenderer.drawShadowCasters(pass, shadow.target, renderer);
      for (const auto& rig : rigs) machines.drawShadowCaster(pass, shadow.target, renderer, *rig);
    }

    if (!dev.beginFrame()) {
      dev.endFrame();
      continue;
    }
    {
      gfx::Pass pass(dev, hdr, {glm::vec4(skyHorizon, 1.0f), 1.0f});
      pass.setCamera(camera);
      renderer.setLights(pass, lights, &environment, &shadow);
      trackRenderer.draw(pass, hdr, renderer);
      for (const auto& rig : rigs) machines.drawOpaque(pass, hdr, renderer, *rig);
      particleMesh.draw(pass, hdr, renderer);
      machines.drawTransparent(pass, hdr, renderer, camera, rigPtrs);
    }
    bloom.render(hdr);
    {
      gfx::Pass pass(dev, ldr);
      output.render(pass, hdr.color);
    }
    SDL_GPUBlitInfo blit{};
    blit.source = {ldr.color.get(), 0, 0, 0, 0, ldr.width(), ldr.height()};
    blit.destination = {dev.swapchain, 0, 0, 0, 0, dev.swapchainWidth, dev.swapchainHeight};
    blit.load_op = SDL_GPU_LOADOP_DONT_CARE;
    blit.filter = SDL_GPU_FILTER_LINEAR;
    SDL_BlitGPUTexture(dev.cmd(), &blit);

    if (capturing && phaseTick == phaseLen - 1 && frame < phaseLen * 3) {
      if (!capture(dev, ldr, hdr, stem + phaseNames[phase])) result = 1;
    }
    dev.endFrame();
  }
  dev.submitAndWait();
  return result;
}

}  // namespace

bool hasMachinesDemoFlag(int argc, char** argv) {
  for (int i = 1; i < argc; i++)
    if (std::string(argv[i]) == "--machines-demo") return true;
  return false;
}

int machinesDemoMain(int argc, char** argv, const char* defaultRom) {
  int frames = -1;
  std::string screenshot;
  for (int i = 1; i < argc; i++) {
    const std::string arg = argv[i];
    if (arg == "--frames" && i + 1 < argc) frames = std::atoi(argv[++i]);
    else if (arg == "--screenshot" && i + 1 < argc) screenshot = argv[++i];
  }
  const char* romPath = std::getenv("FNERO_ROM") ? std::getenv("FNERO_ROM") : defaultRom;
  std::ifstream file(romPath, std::ios::binary);
  if (!file) {
    SDL_Log("machines-demo: ROM not found at %s (set FNERO_ROM)", romPath);
    return 1;
  }
  const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(file)), {});
  const FZeroRomData rom = parseFZeroRom(bytes);

  if (!SDL_Init(SDL_INIT_VIDEO)) {
    SDL_Log("SDL_Init: %s", SDL_GetError());
    return 1;
  }
  int rc = 1;
  {
    gfx::Device dev;
    if (dev.init("fnero machines demo", 1280, 720)) rc = run(dev, rom, frames, screenshot);
  }
  SDL_Quit();
  return rc;
}

}  // namespace fnero
