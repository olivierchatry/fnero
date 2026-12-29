#include "render/voxel_scene.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <numeric>

#include <glm/gtc/quaternion.hpp>

#include "engine/fzero_physics.h"
#include "gfx/device.h"
#include "rom/machine_hulls.h"
#include "shaders/env_sky_frag.h"

namespace fnero {

namespace {

constexpr double PI = std::numbers::pi;

const glm::vec3 FLOOD_COLOR(1.0f, 0.95f, 0.86f);  // new THREE.Color(1, 0.95, 0.86)
const float FLOOD_CONE_COS = float(std::cos(0.34));

constexpr double ROM_MACHINE_WIDTH = MACHINE_WIDTH * WORLD_SCALE;

/** Horizontal sun azimuth, shared by the shadow light and the visual sun / god rays. */
const glm::dvec2 SUN_AZIMUTH = glm::normalize(glm::dvec2(75, -65));

struct SkyUniforms {  // shaders/env_sky.frag SkyBlock: buildEnvScene()'s uniforms
  glm::vec4 uTop, uHorizon, uBottom, uSun, uSunDir, uGlow;
};

double random01(std::mt19937_64& rng) { return double(rng() >> 11) * 0x1.0p-53; }

}  // namespace

const char* cameraModeLabel(CameraMode mode) {
  switch (mode) {
    case CameraMode::chase: return "CHASE";
    case CameraMode::classic: return "CLASSIC";
    case CameraMode::cockpit: return "COCKPIT";
  }
  return "";
}

FZeroVoxelScene::FZeroVoxelScene(gfx::Device& dev, uint32_t width, uint32_t height)
    : camera(64, float(width) / float(std::max<uint32_t>(1, height)), 0.5f, 2600),
      dev_(dev),
      renderer_(dev),
      shadow_(dev,
              [] {
                gfx::DirectionalLightShadow s;
                s.mapSize = 1024;
                s.cameraNear = 10;
                s.cameraFar = 420;
                const float d = 115;
                s.left = -d;
                s.right = d;
                s.top = d;
                s.bottom = -d;
                s.bias = -0.0005f;
                return s;
              }()),
      fog_(dev),
      particleMesh_(dev),
      postFx_(dev, camera, dev.swapchainFormat),
      envMap_(dev),
      output_(dev, {std::max<uint32_t>(1, width), std::max<uint32_t>(1, height), dev.swapchainFormat, false}),
      machines_(dev, postFx_.sceneTarget()),
      gateMirror_(dev, postFx_.sceneTarget()) {
  lights_.hemisphere = gfx::HemisphereLight{gfx::hexColor(0xaad4ff), gfx::hexColor(0x555882), 0.35f};  // IBL supplies most ambient
  lights_.directional = gfx::DirectionalLight{gfx::hexColor(0xfff4df), 1.55f};
  for (VolumeLight& l : volumeLights_) {
    l.dir = {0, -1, 0};
    l.cosOuter = -2;
  }
  postFx_.setSize(output_.width(), output_.height());
}

FZeroVoxelScene::~FZeroVoxelScene() { clearSceneObjects(); }

void FZeroVoxelScene::resize(uint32_t width, uint32_t height) {
  width = std::max<uint32_t>(1, width);
  height = std::max<uint32_t>(1, height);
  camera.aspect = float(width) / float(height);
  camera.updateProjectionMatrix();
  output_.setSize(width, height);
  postFx_.setSize(width, height);
}

CameraMode FZeroVoxelScene::cycleCameraMode() {
  cameraMode = CameraMode((int(cameraMode) + 1) % 3);  // chase -> classic -> cockpit
  return cameraMode;
}

void FZeroVoxelScene::loadRaceSession(RaceSession& session) {
  clearSceneObjects();
  poses_ = std::make_unique<RacePoses>(session.racers);
  lastParticleFrame_ = -1;

  // 1. Build 3D Voxel Track directly from ROM data
  currentTrackMesh_ = std::make_unique<BuiltVoxelTrack>(buildVoxelTrack(*session.track));
  trackRenderer_ = std::make_unique<VoxelTrackRenderer>(dev_, *currentTrackMesh_);

  // 2. Build 3D Voxel Venue Skyline / Ocean / Desert / Canyon / Lava
  currentEnv_ = buildVenueEnvironment(dev_, *session.track);
  racerRigs_.resize(session.racers.size());

  const Hull& hull = machineHull(*session.rom, session.player->paletteIndex);
  wreck_ = std::make_unique<Wreck>(breakHull(hull, ROM_MACHINE_WIDTH / hull.grid.width));
  wreckRenderer_ = WreckRenderer(dev_, wreck_->parts());

  const VenueEnvironment& env = *currentEnv_;
  // scene.background = env.skyColor (the scene pass clear); scene.fog = null (PostFx does fog).
  lights_.directional->color = env.sunColor;
  lights_.hemisphere->color = env.ambientColor;
  lights_.hemisphere->groundColor = env.groundColor;

  const double el = env.atmosphere.sunElevation;
  sunDir_ = glm::vec3(glm::dvec3(SUN_AZIMUTH.x * std::cos(el), std::sin(el), SUN_AZIMUTH.y * std::cos(el)));
  postFx_.setAtmosphere(env.atmosphere, env.sunColor);
  // buildEnvScene(env, sunDir) through PMREM (sigma 0) -> scene.environment.
  const bool urbanGlow = env.style == VenueStyle::city || env.style == VenueStyle::port || env.style == VenueStyle::silence;
  const SkyUniforms sky{glm::vec4(env.atmosphere.skyTop, 0), glm::vec4(env.atmosphere.skyHorizon, 0),
                        glm::vec4(env.groundColor, 0), glm::vec4(env.sunColor * (30 * env.atmosphere.sunIntensity), 0),
                        glm::vec4(sunDir_, 0), glm::vec4(env.glowColor * (urbanGlow ? 3.0f : 0.0f), 0)};
  envMap_.fromShader(FNERO_SHADER(env_sky_frag), &sky, sizeof sky);

  particles_.clear();
  fog_.reset();
  fog_.setGround(*session.track, env);
  // Death Wind pushes south on every straight, whichever way the road runs.
  fog_.wind = session.track->meta.hasWind ? glm::dvec2(0, 34) : glm::dvec2(3, 1.5);
  camInitialized_ = false;
  camShake_ = 0;

  // Immediately snap camera behind player on starting grid
  syncSession(session, {}, 0.016);
}

void FZeroVoxelScene::processEvents(const RaceSession& session, const std::vector<RaceEvent>& events) {
  for (const RaceEvent& ev : events) {
    const double wx = ev.x * WORLD_SCALE;
    const double wy = std::max(0.0, ev.z * WORLD_SCALE * JUMP_SCALE);
    const double wz = ev.y * WORLD_SCALE;
    const RacerState& racer = session.racers[size_t(ev.racerId)];
    const double perSec = session.tickRateHz * WORLD_SCALE;
    const Carry carry{racer.vx * perSec, racer.vy * perSec};
    const bool isPlayer = ev.racerId == session.player->id;

    switch (ev.type) {
      case RaceEventType::rail_scrape:
        railRub_.heat = std::max(railRub_.heat, 1.0), railRub_.side = ev.side.value_or(1);  // sparks: updateRubs()
        if (isPlayer) camShake_ = std::max(camShake_, 0.45);
        break;
      case RaceEventType::wall_slam:
        railRub_.heat = 1.6, railRub_.burst = 130, railRub_.side = ev.side.value_or(1);
        blasts_.push_back({glm::vec3(glm::dvec3(wx, wy + 0.8, wz)), 1.5f, 40, 0.3f});
        if (isPlayer) camShake_ = std::max(camShake_, 1.4);
        break;
      case RaceEventType::car_bump:
        rivalRub_.heat = 1.3, rivalRub_.burst = 110, rivalRub_.rival = nullptr;
        for (const RacerState& r : session.racers) {  // the event lies midway between the hulls
          const auto off = [&](const RacerState& o) { return std::hypot(2 * ev.x - racer.x - o.x, 2 * ev.y - racer.y - o.y); };
          if (r.id != racer.id && !r.aiPending && (!rivalRub_.rival || off(r) < off(*rivalRub_.rival))) rivalRub_.rival = &r;
        }
        blasts_.push_back({glm::vec3(glm::dvec3(wx, wy + 0.8, wz)), 1.5f, 40, 0.3f});
        if (isPlayer) camShake_ = std::max(camShake_, 1.0);
        break;
      case RaceEventType::mine_explode: {
        particles_.emitExplosion(wx, wy + 0.4, wz, 0xff4411, 65, carry);
        blasts_.push_back({glm::vec3(glm::dvec3(wx, wy + 0.4, wz)), 2.5f, 90, 2});
        if (isPlayer) camShake_ = std::max(camShake_, 2.2);
        if (ev.tileKey && currentTrackMesh_) {
          const auto it = currentTrackMesh_->mineObjects.find(*ev.tileKey);
          if (it != currentTrackMesh_->mineObjects.end()) currentTrackMesh_->mineVisible[size_t(it->second)] = false;
        }
        break;
      }
      case RaceEventType::machine_explode:
      case RaceEventType::fall_void:  // the machine itself breaks up below: Wreck
        blasts_.push_back({glm::vec3(glm::dvec3(wx, wy + 0.8, wz)), 4, 150, 3});
        if (isPlayer) camShake_ = std::max(camShake_, 4.5);
        break;
      case RaceEventType::pit_heal: particles_.emitPitHeal(wx, wy, wz, carry); break;
      case RaceEventType::land_hard:
        particles_.emitSparks(wx, 0.2, wz, 24, carry, 1.2);
        particles_.emitDust(wx, 0.2, wz, 32, carry);
        blasts_.push_back({glm::vec3(glm::dvec3(wx, 0.0, wz)), 3, 80, 0});
        if (isPlayer) camShake_ = std::max(camShake_, 1.1);
        break;
      case RaceEventType::land_soft:
        particles_.emitDust(wx, 0.2, wz, 18, carry);
        blasts_.push_back({glm::vec3(glm::dvec3(wx, 0.0, wz)), 3, 45, 0});
        break;
      case RaceEventType::boost_start:
      case RaceEventType::dash_plate:
        if (isPlayer) camShake_ = std::max(camShake_, 0.55);
        break;
      default: break;
    }
  }
}

void FZeroVoxelScene::updateRubs(const RaceSession& session, const RacePoseFrame& poses, double dtSec) {
  const RacerState& player = *session.player;
  const RacePose pose = poses[size_t(player.id)];
  const double perSec = session.tickRateHz * WORLD_SCALE;
  const Carry carry{player.vx * perSec, player.vy * perSec};
  const double height = std::max(0.0, pose.z * WORLD_SCALE * JUMP_SCALE);
  if (player.exploded || hidePlayer) railRub_ = rivalRub_ = {};

  const auto rub = [&](Rub& r, bool touching, const Carry& carry, double intensity) {
    if (r.heat <= 0 || dtSec <= 0) return;
    if (r.burst) particles_.emitSparks(r.at.x, r.at.y, r.at.z, r.burst, carry, intensity);
    r.burst = 0;
    r.debt += dtSec * 520 * std::min(r.heat, 1.3) * std::min(1.0, player.speed / double(0x0700));
    const int count = int(r.debt);
    r.debt -= count;
    particles_.emitGrind(r.at.x, r.at.y, r.at.z, count, carry, intensity);
    r.heat *= std::exp(-dtSec / (touching ? 0.3 : 0.06));
    if (r.heat < 0.04) r = {};
  };

  if (railRub_.heat > 0) {
    // The race looks at the hull's centre; the rail runs somewhere under its width. Sparks fly from its lip,
    // or from the hull's edge: a few other tiles scrape as well.
    const double track = fzeroAngleToRadians(player.trackTangentAngle), half = ROM_MACHINE_WIDTH * 0.5 / WORLD_SCALE;
    const auto under = [&](double d) { return glm::dvec2(pose.x, pose.y) + glm::dvec2(std::cos(track), std::sin(track)) * (railRub_.side * d); };
    double d = -half;
    for (; d < half; d++) {
      const SurfaceType s = sampleTrackSurface(*session.track, session.detonatedMines, under(d).x, under(d).y).surface;
      if (s == SurfaceType::rail_inner || s == SurfaceType::rail_outer) break;
    }
    const bool touching = d < half && !player.airborne;
    const glm::dvec2 lip = under(std::min(d, half)) * WORLD_SCALE;
    railRub_.at = {lip.x, height + 0.45, lip.y};
    const double along = carry.x * std::sin(track) - carry.z * std::cos(track);  // the rail stops the rest
    rub(railRub_, touching, {along * std::sin(track), -along * std::cos(track)}, 1);
  }
  if (rivalRub_.heat > 0 && rivalRub_.rival) {
    const RacerState& other = *rivalRub_.rival;
    const RacePose there = poses[size_t(other.id)];
    const glm::dvec2 between = (glm::dvec2(pose.x, pose.y) + glm::dvec2(there.x, there.y)) * 0.5 * WORLD_SCALE;
    const double apart = std::hypot(pose.x - there.x, pose.y - there.y) * WORLD_SCALE;
    rivalRub_.at = {between.x, height + 0.9, between.y};
    if (rivalRub_.burst)  // and a little paint of both
      for (const RacerState* r : {&player, &other})
        if (const auto& rig = racerRigs_[size_t(r->id)].rig)
          for (int i = 0; i < 9; i++) {
            const double a = random01(random_) * 2 * PI, out = 2 + random01(random_) * 7, up = 3 + random01(random_) * 7;
            particles_.spawn(between.x, height + 1, between.y, carry.x * 0.95 + std::cos(a) * out, up, carry.z * 0.95 + std::sin(a) * out,
                             rig->primaryHex, 0.1 + random01(random_) * 0.12, 0.5 + random01(random_) * 0.4, -22, 1.2);
          }
    rub(rivalRub_, !other.exploded && !other.aiPending && apart < ROM_MACHINE_WIDTH * 1.3, carry, 0.85);
  }
}

void FZeroVoxelScene::beforeTick() { poses_->beforeTick(); }

void FZeroVoxelScene::syncSession(RaceSession& session, const std::vector<RaceEvent>& events, double dtSec,
                                  double alpha) {
  elapsedSec_ += dtSec;
  processEvents(session, events);

  // 1. Animate track emissive materials & the start signals
  if (currentTrackMesh_) {
    // HDR (>1) emissive so plates & energy rails bloom.
    auto& em = currentTrackMesh_->emissiveMaterials;
    const double pulse = 0.55 + std::sin(elapsedSec_ * 9.0) * 0.35;
    em.dash->emissiveIntensity = float(1.2 + pulse * 1.5);
    em.pit->emissiveIntensity = float(1.1 + std::sin(elapsedSec_ * 6.5) * 0.6);
    em.railGlow->emissiveIntensity = float(1.6 + std::sin(elapsedSec_ * 4.0) * 0.35);

    updateStartGate(currentTrackMesh_->startGate, session, dtSec);
  }

  // 2. Update every 3D voxel hovercraft rig
  const RacerState& player = *session.player;
  const RacePoseFrame poses = poses_->frame(*session.rom, alpha);
  const RacePose playerPose = poses[size_t(player.id)];
  const bool emit = session.frameCount != lastParticleFrame_;
  // One wind streak per two ticks, however the ticks fall on the rendered frames.
  const bool streak = session.frameCount / 2 != lastParticleFrame_ / 2;
  lastParticleFrame_ = session.frameCount;
  fogShips_.clear();
  for (const RacerState& r : session.racers) {
    RigSlot& slot = racerRigs_[size_t(r.id)];
    if (r.aiPending) {
      if (slot.rig) slot.rig->root.visible = false;
      continue;
    }
    // The slot survives a recycle. Its hull and palette may both change.
    const int32_t model = r.paletteIndex * 4 + r.machineIndex;
    if (!slot.rig || slot.rig->model != model) {
      slot.rig = buildVoxelHovercraft(*session.rom, r.paletteIndex, r.aiIsExplosiveBumper, ROM_MACHINE_WIDTH);
      slot.rig->model = model;
      // three r188 WebGLRenderer.setProgram: a MeshStandardMaterial without its own envMap takes
      // envMapIntensity = scene.environmentIntensity (1) from scene.environment, overriding the 1.25.
      slot.rig->hullMat.envMapIntensity = 1.0f;
      slot.serial = ++rigSerial_;
    }
    VoxelHovercraftRig& rig = *slot.rig;
    rig.pinFine = r.isPlayer;  // Task 12: the player's own machine never drops to the coarse hull
    rig.ghost = r.isGhost;
    rig.shadowMat.opacity = r.isGhost ? 0.25f : 0.6f;

    rig.root.visible = !r.exploded && !(r.isPlayer && (cameraMode == CameraMode::cockpit || hidePlayer));

    const RacePose pose = poses[size_t(r.id)];
    const double wx = pose.x * WORLD_SCALE;
    const double wz = pose.y * WORLD_SCALE;
    // Scale vertical jump height crisply so jumps feel soaring & dramatic in 3D voxels!
    const double wy = std::max(-40.0, pose.z * WORLD_SCALE * JUMP_SCALE);
    const double hoverBob = r.airborne ? 0 : std::sin(elapsedSec_ * 6 + r.id * 1.7) * 0.05;

    rig.root.position = {wx, 0, wz};
    orientMachine(rig, pose);

    rig.body.position.y = std::max(0.18, wy + 0.44 + bankLift(pose.visualRoll) * WORLD_SCALE + hoverBob);

    // Keep hover contact shadow planted on the road deck and shrink/fade as ship climbs!
    const double altScale = std::max(0.3, 1 - wy * 0.035);
    rig.shadow.scale = {altScale, 1, altScale};
    rig.shadow.visible = wy >= -0.5;

    // Dynamic thruster flames
    const double speedFrac = std::min(1.6, pose.speed / 0x0900);
    const bool isSuperBoost = r.boostTimer > 0 || r.dashBoostActive;
    // Revving on the grid lights the player's reactor before the race moves anything.
    const bool grid = !session.raceStarted && r.isPlayer;
    // C++ only (gemini final review, finding 4; the TS has the same bug): only the player's physics
    // writes throttleHeld, so the CPU machines read their driver's throttle instead, or they keep
    // the idle pilot flame at full race speed.
    const auto driver = r.isPlayer ? session.drivers.end() : session.drivers.find(r.id);
    const bool throttle = driver != session.drivers.end() ? driver->second.accelerating() && !r.aiStationary
                                                          : r.throttleHeld;
    const bool engaged = !r.exploded && (session.raceStarted ? throttle : grid && session.gridRevs > 0);
    const double gridRev = grid ? session.gridRevs / double(0x7ff) : 0;
    rig.setThrust(r.exploded ? 0 : std::max(speedFrac, gridRev), isSuperBoost, elapsedSec_, wy, engaged);
    rig.updateMatrixWorld();  // three does this inside renderer.render()
    machines_.upload(rig);

    // Fly it through the fog fluid. A jump (respawn, recycled rival) pushes no air on the way.
    const glm::dmat3 axes(rig.body.matrixWorld);
    const glm::dvec3 centre(rig.body.matrixWorld[3]);
    if (r.isPlayer) {
      if (!r.exploded || hidePlayer) wreck_->clear();
      else if (!wreck_->active()) wreck_->start(rig.hull.matrixWorld, rig.engineColor());
    }
    const glm::dvec3 moved = slot.flown ? centre - *slot.flown : glm::dvec3(0.0);
    slot.flown = centre;
    // The hidden title-screen player and a ghost push no air either, or the fog parts around nothing.
    if (r.exploded || r.isGhost || (r.isPlayer && hidePlayer)) slot.flown.reset();
    else {
      // Wings bite harder in a turn, the lower one most.
      const double lift = std::clamp(pose.speed / 0x0900 * 1.6 - 0.4, 0.0, 1.0) * (isSuperBoost ? 1.3 : 1.0);
      const double turn = std::min(1.0, std::abs(pose.visualRoll) * 1.5 + std::abs(pose.rudderAngle) * 0.7);
      const auto load = [&](double side) { return float(lift * (0.6 + 0.6 * turn + 0.5 * side * pose.visualRoll)); };
      fogShips_.push_back({glm::vec3(centre), glm::vec3(glm::normalize(axes[0])), glm::vec3(-glm::normalize(axes[2])),
                           glm::length(moved) < 25 ? glm::vec3(moved) : glm::vec3(0.0f),
                           float(speedFrac + (isSuperBoost ? 0.8 : 0)), load(-1), load(1), rig.cockpit});
    }
  }

  // Gravel thrown up while the player grinds over rough ground.
  if (emit && !hidePlayer && !player.exploded && !player.airborne && player.surface == SurfaceType::rough && player.speed > 0x0100) {
    const double perSec = session.tickRateHz * WORLD_SCALE;
    particles_.emitDust(playerPose.x * WORLD_SCALE, 0.4, playerPose.y * WORLD_SCALE, 4,
                        {player.vx * perSec, player.vy * perSec});
  }

  // 3. Death Wind voxel wind streaks around the player, along the push
  if (streak && session.track->meta.hasWind && !player.exploded) {
    const double px = playerPose.x * WORLD_SCALE;
    const double pz = playerPose.y * WORLD_SCALE;
    const double r1 = random01(random_), r2 = random01(random_), r3 = random01(random_);  // argument order
    particles_.spawn(px + (r1 - 0.5) * 70, 1.5 + r2 * 14, pz + (r3 - 0.5) * 70, 0, -1.5, 45, 0xccf8ff,
                     0.38, 0.55, 0);
  }

  // 4. Update Particles & Dynamic Shadow Light following player
  updateRubs(session, poses, dtSec);
  {
    const double perSec = session.tickRateHz * WORLD_SCALE;
    particles_.update(dtSec, {player.vx * perSec, player.vy * perSec}, glm::dvec3(camera.position));
  }
  wreck_->update(dtSec, {playerPose.x * WORLD_SCALE, 0, playerPose.y * WORLD_SCALE}, fog_.wind, [&](double x, double z) {
    const SurfaceSample s = sampleTrackSurface(*session.track, session.detonatedMines, x / WORLD_SCALE, z / WORLD_SCALE);
    return isTrackSurface(s.surface) ? 0.0 : currentEnv_->floorY;
  });
  if (const double kick = wreck_->active() ? wreck_->kick() : 0; kick > 0 && dtSec > 0) {
    blasts_.push_back({glm::vec3(wreck_->heart()), 3, float(110 * kick), 2});
    camShake_ = std::max(camShake_, 3.2 * kick);
  }

  {
    // Most of the box lies ahead, where the camera looks.
    const double look = camInitialized_ ? camYaw_ : -fzeroAngleToRadians(playerPose.heading);
    const glm::dvec2 focus = glm::dvec2(playerPose.x, playerPose.y) * WORLD_SCALE - glm::dvec2(std::sin(look), std::cos(look)) * 20.0;
    std::stable_sort(fogShips_.begin(), fogShips_.end(), [&](const FogShip& a, const FogShip& b) {
      return glm::length(glm::dvec2(a.pos.x, a.pos.z) - focus) < glm::length(glm::dvec2(b.pos.x, b.pos.z) - focus);
    });
    fog_.step(dtSec, {focus.x, playerPose.z * WORLD_SCALE * JUMP_SCALE, focus.y}, fogShips_, blasts_);
    if (dtSec > 0) blasts_.clear();
  }

  const double pwx = playerPose.x * WORLD_SCALE;
  const double pwy = std::max(0.0, playerPose.z * WORLD_SCALE * JUMP_SCALE);
  const double pwz = playerPose.y * WORLD_SCALE;

  if (currentEnv_) currentEnv_->update(elapsedSec_, pwx, pwz);
  lights_.directional->position = glm::vec3(glm::dvec3(pwx + 75, 135, pwz - 65));
  lights_.directional->target = glm::vec3(glm::dvec3(pwx, 0, pwz));

  lights_.spots.clear();
  if (currentEnv_)
    for (const NearFlood& n : nearestFloods(currentEnv_->floodlights, pwx, pwz)) {
      gfx::SpotLight spot;  // new THREE.SpotLight(0xfff1dc, 0, 0, 0.5, 0.55, 2)
      spot.color = gfx::hexColor(0xfff1dc);
      spot.distance = 0;
      spot.angle = 0.5f;
      spot.penumbra = 0.55f;
      spot.decay = 2;
      spot.position = n.light->head;
      spot.target = n.light->target;
      spot.intensity = currentEnv_->floodIntensity * n.fade;
      lights_.spots.push_back(spot);
    }
  // The start signals light the grid, all from one lamp in their middle, and glow in the haze (below).
  std::vector<glm::vec3> signals;
  glm::vec3 signalColor(0.0f);
  if (currentTrackMesh_) {
    const StartGate& gate = currentTrackMesh_->startGate;
    signals = gate.lightsOn();
    if (!signals.empty()) {
      const glm::vec3 middle = std::accumulate(signals.begin(), signals.end(), glm::vec3(0.0f)) / float(signals.size());
      signalColor = gate.color * gate.level * nearestFade(glm::distance(glm::dvec2(middle.x, middle.z), glm::dvec2(pwx, pwz)), 300);
      if (signalColor == glm::vec3(0.0f)) signals.clear();
      else {
        gfx::SpotLight spot;
        spot.color = signalColor;
        spot.intensity = 65 * float(signals.size());
        spot.angle = 1.15f;
        spot.penumbra = 1;
        spot.position = middle;
        spot.target = middle + glm::vec3(-20, -14, 0);
        lights_.spots.push_back(spot);
      }
    }
  }

  lights_.points.clear();
  if (wreck_->active()) {
    gfx::PointLight fire;
    fire.position = glm::vec3(wreck_->heart());  // in the keel: it shines out of the breaks
    fire.color = wreck_->light();
    lights_.points.push_back(fire);
  }
  // Rubbing metal flickers like a welding arc, on the hulls and in the fog.
  const auto arc = [&](const Rub& r) {
    const double flicker = 0.72 + 0.18 * std::sin(elapsedSec_ * 97) + 0.1 * std::sin(elapsedSec_ * 61 + 2);
    return glm::vec3(1.0f, 0.55f, 0.2f) * float(std::min(r.heat, 1.4) * flicker);
  };
  for (const Rub* r : {&railRub_, &rivalRub_})
    if (r->heat > 0) {
      gfx::PointLight light;
      light.position = glm::vec3(r->at + glm::dvec3(0, 0.5, 0));
      light.color = arc(*r) * 16.0f;
      lights_.points.push_back(light);
    }

  // 5. Update Dynamic Chase / Classic / Cockpit Camera
  const bool boosting = !player.exploded && (player.boostTimer > 0 || player.dashBoostActive);
  updateCamera(playerPose, boosting, pwx, pwy, pwz, dtSec);

  // Volumetric lights: player exhaust + up to 4 nearest rival exhausts + every floodlight beam.
  const double pyaw = -fzeroAngleToRadians(playerPose.heading);
  VolumeLight& exhaust = volumeLights_[0];
  exhaust.pos = glm::vec3(glm::dvec3(pwx - std::sin(-pyaw) * 5.2, pwy + 0.65, pwz + std::cos(-pyaw) * 5.2));
  exhaust.cosOuter = -2;
  auto engineOf = [&](int32_t id) -> glm::dvec3 {
    const VoxelHovercraftRig* rig = size_t(id) < racerRigs_.size() ? racerRigs_[size_t(id)].rig.get() : nullptr;
    return rig ? rig->engineColor() : glm::dvec3(FLOOD_COLOR);
  };
  exhaust.color = glm::vec3(engineOf(player.id) * (hidePlayer ? 0.0 : 1.0) *
                            (boosting ? 13 : 3.0 + std::min(1.4, playerPose.speed / 0x0900) * 3.5));
  if (wreck_->active()) {
    exhaust.pos = glm::vec3(wreck_->heart() + glm::dvec3(0, 0.6, 0));
    const glm::vec3 fire = wreck_->light() * 0.35f;
    exhaust.color = fire * std::min(1.0f, 45.0f / std::max({fire.r, fire.g, fire.b, 1.0f}));
  }
  int lightCount = 1;
  // Also light the swirling wakes of the 4 nearest active rival machines ahead/nearby.
  struct Rival {
    const RacerState* r;
    RacePose pose;
    double rx, rz, d2;
  };
  std::vector<Rival> rivals;
  for (const RacerState& r : session.racers) {
    if (r.isPlayer || r.aiPending || r.exploded) continue;
    const RacePose pose = poses[size_t(r.id)];
    const double rx = pose.x * WORLD_SCALE, rz = pose.y * WORLD_SCALE;
    const double d2 = std::pow(rx - pwx, 2) + std::pow(rz - pwz, 2);
    if (d2 < 85 * 85) rivals.push_back({&r, pose, rx, rz, d2});
  }
  std::stable_sort(rivals.begin(), rivals.end(), [](const Rival& a, const Rival& b) { return a.d2 < b.d2; });
  const double rivalCut = rivals.size() > 4 ? std::sqrt(rivals[4].d2) : 85;
  for (size_t i = 0; i < rivals.size() && i < 4; i++) {
    const Rival& rv = rivals[i];
    const double ry = std::max(0.0, rv.pose.z * WORLD_SCALE * JUMP_SCALE);
    const double ryaw = -fzeroAngleToRadians(rv.pose.heading);
    VolumeLight& l = volumeLights_[size_t(lightCount++)];
    l.pos = glm::vec3(glm::dvec3(rv.rx - std::sin(-ryaw) * 5.2, ry + 0.65, rv.rz + std::cos(-ryaw) * 5.2));
    l.cosOuter = -2;
    const bool rBoost = rv.r->boostTimer > 0 || rv.r->dashBoostActive;
    l.color = glm::vec3(engineOf(rv.r->id) * (rBoost ? 10 : 2.2 + std::min(1.4, rv.pose.speed / 0x0900) * 2.8)) *
              nearestFade(std::sqrt(rv.d2), rivalCut);
  }
  for (const glm::vec3& p : signals) {
    VolumeLight& l = volumeLights_[size_t(lightCount++)];
    l.pos = p + glm::vec3(-0.8f, 0, 0);
    l.cosOuter = -2;
    l.color = signalColor * 3.5f;
  }
  for (const Rub* r : {&railRub_, &rivalRub_})
    if (r->heat > 0) {
      VolumeLight& l = volumeLights_[size_t(lightCount++)];
      l.pos = glm::vec3(r->at + glm::dvec3(0, 0.5, 0));
      l.cosOuter = -2;
      l.color = arc(*r) * 4.0f;
    }
  if (currentEnv_)
    for (const Floodlight& f : currentEnv_->floodlights) {
      if (lightCount == MAX_VOLUME_LIGHTS) break;
      VolumeLight& l = volumeLights_[size_t(lightCount++)];
      l.pos = f.head;
      l.dir = glm::normalize(f.target - f.head);
      l.color = FLOOD_COLOR * (currentEnv_->floodIntensity * 1.3f);
      l.cosOuter = FLOOD_CONE_COS;
    }

  render(std::vector<VolumeLight>(volumeLights_.begin(), volumeLights_.begin() + lightCount), boosting);
}

void FZeroVoxelScene::render(const std::vector<VolumeLight>& volumeLights, bool boosting) {
  // The rest of three's renderer.render(scene) + postFx.render().
  particleMesh_.upload(particles_);
  const bool wrecked = wreck_ && wreck_->active();
  if (wrecked) wreckRenderer_.upload(*wreck_, camera.position);
  camera.updateMatrixWorld();

  // Rigs in creation order (three's object ids break depth ties in the transparent sort).
  std::vector<const RigSlot*> slots;
  for (const RigSlot& slot : racerRigs_)
    if (slot.rig) slots.push_back(&slot);
  std::sort(slots.begin(), slots.end(), [](const RigSlot* a, const RigSlot* b) { return a->serial < b->serial; });
  std::vector<const VoxelHovercraftRig*> rigs;
  for (const RigSlot* slot : slots) rigs.push_back(slot->rig.get());
  // Task 12: far machines draw their original-resolution hull, in both passes below.
  for (const RigSlot* slot : slots) MachineRenderer::selectDetail(*slot->rig, camera, postFx_.sceneTarget().height());

  // Sun shadow map (PCFShadowMap): track, venue casters, machine hulls.
  shadow_.update(*lights_.directional);
  {
    gfx::Pass pass(dev_, shadow_.target, {std::nullopt, 1.0f});
    pass.setCamera(shadow_.camera);
    if (trackRenderer_) trackRenderer_->drawShadowCasters(pass, shadow_.target, renderer_);
    if (currentEnv_) currentEnv_->drawShadowCasters(pass, shadow_.target, renderer_);
    for (const VoxelHovercraftRig* rig : rigs) machines_.drawShadowCaster(pass, shadow_.target, renderer_, *rig);
    if (wreck_ && wreck_->active()) wreckRenderer_.drawShadowCasters(pass, shadow_.target, renderer_);
  }

  // RenderPass of the composer: the HDR scene with its sampleable depth.
  {
    gfx::RenderTarget& hdr = postFx_.sceneTarget();
    const glm::vec3 sky = currentEnv_ ? currentEnv_->skyColor : glm::vec3(0.0f);
    gfx::Pass pass(dev_, hdr, {glm::vec4(sky, 1.0f), 1.0f});
    pass.setCamera(camera);
    renderer_.setLights(pass, lights_, &envMap_, &shadow_);
    // Opaque list: track, venue, hulls, particles (MeshBasicMaterial, opaque).
    if (trackRenderer_) trackRenderer_->draw(pass, hdr, renderer_);
    if (currentEnv_) currentEnv_->drawOpaque(pass, hdr, renderer_, camera);
    for (const VoxelHovercraftRig* rig : rigs) machines_.drawOpaque(pass, hdr, renderer_, *rig);
    particleMesh_.draw(pass, hdr, renderer_);
    if (wreck_ && wreck_->active()) wreckRenderer_.drawOpaque(pass, hdr, renderer_);
    // One transparent list: venue sky voxels / pools / beams and every rig's contact shadow and
    // thruster layers, sorted by renderOrder, depth and creation order like three.
    VenueEnvironment* env = currentEnv_.get();
    machines_.drawTransparent(pass, hdr, renderer_, camera, rigs, [&] {
      if (env) env->drawTransparent(pass, hdr, renderer_);
      if (currentTrackMesh_) gateMirror_.draw(pass, currentTrackMesh_->startGate);
      for (const VoxelHovercraftRig* rig : rigs) machines_.drawGhost(pass, hdr, renderer_, *rig);
    });
  }

  // The blast kicks the lens, then the colour drains out of the world: less over the void, and not while
  // the flash of the keel that hits the bottom gives it back.
  const double age = wrecked ? wreck_->age() : 0;
  double loss = std::clamp((age - 1.0) / 2.2, 0.0, 1.0);
  loss *= loss * (3 - 2 * loss);
  if (wrecked) loss *= (1 - 0.3 * std::clamp(-wreck_->heart().y / 12, 0.0, 1.0)) * (1 - std::min(1.0, wreck_->light().r / 400.0));
  const FrameFx fx{sunDir_, boosting || (wrecked && age < 0.12) ? 1.0 : 0.0, elapsedSec_, &fog_, volumeLights,
                   currentEnv_ ? currentEnv_->skullBeam(camera.position) : HorizonBeam{}, loss};
  postFx_.render(fx, output_.color.get(), output_.width(), output_.height());
}

void FZeroVoxelScene::updateCamera(const RacePose& player, bool isSuperBoost, double pwx, double pwy, double pwz,
                                   double dtSec) {
  const double targetYaw = -fzeroAngleToRadians(player.heading);

  if (!camInitialized_) {
    camYaw_ = targetYaw;
    camPos_ = glm::dvec3(0.0);
    camInitialized_ = true;
  } else {
    // Smooth steering independently of forward movement. Lerp lag used to
    // double the camera distance at racing speed, hiding the silhouette.
    const double dx = pwx - lastPlayerPos_.x, dz = pwz - lastPlayerPos_.z;
    camPos_.x += dx;
    camPos_.z += dz;
    camLookAt_.x += dx;
    camLookAt_.z += dz;
    if (cameraMode != CameraMode::cockpit) {
      // Keep the hull in frame at takeoff and landing. Smooth the change in
      // viewing angle separately from the vertical motion of the whole rig.
      const double dy = pwy - lastPlayerPos_.y;
      camPos_.y += dy;
      camLookAt_.y += dy;
    }
    // Shortest angular lerp
    double dYaw = targetYaw - camYaw_;
    while (dYaw > PI) dYaw -= PI * 2;
    while (dYaw < -PI) dYaw += PI * 2;
    const double followRate = cameraMode == CameraMode::cockpit ? 26 : 15;
    camYaw_ += dYaw * (1 - std::exp(-dtSec * followRate));
  }
  lastPlayerPos_ = {pwx, pwy, pwz};

  const double fwdX = -std::sin(camYaw_);
  const double fwdZ = -std::cos(camYaw_);

  const double speedRatio = std::min(1.4, player.speed / 0x0900);

  // Dynamic FOV warp at high speeds & boost!
  const double targetFov = (cameraMode == CameraMode::cockpit ? 74 : cameraMode == CameraMode::classic ? 58 : 65) +
                           speedRatio * 7 + (isSuperBoost ? 8 : 0);
  camera.fov += float((targetFov - camera.fov) * (1 - std::exp(-dtSec * 7)));
  camera.updateProjectionMatrix();

  glm::dvec3 desiredPos, desiredLook;
  if (cameraMode == CameraMode::cockpit) {
    desiredPos = {pwx + fwdX * 1.4, pwy + 2.1, pwz + fwdZ * 1.4};
    desiredLook = {pwx + fwdX * 36, pwy + 1.2 + player.visualPitch * 12, pwz + fwdZ * 36};
  } else if (cameraMode == CameraMode::classic) {
    // Scale the camera boom with the narrower racing hulls. Keep the high
    // view above the machine even on the longest gliding jumps.
    const double dist = 18.7 + speedRatio * 2.7;
    const double height = pwy + 11.5 - std::min(3.5, pwy * 0.55);
    desiredPos = {pwx - fwdX * dist, height, pwz - fwdZ * dist};
    desiredLook = {pwx + fwdX * 20, pwy + 1, pwz + fwdZ * 20};
  } else {
    // Allow for the fins and plumes behind the centre of the machine.
    const double dist = 13.3 + (isSuperBoost ? 0.9 : 0);
    const double height = pwy + 6.85 - std::min(1.8, pwy * 0.22);
    desiredPos = {pwx - fwdX * dist, height, pwz - fwdZ * dist};
    desiredLook = {pwx + fwdX * 17, pwy + 2.6, pwz + fwdZ * 17};
  }

  if (wreck_->active()) {
    // The last look: slowly closer, lower and around the keel, or over the edge after the pieces that fall.
    const auto ease = [&](double end) { const double t = std::min(1.0, wreck_->age() / end); return t * t * (3 - 2 * t); };
    const glm::dvec3 heart = wreck_->heart();
    const double fell = std::clamp(-heart.y / 6, 0.0, 1.0), slow = ease(4.5), turn = camYaw_ + slow * 0.55 * (1 - fell);
    const double dist = glm::mix(13.3 - 3.6 * slow, 9.0, fell), height = glm::mix(6.85 - 2.9 * slow, 7.5, fell);
    desiredPos = {pwx + std::sin(turn) * dist, height, pwz + std::cos(turn) * dist};
    desiredLook = glm::mix(glm::dvec3(pwx + fwdX * 17, 2.6, pwz + fwdZ * 17),
                           heart + glm::dvec3(0, 0.9, 0), ease(0.7));
    // A long lens follows the fall, or the city would swallow the keel at once.
    const double lens = glm::degrees(2 * std::atan(5.5 / glm::distance(desiredPos, heart) + 0.1));
    camera.fov = float(glm::mix(double(camera.fov), std::min(double(camera.fov), lens), fell));
    camera.updateProjectionMatrix();
  }

  const double lenSq = glm::dot(camPos_, camPos_);
  if (introLeft_ > 0) {
    // Spiral around the machine: from nearly straight overhead, 1.5 turns down onto the chase pose,
    // which it reaches exactly when the intro ends.
    introLeft_ = std::max(0.0, introLeft_ - dtSec);
    const double t = 1 - introLeft_ / introTotal_;
    const double e = t * t * (3 - 2 * t);
    const glm::dvec3 car{pwx, pwy, pwz}, off = desiredPos - car;
    const double endR = std::hypot(off.x, off.z), endA = std::atan2(off.x, off.z);
    // The turns end at 70 %: the last stretch drops straight in from behind, clear of the start gantry.
    const double ta = std::min(1.0, t / 0.7), ea = ta * ta * (3 - 2 * ta);
    const double angle = endA + (1 - ea) * 3 * PI;
    const double radius = endR * e + 6 * (1 - e);
    const double height = off.y + (1 - e) * (1 - e) * 150;
    camPos_ = car + glm::dvec3(std::sin(angle) * radius, height, std::cos(angle) * radius);
    camLookAt_ = car + (desiredLook - car) * e;
  } else if (lenSq == 0 || (dtSec <= 0.02 && glm::distance(camPos_, desiredPos) > 120)) {
    camPos_ = desiredPos;
    camLookAt_ = desiredLook;
  } else {
    const double posLerp = 1 - std::exp(-dtSec * (cameraMode == CameraMode::cockpit ? 40 : 24));
    camPos_ += (desiredPos - camPos_) * posLerp;
    camLookAt_ += (desiredLook - camLookAt_) * posLerp;
  }

  // Impact camera shake decay
  double shakeX = 0;
  double shakeY = 0;
  if (camShake_ > 0.01) {
    shakeX = std::sin(elapsedSec_ * 65) * camShake_ * 0.2;
    shakeY = std::cos(elapsedSec_ * 86) * camShake_ * 0.14;
    camShake_ *= std::exp(-11 * dtSec);
  }

  camera.position = glm::vec3(glm::dvec3(camPos_.x + shakeX, camPos_.y + shakeY, camPos_.z));
  camera.lookAt(glm::vec3(camLookAt_));

  // Subtle local-axis horizon roll on chase/cockpit turns (works cleanly at all headings!)
  if (cameraMode != CameraMode::classic) {
    const double roll = -player.visualRoll * (cameraMode == CameraMode::cockpit ? 0.3 : 0.12);
    camera.quaternion = camera.quaternion * glm::angleAxis(float(roll), glm::vec3(0, 0, 1));  // rotateZ
  }
  camera.updateMatrixWorld();
}

void FZeroVoxelScene::clearSceneObjects() {
  // GPU resources may still be referenced by an in-flight frame: SDL_GPU defers the release.
  trackRenderer_.reset();
  currentTrackMesh_.reset();
  currentEnv_.reset();
  racerRigs_.clear();
  poses_.reset();
  railRub_ = rivalRub_ = {};
  wreck_.reset();
  wreckRenderer_ = {};
}

}  // namespace fnero
