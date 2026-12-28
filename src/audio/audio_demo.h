#pragma once
// Manual check behind `fnero --audio-demo [seconds]`.

namespace fnero {

// Plays the menu music on the default device, logs the output RMS. 0 on non-silent output.
int runAudioDemo(const char* romPath, double seconds);

}  // namespace fnero
