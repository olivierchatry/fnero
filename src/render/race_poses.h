#pragma once
// Port of src/render/racePoses.ts. Pure logic (no GPU).
#include <cstdint>
#include <glm/vec2.hpp>
#include <span>
#include <vector>

#include "engine/fzero_physics.h"
#include "engine/hull_contact.h"
#include "rom/fzero_rom_parser.h"

namespace fnero {

struct VoxelHovercraftRig;

// TS `HullPose & { speed: number }`.
struct RacePose : HullPose {
  double speed = 0;
};

// The `readonly RacePose[]` that RacePoses.frame returns. It views the poses as HullPose so it can
// be passed straight to hullContact / solveHullContacts (a span of a derived type would not convert).
class RacePoseFrame {
 public:
  RacePoseFrame(std::span<const HullPose> poses, std::span<const double> speeds) : poses_(poses), speeds_(speeds) {}
  RacePose operator[](size_t i) const {
    RacePose p;
    static_cast<HullPose&>(p) = poses_[i];
    p.speed = speeds_[i];
    return p;
  }
  size_t size() const { return poses_.size(); }
  operator HullPoses() const { return poses_; }

 private:
  std::span<const HullPose> poses_;
  std::span<const double> speeds_;
};

void orientMachine(VoxelHovercraftRig& rig, const RacePose& pose);

/** Keep one fixed tick of history. Never write interpolated values into game state. */
class RacePoses {
 public:
  // Keeps a reference to `racers` (RaceSession::racers): it must outlive this object.
  explicit RacePoses(std::vector<RacerState>& racers);

  void beforeTick();
  RacePose sample(int32_t index, double alpha);
  /** Rotating corners can cross between two clear ticks. Correct the
   * displayed rivals only, so neither the camera nor physics moves. */
  RacePoseFrame frame(const FZeroRomData& rom, double alpha);

 private:
  // C++ only: the push on the player, smoothed, and how far the drawn machine is off the real one, px.
  struct Push {
    glm::dvec2 smooth{0.0}, offset{0.0};
  };
  Push nextPush(const RacerState& player) const;
  void interpolate(int32_t index, double alpha, HullPose& out, double& outSpeed);

  Push push;
  std::vector<RacerState>& racers;
  std::vector<HullPose> previous, display;
  std::vector<double> previousSpeed, displaySpeed;
  std::vector<int32_t> serials;
};

}  // namespace fnero
