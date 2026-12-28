#pragma once
// Port of src/engine/course.ts.
#include <array>
#include <cstdint>

#include "rom/fzero_rom_parser.h"

namespace fnero {

struct RacerState;  // engine/fzero_physics.h

// $E85C. Choose a heading in 192-step units by octant and slope,
// including separate lookups for the axes and diagonals.
int32_t courseHeading(const FZeroRomData& rom, int32_t dx, int32_t dy);

// $E7A6 tests a gate normal encoded in the low three flag bits.
inline constexpr std::array<int32_t, 8> normalX{1, 1, 0, -1, -1, -1, 0, 1};
inline constexpr std::array<int32_t, 8> normalY{0, 1, 1, 1, 0, -1, -1, -1};

bool passedGate(const Checkpoint& cp, const RacerState& p);

struct PlayerCourse {
  int32_t clock = 0;
  int32_t gate = 0;  // signed, starts at the last checkpoint before lap 1
  int32_t gridY = 0;
  bool nearStart = false;  // $0D41, latched after the previous move
  bool alternate = false;
  int32_t angle = 0;       // $109D, direction of the current segment
  int32_t fieldAngle = 0;  // $C5, last angle loaded by $E307 for spin and magnet effects
  int32_t aim = 0;         // $1190, last bearing to the target
};

// $DD1E, $E5CD and $E679. The wall and the standings use the same gate.
// A bearing survives a gate change and is only refreshed when testing the
// direction of travel. Near the start line the test runs every tick.
// Returns p.course (the same object TS returns).
PlayerCourse& advancePlayerCourse(RacerState& p, const DecodedTrack& track, const FZeroRomData& rom);

}  // namespace fnero
