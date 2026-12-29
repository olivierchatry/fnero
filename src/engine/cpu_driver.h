#pragma once
// Port of src/engine/cpuDriver.ts.
#include <array>
#include <cstdint>
#include <vector>

#include "engine/fzero_physics.h"
#include "rom/fzero_rom_parser.h"

namespace fnero {

struct RaceSession;     // engine/fzero_race.h
enum class Difficulty;  // engine/fzero_race.h

struct Target {
  int32_t x;
  int32_t y;
  int32_t flags;
  int32_t instruction;
  int32_t angle;
};

// $D55B expands the three ROM classes into speed and turn tables. Master
// uses the Expert class too ($03:8845) and sets $0F3D, see selectSettings.
// TS Record<Difficulty, number>; index with classOf(difficulty).
inline constexpr std::array<int32_t, 4> classes{0, 1, 2, 2};  // beginner, standard, expert, master
int32_t classOf(Difficulty difficulty);

bool onRoad(const DecodedTrack& track, double x, double y);

// $E307 selects one of three instruction streams. Bits 7–6 choose a side,
// 3–2 the spacing, 5–4 the steering rate, and 1–0 the speed setting.
Target cpuTarget(const FZeroRomData& rom, const Checkpoint& cp, int32_t line, int32_t offset);

struct Mode7View {
  bool visible;
  int32_t distance;
};

// $DBC2–DCD6 sets bit 3 of $0B01 for opponents in the SNES camera.
// The choice of 3D camera (and screen aspect ratio) must not affect pace.
Mode7View mode7View(const RacerState& r, const RaceSession& session);

class CpuDriver {
 public:
  CpuDriver(const FZeroRomData& rom, const DecodedTrack& track, const RacerState& racer, Difficulty difficulty,
            bool practice = false);

  const Target& target() const { return targets[targetIndex]; }
  // C++ only (render): whether this tick's input holds the throttle, the CPU's throttleHeld.
  bool accelerating() const { return accelerate; }

  // $E273 sets the whole-pixel words, leaving both subpixel words intact.
  // The slot is hidden and cannot collide until $E295 accepts the location.
  void stage(RacerState& r, const RaceSession& session, int32_t gate, const CpuDriver& previous);
  void release(RacerState& r, const RaceSession& session);
  void prepare(RacerState& r, const RaceSession& session, std::vector<RaceEvent>& events, double dt);
  void move(RacerState& r, const RaceSession& session);

  std::vector<Target> targets;  // readonly in TS
  // Absolute gate, including the lap. The start line is gate -1 on the grid.
  int32_t gate = -1;

 private:
  void selectSettings(const RacerState& r, const RaceSession& session, int32_t instruction);
  void bank(RacerState& r, const Target& previous, const Target& goal);
  void avoidGap(RacerState& r, const RaceSession& session, const Target& goal);
  void progress(RacerState& r, std::vector<RaceEvent>& events);

  int32_t carClass;
  bool master;  // $0F3D: Master reuses the Expert tables, flat out ($03:8845)
  bool traffic;
  double gridY;
  bool followLane;
  double gravity = 0;
  bool starting = true;
  int32_t targetIndex;
  int32_t speedLimit = 0x3000;
  int32_t turnRate = 0xff;
  double turn = 0;
  bool straight = false;
  bool accelerate = false;
};

}  // namespace fnero
