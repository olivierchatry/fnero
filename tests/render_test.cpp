// Port of tests/render.test.ts.
#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <vector>

#include "engine/fzero_physics.h"
#include "engine/fzero_race.h"
#include "engine/hull_contact.h"
#include "js_digest.h"
#include "render/object3d.h"
#include "render/race_poses.h"
#include "render/thrusters.h"
#include "render/voxel_machines.h"
#include "render/voxel_particles.h"
#include "rom/fzero_rom_parser.h"
#include "rom/machine_hulls.h"
#include "test_rom.h"

using namespace fnero;
using jsdigest::closeTo;

namespace {
const FZeroRomData& renderRom() {
  static const FZeroRomData data = parseFZeroRom(testRomBytes());
  return data;
}

constexpr double PI = 3.141592653589793;

// new Box3().setFromObject(hull, true): every vertex of the hull and its rudders in world space.
Box3 hullBox(const VoxelHovercraftRig& rig) {
  Box3 box;
  box.expandByGeometry(*rig.hull.geometry, rig.hull.matrixWorld);
  for (const RigMesh& rudder : rig.rudders) box.expandByGeometry(*rudder.geometry, rudder.matrixWorld);
  return box;
}
}  // namespace

TEST_CASE("holds AI lanes on the straight and banks into the bend at 50/60 Hz") {
  const FZeroRomData& rom = renderRom();
  PlayerInput input{};
  input.gas = true;
  for (const int hz : {50, 60}) {
    CAPTURE(hz);
    for (const GameMode mode : {GameMode::grand_prix, GameMode::practice}) {
      CAPTURE(int(mode));
      RaceSession s = createRaceSession(rom, 0, 0, mode, Difficulty::standard, hz);
      while (!s.raceStarted) stepRaceSession(s, input);
      RacePoses poses(s.racers);
      std::vector<double> initial;
      for (const RacerState& r : s.racers) initial.push_back(r.y);
      double drift = 0, roll = 0, cornerRoll = 0, trafficDrift = 0;
      for (int tick = 0; tick < 580; tick++) {
        poses.beforeTick();
        stepRaceSession(s, input);
        for (const RacerState& r : s.racers) {
          if (r.isPlayer || r.aiPending) continue;
          const RacePose pose = poses.sample(r.id, 1);
          if (tick < 170 && r.isHeroRival) {
            drift = std::max(drift, std::abs(pose.y - initial[r.id]));
            roll = std::max(roll, std::abs(pose.visualRoll));
          }
          // The ROM bumper joins its lane from the center of the grid.
          if (!r.isHeroRival && r.x > 2700 && r.x < 4300) {
            trafficDrift = std::max(trafficDrift, std::abs(pose.y - 384));
          }
          if (r.isHeroRival && r.x > 5100) cornerRoll = std::max(cornerRoll, std::abs(pose.visualRoll));
        }
      }
      CHECK(drift < 1);
      CHECK(trafficDrift < 1);
      CHECK(roll < 0.01);
      CHECK(cornerRoll > 0.1);
    }
  }
}

TEST_CASE("moves smoothly at N ticks on an M Hz screen without feeding back into physics") {
  const FZeroRomData& rom = renderRom();
  for (const auto& [hz, fps] : std::array<std::array<int, 2>, 4>{{{50, 60}, {50, 120}, {60, 120}, {60, 144}}}) {
    CAPTURE(hz);
    CAPTURE(fps);
    RaceSession s = createRaceSession(rom, 0, 0, GameMode::practice, Difficulty::standard, hz, false);
    RacePoses poses(s.racers);
    RacerState& p = *s.player;
    p.x = 0;
    int ticks = 0;
    double previous = 0;
    for (int frame = 1; frame < 3 * fps; frame++) {
      const double elapsed = double(frame) * hz / fps;
      while (ticks < std::floor(elapsed)) {
        poses.beforeTick();
        p.x += 8;
        ticks++;
      }
      const double x = poses.sample(0, elapsed - ticks).x;
      CHECK(p.x == ticks * 8);
      if (elapsed > 2) CHECK(closeTo(x - previous, 8.0 * hz / fps, 9));
      previous = x;
    }
  }
}

