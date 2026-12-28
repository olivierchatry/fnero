#pragma once
// Hidden `fnero --venue-demo <trackIndex>`: a camera flying along the track (or orbiting it) with the
// venue environment, light beams, fluid ground fog and the full PostFx chain (Task 7 GPU gate).
//
// Flags (read from argv): --venue-demo N (0..14), --rom PATH, --screenshot PATH, --frames N,
// --venue-time SECONDS (clock at frame 0), --venue-cam chase|orbit. With --screenshot the clock runs
// at fixed 60 Hz steps, the last frame (default 240) is written as PNG and the HDR targets are read
// back and checked for NaN/Inf; the return value is non-zero if that check or the write fails.
// Keys: C toggles the camera, Escape quits.

namespace fnero {

bool hasVenueDemoFlag(int argc, char** argv);
int runVenueDemo(int argc, char** argv, const char* defaultRomPath);

}  // namespace fnero
