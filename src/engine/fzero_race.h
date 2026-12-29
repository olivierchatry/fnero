#pragma once
// Port of src/engine/fzeroRace.ts.
#include <array>
#include <cstdint>
#include <optional>
#include <unordered_map>
#include <vector>

#include "engine/cpu_driver.h"
#include "engine/fzero_physics.h"
#include "engine/opponent_pool.h"
#include "rom/fzero_rom_parser.h"

namespace fnero {

inline constexpr int32_t GRAND_PRIX_FIELD_SIZE = 20;
enum class GameMode { grand_prix, practice };
enum class Difficulty { beginner, standard, expert, master };

/**
 * Exact SNES F-Zero Grand Prix Rank-Out cutoffs from $00:9B1F:
 * At end of Lap 1: must be <= 15th (< 16)
 * At end of Lap 2: must be <= 10th (< 11)
 * At end of Lap 3: must be <= 7th  (< 8)
 * At end of Lap 4: must be <= 5th  (< 6)
 * At end of Lap 5: must be <= 3rd  (< 4) to advance!
 */
inline constexpr std::array<int32_t, 5> LAP_RANK_CUTOFFS{15, 10, 7, 5, 3};

/** createRaceSession: the course's recorded run instead of a rival machine. */
inline constexpr int32_t GHOST_RIVAL = 4;

// Move-only: `player`, `opponents` and the drivers refer into `racers`, whose
// element addresses survive a move but not a copy or a resize.
struct RaceSession {
  GameMode mode;
  Difficulty difficulty;
  const DecodedTrack* track;
  const FZeroRomData* rom;
  std::vector<RacerState> racers;
  std::unordered_map<int32_t, CpuDriver> drivers;  // keyed by racer id
  OpponentPool opponents;
  RacerState* player;
  DetonatedMines detonatedMines;  // replacement tile IDs for this race
  int32_t gridRevs = 0;
  /** Simulation ticks remaining before the last signal of the SPC countdown. */
  int32_t countdownFrames = 0;
  int32_t countdownPhase = 4;  // 4 (lights off, before the first signal), 3, 2, 1, 0 (GO)
  bool raceStarted = false;
  int32_t frameCount = 0;
  bool paused = false;
  /** BS practice: the run being replayed, and the player's own, which replaces it when it is faster. */
  const GhostRun* ghost = nullptr;
  GhostRun recording;
  int32_t raceTicks = 0;  // since the green light, counted for the ghost
  /** Latest frame events (drained by renderer/audio each step) */
  std::vector<RaceEvent> events;
  /** Fixed simulation rate (60 or 50), selected from the cartridge region by default. */
  int32_t tickRateHz = 60;

  RaceSession(GameMode mode, Difficulty difficulty, const DecodedTrack& track, const FZeroRomData& rom,
              std::vector<RacerState> racers, int32_t tickRateHz);
  RaceSession(const RaceSession&) = delete;
  RaceSession& operator=(const RaceSession&) = delete;
  RaceSession(RaceSession&&) = default;
  RaceSession& operator=(RaceSession&&) = default;
};

// tickRateHz defaults to rom.isPal ? 50 : 60. rivalMachine picks the practice rival: 0..3 or GHOST_RIVAL.
RaceSession createRaceSession(const FZeroRomData& rom, int32_t trackIndex, int32_t playerMachineIndex, GameMode mode,
                              Difficulty difficulty, std::optional<int32_t> tickRateHz = std::nullopt,
                              bool practiceRival = true, std::optional<int32_t> rivalMachine = std::nullopt);

/** Step entire race simulation by 1 deterministic SNES tick. Returns (a copy of) session.events. */
std::vector<RaceEvent> stepRaceSession(RaceSession& session, const PlayerInput& playerInput);

std::vector<RaceEvent> resolveCarCollisionsForTest(RaceSession& session);

}  // namespace fnero