// The wind tiles of Death Wind are stripes: the cartridge pushes 2 px on one tick and nothing on the next.
TEST_CASE("the wind drifts the machine on screen instead of shaking it") {
  const FZeroRomData& rom = renderRom();
  for (const int hz : {50, 60}) {
    CAPTURE(hz);
    RaceSession s = createRaceSession(rom, 3, 0, GameMode::practice, Difficulty::standard, hz, false);
    while (!s.raceStarted) stepRaceSession(s, {});
    RacerState& p = *s.player;
    p.y = 575;  // upwind edge of the opening straight, which runs east
    p.speed = 0x880;
    PlayerInput gas{};
    gas.gas = true;
    RacePoses poses(s.racers);
    double real = 0, shown = 0, lag = 0;  // sideways speed changes, px per tick
    double lastY = p.y, lastV = 0, lastShownY = p.y, lastShownV = 0;
    for (int tick = 0; tick < 70; tick++) {
      poses.beforeTick();
      stepRaceSession(s, gas);
      REQUIRE(p.wallContact == 0);
      const double y = poses.sample(p.id, 1).y;
      real += std::abs(p.y - lastY - lastV);
      shown += std::abs(y - lastShownY - lastShownV);
      lastV = p.y - lastY, lastY = p.y;
      lastShownV = y - lastShownY, lastShownY = y;
      lag = std::max(lag, std::abs(y - p.y));
    }
    CHECK(p.y > 620);     // it still blows the machine across the road
    CHECK(real > 40);     // 2 px on, 2 px off
    CHECK(shown < real / 5);
    CHECK(lag < 5);       // a quarter of the hull
    CHECK(std::abs(poses.sample(p.id, 1).x - p.x) < 0.1);  // nothing along the road
  }
}

TEST_CASE("turns across north by the short arc and skips interpolation across teleports") {
  const FZeroRomData& rom = renderRom();
  RaceSession s = createRaceSession(rom, 0, 0, GameMode::practice, Difficulty::standard, 50, false);
  s.player->heading = 0xbf00;
  RacePoses poses(s.racers);
  s.player->heading = 0x100;
  CHECK(std::fmod(poses.sample(0, 0.5).heading, 0xc000) == 0);
  s.player->x += 512;
  CHECK(poses.sample(0, 0.2).x == s.player->x);
}

TEST_CASE("uses distinct exhaust arrangements for each machine") {
  const FZeroRomData& rom = renderRom();
  std::vector<size_t> counts;
  for (int id = 0; id < 4; id++) {
    RaceSession s = createRaceSession(rom, 0, id, GameMode::practice, Difficulty::standard, 50, false);
    auto rig = buildVoxelHovercraft(rom, s.player->paletteIndex);
    counts.push_back(rig->flames().size());
  }
  CHECK(counts == std::vector<size_t>{4, 3, 4, 2});
}

