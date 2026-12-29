#pragma once
// The game-flow logic of src/main.ts that is not UI: time formatting, best-lap persistence
// (localStorage -> a small key=value file), the Grand Prix championship state, the results-screen
// decision (showRaceResult) and the results primary button (btnResultPrimary). Pure logic, no
// SDL/ImGui, so the doctests drive it directly.
#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "engine/fzero_physics.h"
#include "engine/fzero_race.h"
#include "rom/fzero_rom_parser.h"

namespace fnero {

/** main.ts formatTime: M'SS"CC, or --'--"-- for null / non-finite. */
std::string formatTime(std::optional<double> sec);
/** main.ts ordinalSuffix: ST / ND / RD / TH (11-13 -> TH). */
const char* ordinalSuffix(int32_t n);
/** Number.prototype.toFixed(digits) for |x| < 1e21 (ties round away from zero on the exact value). */
std::string jsToFixed(double x, int digits);
/** `${league}`: KNIGHT / QUEEN / KING. */
const char* leagueName(League league);

/**
 * localStorage for best laps. Keys and values are the TS ones (`fnero_best_lap_t<idx>` ->
 * lapSec.toFixed(3)), stored one `key=value` per line in `path` (empty path: memory only).
 * Unreadable or corrupt files behave like an empty localStorage. Saves go through a temp file and a
 * rename; a failed save is logged and keeps the previous file and value (a failed setItem).
 */
class BestLapStore {
 public:
  explicit BestLapStore(std::string path = {});
  static std::string key(int32_t trackIdx);
  std::optional<double> load(int32_t trackIdx) const;           // loadSavedBestLap
  void saveIfFaster(int32_t trackIdx, std::optional<double> lapSec);  // saveBestLapIfFaster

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

/** Grand Prix championship state (gpRaceOffset, gpSpareMachines, gpScore). */
struct GrandPrixState {
  int32_t raceOffset = 0;  // 0..4 inside the current league
  int32_t spareMachines = 3;
  int32_t score = 0;
  void reset() { *this = GrandPrixState{}; }
};

/** What the results overlay shows (main.ts showRaceResult). */
struct RaceResultView {
  std::string kicker;
  std::string title;
  uint32_t titleColor = 0xffd43b;            // resultTitle.style.color (RGB); CSS default gold
  std::vector<std::string> summaryLines;     // `<b>` / `</b>` mark bold spans, as in the TS innerHTML
  std::array<std::optional<double>, 5> splits{};
  bool primaryVisible = false;
  std::string primaryLabel;
};

/**
 * showRaceResult minus the DOM: updates the championship (spares, score) exactly as the TS does and
 * returns the overlay contents. `trackList` is rom.trackList, `machineName` rom.machines[p.machineIndex].name.
 */
RaceResultView buildRaceResult(const RacerState& player, GameMode mode, const TrackMetadata& track,
                               const std::vector<TrackMetadata>& trackList, const std::string& machineName,
                               int32_t selectedLeague, GrandPrixState& gp);

/**
 * btnResultPrimary click: the track to start next. Advances gpRaceOffset when a qualified Grand Prix
 * race has a next one; otherwise the same track again (a spare machine retry).
 */
int32_t resultPrimaryTrack(const RacerState& player, GameMode selectedMode, int32_t currentTrack,
                           int32_t selectedLeague, GrandPrixState& gp);

}  // namespace fnero
