#pragma once
// Port of src/audio/raceSound.ts.
#include <cstdint>
#include <limits>
#include <vector>

#include "audio/spc_player.h"
#include "engine/fzero_race.h"

namespace fnero {

// $00:F8DB. The pitch changes slope above $0200 and saturates on dash plates.
int32_t enginePitch(int32_t speed);

/** Compose the four $2140–43 port bytes once per simulation tick. */
class RaceSound {
 public:
  Ports frame(const RaceSession& session, const std::vector<RaceEvent>& events, bool gas);

 private:
  double lapSignal = 0;
  int32_t landing = 0;
  int32_t announcedRank = 0;
  int32_t pendingRank = 0;
  int32_t stableTicks = 0;
  double lastChime = -std::numeric_limits<double>::infinity();
  int32_t impact = 0;
  int32_t impactTime = 0;
};

}  // namespace fnero
