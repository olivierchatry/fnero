#pragma once
// Port of src/engine/wallCollision.ts.
#include <cstdint>
#include <vector>

#include "engine/fzero_physics.h"
#include "rom/fzero_rom_parser.h"

namespace fnero {

// $8E36 and $03:9187 sample the current pixel before the controls run.
// Rails occupy several tiles. Movement continues through the inner band.
void updateWallContact(RacerState& r, int32_t segment, int32_t target);

// $BA44. Deeper hits at speed can start a spin. The SBC runs with
// carry clear and compares an unsigned byte, even when crossing north.
int32_t wallSpin(const RacerState& r, int32_t segment);

// $98A2–$9965. Damage has its own cooldown. Contact still renews
// the control lock and subtracts speed on protected frames.
bool applyWallContact(RacerState& r, const MachinePhysics& machine, std::vector<RaceEvent>& events, int32_t side);

}  // namespace fnero
