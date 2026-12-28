#pragma once
// Port of src/engine/hullContact.ts.
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include "engine/fzero_physics.h"
#include "rom/fzero_rom_parser.h"
#include "rom/sprite_hull.h"

namespace fnero {

struct HullPoint {
  double x, y;
};

// Pick<RacerState, 'x' | 'y' | 'z' | 'heading' | 'visualRoll' | 'visualPitch'> & { rudderAngle }
struct HullPose {
  double x = 0;
  double y = 0;
  double z = 0;
  double heading = 0;
  double visualRoll = 0;
  double visualPitch = 0;
  double rudderAngle = 0;
};

struct Projection {
  const Hull* hull;
  // The parts the outline was built from. A cached projection is only reused while these are
  // alive and still the hull's: a reloaded ROM can put a different hull at the same address.
  std::weak_ptr<const std::vector<HullPart>> parts;
  double yaw, roll, pitch, angle;
  std::vector<HullPoint> points;
  double low;
  double high;
};

// Poses, when given, are indexed by racer id (TS `poses?.[racer.id]`). An empty span means none.
using HullPoses = std::span<const HullPose>;

// The race rig rotates each rudder, then rolls and pitches the body, then
// turns the whole machine. Keep offsets relative to the racer so that a
// separation pass can move it without rebuilding its outline.
// Cached per racer/pose object like the TS WeakMap (not thread safe).
std::shared_ptr<const Projection> projectHull(const FZeroRomData& rom, const RacerState& r,
                                              const HullPose* pose = nullptr);

/** Minimum translation of B away from A, using the separating axis theorem. */
std::optional<HullPoint> hullContact(const FZeroRomData& rom, const RacerState& a, const RacerState& b,
                                     HullPoses poses = {});

/** Revisit neighbours when one contact pushes a machine into another. */
void solveHullContacts(const FZeroRomData& rom, std::vector<RacerState>& racers,
                       const std::function<bool(RacerState& a, RacerState& b, const HullPoint& hit)>& resolve,
                       HullPoses poses = {});

}  // namespace fnero