TEST_CASE("fits the contact outline to the posed voxel mesh for each palette") {
  const FZeroRomData& rom = renderRom();
  for (const int palette : {4, 5, 6, 7, 0, 3}) {
    CAPTURE(palette);
    RaceSession s = createRaceSession(rom, 0, 0, GameMode::practice, Difficulty::standard);
    RacerState& p = *s.player;
    p.paletteIndex = palette;
    p.aiIsExplosiveBumper = palette == 3;
    auto rig = buildVoxelHovercraft(rom, palette, p.aiIsExplosiveBumper, 48.0 * 64 / 155);
    RacePoses poses(s.racers);
    CHECK(rig->rudders.size() == size_t(palette < 4 ? 0 : palette % 2 ? 1 : 2));
    struct Case {
      double heading, roll, pitch;
      int32_t steer;
    };
    for (const Case& c : {Case{0, 0, 0, 0}, Case{0, 0, 0, 0x1000}, Case{0x1930, 0.41, 0.23, 0x1000},
                          Case{0x8340, -0.37, -0.1, -0xe00}}) {
      CAPTURE(c.heading);
      p.heading = c.heading;
      p.visualRoll = c.roll;
      p.visualPitch = c.pitch;
      p.steerAccum = c.steer;
      orientMachine(*rig, poses.sample(p.id, 1));
      rig->updateMatrixWorld();
      const Box3 box = hullBox(*rig);
      const auto projection = projectHull(rom, p);
      CHECK(closeTo(projection->low, box.min.y + bankLift(c.roll), 5));
      CHECK(closeTo(projection->high, box.max.y + bankLift(c.roll), 5));
      double minX = std::numeric_limits<double>::infinity(), maxX = -minX, minY = minX, maxY = -minX;
      for (const HullPoint& v : projection->points) {
        minX = std::min(minX, v.x);
        maxX = std::max(maxX, v.x);
        minY = std::min(minY, v.y);
        maxY = std::max(maxY, v.y);
      }
      CHECK(closeTo(minX, box.min.x, 5));
      CHECK(closeTo(maxX, box.max.x, 5));
      CHECK(closeTo(minY, box.min.z, 5));
      CHECK(closeTo(maxY, box.max.z, 5));
    }
  }
}

TEST_CASE("swings both rudders through center while the hinge and jet mounts stay fixed") {
  const FZeroRomData& rom = renderRom();
  RaceSession s = createRaceSession(rom, 0, 0, GameMode::practice, Difficulty::standard);
  RacePoses poses(s.racers);
  auto rig = buildVoxelHovercraft(rom, s.player->paletteIndex);
  std::vector<glm::dvec3> hinges, jets;
  for (const RigMesh& r : rig->rudders) hinges.push_back(r.position);
  for (const ThrusterJet& j : rig->flames()) jets.push_back(j.position);
  for (const int lock : {1, -1, 0}) {
    CAPTURE(lock);
    poses.beforeTick();
    s.player->steerAccum = lock * 0x1000;
    if (lock == -1) CHECK(closeTo(poses.sample(0, 0.5).rudderAngle, 0));
    orientMachine(*rig, poses.sample(0, 1));
    for (size_t i = 0; i < rig->rudders.size(); i++) {
      const RigMesh& rudder = rig->rudders[i];
      CHECK(rudder.position == hinges[i]);
      CHECK(closeTo(rudder.rotation.y, lock * PI / 6));
      float minZ = std::numeric_limits<float>::infinity(), maxZ = -minZ;
      for (const glm::vec3& v : rudder.geometry->positions) {
        minZ = std::min(minZ, v.z);
        maxZ = std::max(maxZ, v.z);
      }
      CHECK(minZ == 0);
      CHECK(maxZ > 0);
    }
    std::vector<glm::dvec3> now;
    for (const ThrusterJet& j : rig->flames()) now.push_back(j.position);
    CHECK(now == jets);
  }
  s.racers[1].visualRoll = -0.16;
  CHECK(closeTo(poses.sample(1, 1).rudderAngle, -PI / 12));
}

