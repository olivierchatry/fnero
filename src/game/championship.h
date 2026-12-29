#pragma once
// The game flow that is neither UI nor simulation: best laps and ghost runs on disk, and the Grand Prix
// championship. Pure logic, no SDL/ImGui, so the tests drive it directly.
#include <cstdint>
#include <map>
#include <optional>
#include <string>

#include "engine/fzero_physics.h"
#include "engine/fzero_race.h"
#include "rom/fzero_rom_parser.h"

namespace fnero {

/**
 * Best laps, one `fnero_best_lap_t<id>=<seconds>` per line in `path` (empty path: memory only).
 * Unreadable or corrupt entries count as missing. A failed save is logged and keeps the previous file and value.
 */
class BestLapStore {
 public:
  explicit BestLapStore(std::string path = {});
  static std::string key(int32_t trackIdx);
  std::optional<double> load(int32_t trackIdx) const;
  void saveIfFaster(int32_t trackIdx, std::optional<double> lapSec);

 private:
  void read();
  bool write() const;  // false (and the file untouched) on any error
  std::string path_;
  std::map<std::string, std::string> entries_;
};

/**
 * The player's own ghost run, which BS F-Zero Grand Prix 2 keeps in its memory pack. The file holds the
 * cartridge's four bytes of time and machine, then its records. A missing or damaged file has no run.
 */
std::optional<GhostRun> loadGhost(const std::string& path);
bool saveGhost(const std::string& path, const GhostRun& run);  // false (and the file untouched) on any error

/** Grand Prix championship state. */
struct GrandPrixState {
  int32_t raceOffset = 0;  // 0..4 inside the current league
  int32_t spareMachines = 3;
  int32_t score = 0;
  void reset() { *this = GrandPrixState{}; }
};

/** Books a finished race: the score, or a lost machine. True when a next race or a retry can follow. */
bool applyRaceResult(const RacerState& player, GameMode mode, GrandPrixState& gp);

/**
 * The track to start from the results. Advances raceOffset when a qualified Grand Prix race has a next
 * one; otherwise the same track again (a spare machine retry).
 */
int32_t resultPrimaryTrack(const RacerState& player, GameMode selectedMode, int32_t currentTrack,
                           int32_t selectedLeague, GrandPrixState& gp);

}  // namespace fnero
