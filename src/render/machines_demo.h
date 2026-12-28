#pragma once
// `fnero --machines-demo [--frames N] [--screenshot out.png]` (hidden): the GPU check of Task 6.
// The four hero machines on the Mute City I start straight (voxel track, PBR, sun shadows, venue
// IBL, UnrealBloom on, Neutral tone mapping), in three phases: turntables with thrusters in cruise,
// turntables in boost, then the four weaving down the straight (two cruising, two boosting) so the
// jet trails and road reflections run at speed. Sparks come from the particle system.
//
// With --screenshot the clock runs in fixed 60 Hz steps (default 270 frames, a third per phase) and
// <stem>_cruise.png, <stem>_boost.png and <stem>_race.png are written at the last frame of each
// phase. Each capture also reads back the HDR target and checks it for NaN / Inf; returns non-zero
// on failure. The ROM comes from env FNERO_ROM, else `defaultRom`. Owns SDL init and the gfx::Device.

namespace fnero {

bool hasMachinesDemoFlag(int argc, char** argv);
int machinesDemoMain(int argc, char** argv, const char* defaultRom);

}  // namespace fnero