TEST_CASE("tightens the exhaust nozzles under thrust and swings them with the rudders") {
  const FZeroRomData& rom = renderRom();
  RaceSession s = createRaceSession(rom, 0, 0, GameMode::practice, Difficulty::standard);
  RacePoses poses(s.racers);
  auto rig = buildVoxelHovercraft(rom, s.player->paletteIndex);
  double time = 0;
  // Where the petals' tips settle after two seconds: x of their centre and mean radius, in rim radii.
  struct Exit {
    double x = 0, radius = 0;
  };
  const auto settle = [&](double throttle, bool boost, bool engaged, int32_t steer) {
    s.player->steerAccum = steer;
    for (int i = 0; i < 120; i++) {
      orientMachine(*rig, poses.sample(0, 1));
      rig->setThrust(throttle, boost, time += 1 / 60.0, 0, engaged);
    }
    std::vector<glm::dvec3> tips;
    for (int i = 0; i < PETALS; i += 2) {
      const glm::dmat4 petal = rig->thrusters.petal(i);
      CHECK(closeTo(glm::length(glm::dvec3(petal[3])), 1));  // hinged on the rim
      tips.push_back(glm::dvec3(petal * glm::dvec4(0, 0, PETAL_LENGTH, 1)));
    }
    Exit exit;
    for (const glm::dvec3& tip : tips) exit.x += tip.x / double(tips.size());
    for (const glm::dvec3& tip : tips) exit.radius += std::hypot(tip.x - exit.x, tip.y) / double(tips.size());
    return exit;
  };
  const Exit idle = settle(0, false, false, 0), launch = settle(0, false, true, 0);
  const Exit cruise = settle(1, false, true, 0), boost = settle(1, true, true, 0);
  CHECK(closeTo(idle.radius, 1));
  CHECK(launch.radius < idle.radius - 0.2);
  CHECK(cruise.radius < launch.radius - 0.1);
  CHECK(boost.radius < cruise.radius - 0.05);
  CHECK(closeTo(settle(1, false, false, 0).radius, idle.radius));  // lifting off opens them again
  CHECK(closeTo(cruise.x, 0));

  // Steering right throws the exhaust right, nozzles and flames alike.
  const Exit right = settle(1, false, true, 0x1000);
  CHECK(right.x > 0.2);
  CHECK(transformDirection(rig->thrusters.axis, glm::inverse(rig->body.matrixWorld)).x > 0.2);
  CHECK(closeTo(settle(1, false, true, -0x1000).x, -right.x));
}

TEST_CASE("does not smooth a CPU back into a neighbouring hull after separation") {
  const FZeroRomData& rom = renderRom();
  RaceSession s = createRaceSession(rom, 0, 0, GameMode::practice, Difficulty::standard);
  RacerState& p = s.racers[0];
  RacerState& rival = s.racers[1];
  rival.y = p.y + 18.5;
  RacePoses poses(s.racers);
  rival.y = p.y + 48.0 * 64 / 155;
  CHECK(closeTo(poses.frame(rom, 1)[1].y, rival.y, 6));
}

TEST_CASE("clears a corner that sweeps across the player between two clear ticks") {
  const FZeroRomData& rom = renderRom();
  RaceSession s = createRaceSession(rom, 0, 0, GameMode::practice, Difficulty::standard);
  RacerState& p = s.racers[0];
  RacerState& rival = s.racers[1];
  rival.y = p.y + 24.5;
  RacePoses poses(s.racers);
  CHECK_FALSE(hullContact(rom, p, rival).has_value());
  rival.visualHeading = 0x6000;
  CHECK_FALSE(hullContact(rom, p, rival).has_value());
  const std::array<HullPose, 2> half{poses.sample(0, 0.5), poses.sample(1, 0.5)};
  CHECK(hullContact(rom, p, rival, half).has_value());
  const RacePoseFrame frame = poses.frame(rom, 0.5);
  CHECK_FALSE(hullContact(rom, p, rival, frame).has_value());
  CHECK(frame[0].y == p.y);
  CHECK(frame[1].y > rival.y);
  CHECK(rival.y - p.y == 24.5);
}

