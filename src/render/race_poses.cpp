#include "render/race_poses.h"

#include <algorithm>
#include <cmath>

#include "render/voxel_machines.h"

namespace fnero {

void orientMachine(VoxelHovercraftRig& rig, const RacePose& pose) {
  // F-Zero headings increase clockwise from -Z.
  rig.root.rotation.y = -fzeroAngleToRadians(pose.heading);
  rig.body.rotation = {pose.visualPitch, 0, -pose.visualRoll};
  for (RigMesh& rudder : rig.rudders) rudder.rotation.y = pose.rudderAngle;
  rig.thrusters.vectoring = pose.rudderAngle * 0.5;  // 15 degrees at full lock
}

namespace {
HullPose copyPose(const RacerState& r, double& speed) {
  speed = r.speed;
  return {r.x, r.y, r.z, hullHeading(r), r.visualRoll, r.visualPitch, rudderAngle(r)};
}
}  // namespace

RacePoses::RacePoses(std::vector<RacerState>& racers) : racers(racers) {
  previousSpeed.resize(racers.size());
  displaySpeed.resize(racers.size());
  for (size_t i = 0; i < racers.size(); i++) {
    previous.push_back(copyPose(racers[i], previousSpeed[i]));
    display.push_back(copyPose(racers[i], displaySpeed[i]));
    serials.push_back(racers[i].spawnSerial);
  }
}

void RacePoses::beforeTick() {
  for (size_t i = 0; i < racers.size(); i++) {
    interpolate(int32_t(i), 1, previous[i], previousSpeed[i]);
    serials[i] = racers[i].spawnSerial;
    if (racers[i].isPlayer) push = nextPush(racers[i]);
  }
}

RacePose RacePoses::sample(int32_t index, double alpha) {
  interpolate(index, alpha, display[index], displaySpeed[index]);
  RacePose p;
  static_cast<HullPose&>(p) = display[index];
  p.speed = displaySpeed[index];
  return p;
}

RacePoseFrame RacePoses::frame(const FZeroRomData& rom, double alpha) {
  for (size_t i = 0; i < racers.size(); i++) sample(int32_t(i), alpha);
  solveHullContacts(
      rom, racers,
      [this](RacerState& a, RacerState& b, const HullPoint& hit) {
        HullPose& first = display[a.id];
        HullPose& second = display[b.id];
        const double share = a.isPlayer ? 0 : b.isPlayer ? 1 : 0.5;
        first.x -= hit.x * share;
        first.y -= hit.y * share;
        second.x += hit.x * (1 - share);
        second.y += hit.y * (1 - share);
        return true;
      },
      display);
  return {display, displaySpeed};
}

// Wind and magnet tiles are stripes two tiles wide. The cartridge samples one tile per tick, so at
// racing speed it moves the machine 2 px, then 0, several times a second, and the camera with it. Draw
// the average push. The offset this leaves fades out, so the hull stays where the collisions are.
RacePoses::Push RacePoses::nextPush(const RacerState& player) const {
  const glm::dvec2 now(player.pushX, player.pushY);
  const glm::dvec2 smooth = push.smooth + (now - push.smooth) * 0.1;
  return {smooth, (push.offset + smooth - now) * 0.9};
}

void RacePoses::interpolate(int32_t index, double alpha, HullPose& out, double& outSpeed) {
  const RacerState& next = racers[index];
  const HullPose& prev = previous[index];
  const glm::dvec2 offset = next.isPlayer ? nextPush(next).offset : glm::dvec2(0.0);
  double dx = next.x + offset.x - prev.x, dy = next.y + offset.y - prev.y;
  // Menu fly-throughs and world-coordinate wraps must never sweep across the map.
  if (serials[index] != next.spawnSerial || std::abs(dx) > 128 || std::abs(dy) > 128) {
    alpha = 1;
  } else if (!next.isPlayer && !next.isSpinning) {
    // The cartridge's quantized steering hunts by about one pixel around
    // a straight line. Filter only that sideways component, once per tick.
    const double yaw = fzeroAngleToRadians(next.visualHeading);
    const double nx = std::cos(yaw), ny = std::sin(yaw);
    const double jitter = std::max(-1.5, std::min(1.5, (dx * nx + dy * ny) * 0.9));
    dx -= jitter * nx;
    dy -= jitter * ny;
  }
  out.x = prev.x + dx * alpha;
  out.y = prev.y + dy * alpha;
  out.z = prev.z + (next.z - prev.z) * alpha;
  out.heading = prev.heading + signedAngleDiff16(hullHeading(next), prev.heading) * alpha;
  out.visualRoll = prev.visualRoll + (next.visualRoll - prev.visualRoll) * alpha;
  out.visualPitch = prev.visualPitch + (next.visualPitch - prev.visualPitch) * alpha;
  out.rudderAngle = prev.rudderAngle + (rudderAngle(next) - prev.rudderAngle) * alpha;
  outSpeed = previousSpeed[index] + (next.speed - previousSpeed[index]) * alpha;
}

}  // namespace fnero
