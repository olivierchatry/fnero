#pragma once
// Port of src/render/voxelScene.ts: the race scene (voxel track, venue, hovercraft rigs, particles,
// fog fluid, lights, IBL), the three cameras, interpolation between simulation ticks, and the frame
// through PostFx.
//
// Contract:
// - FZeroVoxelScene(dev, width, height) = new FZeroVoxelScene(container): width/height are drawing-
//   buffer pixels (the TS renderer's size times its pixel ratio, min(devicePixelRatio, 1.5)).
// - loadRaceSession(session) keeps references into `session` (its racers vector for RacePoses, its
//   track): the session must stay at a stable address (hold it in a unique_ptr) until the next
//   loadRaceSession. Like the TS it renders one frame to snap the camera.
// - syncSession() runs the TS frame (events, emissive animation, rigs, particles, fog, lights,
//   camera) and then records every GPU pass of the frame into Device::cmd(): shadow map, the HDR
//   scene pass, and PostFx down to output() (tone-mapped, sRGB, the swapchain format). Call it
//   outside any open gfx::Pass. When the TS loop skips syncSession (paused), output() keeps the
//   previous frame, like the untouched WebGL canvas.
// - beforeTick() before every stepRaceSession (pose history for interpolation).
#include <SDL3/SDL.h>

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <random>
#include <vector>

#include "engine/fzero_race.h"
#include "gfx/environment.h"
#include "gfx/material.h"
#include "gfx/math.h"
#include "render/fog_fluid.h"
#include "render/post_fx.h"
#include "render/race_poses.h"
#include "render/voxel_environment.h"
#include "render/voxel_machines.h"
#include "render/voxel_mesher.h"
#include "render/voxel_particles.h"
#include "render/wreck.h"

namespace fnero {

enum class CameraMode { chase, classic, cockpit };
/** cameraMode.toUpperCase() for the HUD pill. */
const char* cameraModeLabel(CameraMode mode);

class FZeroVoxelScene {
 public:
  FZeroVoxelScene(gfx::Device& dev, uint32_t width, uint32_t height);
  ~FZeroVoxelScene();
  FZeroVoxelScene(const FZeroVoxelScene&) = delete;
  FZeroVoxelScene& operator=(const FZeroVoxelScene&) = delete;

  gfx::Camera camera;
  CameraMode cameraMode = CameraMode::chase;
  bool hidePlayer = false;  // the title screen flies over an empty road

  void resize(uint32_t width, uint32_t height);
  CameraMode cycleCameraMode();
  /** Build 3D voxel track, venue skyline, and all racer voxel hovercraft rigs for a race session. */
  void loadRaceSession(RaceSession& session);
  /** Trigger visual effects & voxel particles for events emitted during simulation ticks. */
  void processEvents(const RaceSession& session, const std::vector<RaceEvent>& events);
  void beforeTick();
  /** Draw the whole scene at the same fractional simulation time. */
  void syncSession(RaceSession& session, const std::vector<RaceEvent>& events, double dtSec, double alpha = 1);
  /** SNES race intro: the camera circles down from high above the grid onto the chase view. */
  void startIntro(double seconds) { introTotal_ = introLeft_ = seconds; }
  bool introActive() const { return introLeft_ > 0; }

  gfx::RenderTarget& output() { return output_; }
  // For checks: the HDR target after atmosphere + bloom, and the scene target (lens output).
  const PostFx& postFx() const { return postFx_; }
  const FogFluid& fog() const { return fog_; }

 private:
  void updateCamera(const RacePose& player, bool isSuperBoost, double pwx, double pwy, double pwz, double dtSec);
  void render(const std::vector<VolumeLight>& volumeLights, bool boosting);
  void clearSceneObjects();
  /** The sparks of the player's hull on the rail and on a rival, for as long as they touch. */
  void updateRubs(const RaceSession& session, const RacePoseFrame& poses, double dtSec);

  gfx::Device& dev_;
  gfx::MeshRenderer renderer_;
  gfx::Lights lights_;  // hemisphere, sun, the nearest floodlights
  gfx::ShadowMap shadow_;
  FogFluid fog_;
  std::vector<FogShip> fogShips_;
  std::vector<FogBlast> blasts_;
  std::array<VolumeLight, MAX_VOLUME_LIGHTS> volumeLights_;
  VoxelParticleSystem particles_;
  VoxelParticleMesh particleMesh_;
  PostFx postFx_;
  gfx::EnvironmentMap envMap_;
  gfx::RenderTarget output_;
  MachineRenderer machines_;
  StartGateMirror gateMirror_;

  std::unique_ptr<BuiltVoxelTrack> currentTrackMesh_;
  std::unique_ptr<VoxelTrackRenderer> trackRenderer_;
  std::unique_ptr<VenueEnvironment> currentEnv_;
  struct RigSlot {
    std::unique_ptr<VoxelHovercraftRig> rig;
    uint64_t serial = 0;  // creation order (three's object id order for the transparent sort)
    std::optional<glm::dvec3> flown;  // hull centre at the last fog step
  };
  std::vector<RigSlot> racerRigs_;  // by racer id
  uint64_t rigSerial_ = 0;
  std::unique_ptr<RacePoses> poses_;
  std::unique_ptr<Wreck> wreck_;  // of the player's machine
  WreckRenderer wreckRenderer_;
  int32_t lastParticleFrame_ = -1;
  // An impact of the race starts it, and it goes on until the hulls part: the race only counts one every
  // few ticks. `at` is where they touch in this frame.
  struct Rub {
    double heat = 0, debt = 0;
    int burst = 0;               // sparks of the impact itself, still to come
    int side = 1;                // of the road the rail is on: -1 left, 1 right
    const RacerState* rival = nullptr;
    glm::dvec3 at{0.0};
  };
  Rub railRub_, rivalRub_;

  // Smooth chase camera state
  glm::dvec3 camPos_{0.0}, camLookAt_{0.0}, lastPlayerPos_{0.0};
  double camYaw_ = 0;
  double camShake_ = 0;
  bool camInitialized_ = false;
  double introTotal_ = 0, introLeft_ = 0;

  double elapsedSec_ = 0;
  glm::vec3 sunDir_{0, 1, 0};
  std::mt19937_64 random_{0x77ee};  // Math.random for the wind streaks
};

}  // namespace fnero