TEST_CASE("keeps impact particles beside a machine at race speed") {
  const double speed = 112;  // about 9 px per tick at 50 Hz, in world units per second
  const double time = 0.2;
  for (const bool sparks : {true, false}) {
    CAPTURE(sparks ? "emitSparks" : "emitDust");
    VoxelParticleSystem particles;
    if (sparks) particles.emitSparks(0, 1, 0, 40, {speed, 0});
    else particles.emitDust(0, 1, 0, 40, {speed, 0});
    for (double t = 0; t < time - 1e-9; t += 0.02) particles.update(0.02);
    int near = 0;
    for (int i = 0; i < 40; i++) {
      const glm::mat4 m = particles.getMatrixAt(i);
      const float maxScale = std::sqrt(std::max({glm::dot(glm::vec3(m[0]), glm::vec3(m[0])),
                                                 glm::dot(glm::vec3(m[1]), glm::vec3(m[1])),
                                                 glm::dot(glm::vec3(m[2]), glm::vec3(m[2]))}));
      if (maxScale == 0) continue;
      // The chase camera trails the machine by 13.3 units.
      if (m[3].x > speed * time - 13) near++;
    }
    CHECK(near > 20);
  }
}

TEST_CASE("impact particles: grinding sparks trail behind the contact and thin out before they turn dark") {
  const double speed = 112;
  VoxelParticleSystem particles;
  particles.emitGrind(0, 0.5, 0, 200, {speed, 0});
  const glm::dvec3 eye(0, 5, 0);
  for (int frame = 1; frame <= 60; frame++) {
    particles.update(0.02, {speed, 0}, eye);
    for (int i = 0; i < MAX_PARTICLES; i++) {
      const glm::mat4 m = particles.getMatrixAt(i);
      if (glm::length(glm::vec3(m[0])) == 0) continue;
      REQUIRE(std::isfinite(glm::dot(m[0], m[0]) + glm::dot(m[1], m[1]) + glm::dot(m[2], m[2]) + glm::dot(m[3], m[3])));
      CHECK(m[3].y > 0);
      // Behind the hull, but for the stars they burst into.
      CHECK(m[3].x < speed * frame * 0.02 + 4);
      CHECK(particles.instanceColor[size_t(i)].r > 0.8);
      CHECK(glm::distance(glm::dvec3(m[3]), eye) > 2);  // none in the face
    }
  }
  for (const glm::mat4& m : particles.instanceMatrix) CHECK(glm::length(glm::vec3(m[2])) == 0);  // all gone after 1.2 s
}

TEST_CASE("keeps jet trails unbroken when paused, on fast displays and after a respawn") {
  Object3D root, body;
  const std::vector<Jet> jets{{-4, 0, 0, 5}, {4, 0, 0, 9}};
  Thrusters thrusters = createThrusters(root, body, jets, 0.1, 1, 0x2040ff);
  const Thrusters::Trail& trail = thrusters.trail;
  const size_t count = trail.position.size() / 3;
  const size_t points = count / 2 / jets.size();
  double time = 0;
  auto run = [&](int frames, double fps, double speed) {
    for (int i = 0; i < frames; i++) {
      root.position.z -= speed / fps;
      thrusters.update(1, false, time += 1 / fps, 0);
    }
  };
  auto expectSmooth = [&](const char* when) {
    CAPTURE(when);
    for (size_t i = 0; i < count; i += 2) {
      CAPTURE(i / 2);
      // A zero or reversed direction folds the ribbon.
      CHECK(trail.aDir[i * 3 + 2] < 0);
      if (i / 2 % points) CHECK(trail.position[i * 3 + 2] >= trail.position[(i - 2) * 3 + 2]);
    }
  };
  run(120, 60, 100);
  expectSmooth("at race speed");
  run(30, 60, 0);
  expectSmooth("paused");
  run(600, 240, 8);
  expectSmooth("crawling at 240 Hz");
  root.position.z -= 500;
  run(1, 60, 0);
  for (size_t j = 0; j < jets.size(); j++) {  // each trail starts at its own nozzle's exit
    float lo = std::numeric_limits<float>::infinity(), hi = -lo;
    for (size_t i = j * points * 2; i < (j + 1) * points * 2; i++) {
      lo = std::min(lo, trail.position[i * 3 + 2]);
      hi = std::max(hi, trail.position[i * 3 + 2]);
    }
    CHECK_MESSAGE(hi - lo < 0.001, "streak across the map");
  }
}
