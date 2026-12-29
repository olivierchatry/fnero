// The CPU machines (engine/cpu_driver.h, engine/opponent_pool.h) against recordings of the cartridge.
#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <vector>

#include "engine/fzero_physics.h"
#include "engine/fzero_race.h"
#include "js_digest.h"
#include "rom/fzero_rom_parser.h"
#include "test_rom.h"

using namespace fnero;

namespace {
const FZeroRomData& rom() {
  static const FZeroRomData data = parseFZeroRom(testRomBytes());
  return data;
}

const PlayerInput idle{};
}  // namespace

// PAL Snes9x, Beginner, Mute City I, Falcon. Hold throttle starting on
// the grid. $0B00 bit 2 marks a slot awaiting an offscreen spawn.
// Compare all four slots for 900 ticks, without player position overrides.
TEST_CASE("matches PAL slot identities, gates, positions, speeds, headings and standings across recycling") {
  RaceSession s = createRaceSession(rom(), 0, 0, GameMode::grand_prix, Difficulty::beginner);
  PlayerInput input = idle;
  input.gas = true;
  while (!s.raceStarted) stepRaceSession(s, input);
  std::vector<RacerState*> slots;
  for (RacerState& r : s.racers) {
    if (!r.isPlayer) slots.push_back(&r);
  }
  const int n = static_cast<int>(s.track->checkpoints.size());
  jsdigest::JsonArray frames;
  std::vector<std::array<int, 5>> placements;
  for (int tick = 1; tick <= 900; tick++) {
    stepRaceSession(s, input);
    jsdigest::JsonArray row;
    row.num(s.player->rank);
    for (size_t i = 0; i < slots.size(); i++) {
      const RacerState& r = *slots[i];
      const int gate = (r.checkpointIndex + 1) % n;
      if (r.aiPending) placements.push_back({tick, int(i) + 1, gate, r.machineIndex, s.player->rank});
      row.raw(jsdigest::JsonArray()
                  .num(gate).num(r.x).num(r.y).num(r.speed).num(r.heading).num(r.moveAngle).num(r.machineIndex)
                  .num(r.isHeroRival ? 0 : r.machineIndex + 1).num(r.aiPending ? 1 : 0)
                  .str());
    }
    frames.raw(row.str());
  }
  const std::vector<std::array<int, 5>> expectedPlacements{
      {589, 1, 7, 1, 4}, {659, 2, 7, 0, 5}, {765, 3, 7, 1, 6}, {875, 4, 7, 0, 7},
      {877, 3, 11, 1, 7}, {878, 3, 10, 1, 7},
  };
  CHECK(placements == expectedPlacements);
  CHECK(jsdigest::digest16(frames.str()) == "916c4fa58fbae79d");
  CHECK(s.opponents.leadersAway() == 4);

  // Now move the player south at 16 pixels per tick in both versions.
  // The most recent displaced bumper returns first, then Fire Stingray.
  struct Return {
    int tick, slot, gate;
    std::string name;
    int rank;
    bool operator==(const Return&) const = default;
  };
  std::vector<Return> returns;
  for (int tick = 901; tick <= 980; tick++) {
    const int before = s.opponents.leadersAway();
    s.player->x = 6208;
    s.player->y = 1350 + (tick - 901) * 16;
    s.player->heading = 0x6000;
    s.player->moveAngle = 0x6000;
    s.player->energy = 2048;
    stepRaceSession(s, input);
    if (s.opponents.leadersAway() < before) {
      const auto it = std::find_if(slots.begin(), slots.end(), [](const RacerState* r) { return r->aiPending; });
      REQUIRE(it != slots.end());
      const RacerState& r = **it;
      returns.push_back({tick, int(it - slots.begin()) + 1, r.checkpointIndex + 1, r.name, s.player->rank});
    }
  }
  const std::vector<Return> expectedReturns{{935, 4, 19, "BUMPER", 6}, {977, 3, 24, "FIRE STINGRAY", 5}};
  CHECK(returns == expectedReturns);
  CHECK(slots[2]->aiPending == false);
  CHECK(slots[2]->paletteIndex == 7);
}

TEST_CASE("ranks out at 20th place even before the end of the lap") {
  RaceSession s = createRaceSession(rom(), 0, 0, GameMode::grand_prix, Difficulty::beginner);
  PlayerInput gasInput = idle;
  gasInput.gas = true;
  while (!s.raceStarted) stepRaceSession(s, gasInput);
  for (int i = 0; i < 5000 && !s.player->rankedOut; i++) stepRaceSession(s, idle);
  CHECK(s.player->lap == 1);
  CHECK(s.player->rank == 20);
  CHECK(s.player->rankedOut == true);
}

TEST_CASE("ignores a slot being placed even if it temporarily overlaps the player") {
  RaceSession s = createRaceSession(rom(), 0, 0, GameMode::grand_prix, Difficulty::beginner);
  RacerState& r = s.racers[0];
  r.x = s.player->x + 2;
  r.y = s.player->y;
  r.aiPending = true;
  CHECK(resolveCarCollisionsForTest(s).size() == 0);
  r.aiPending = false;
  const std::vector<RaceEvent> events = resolveCarCollisionsForTest(s);
  CHECK(std::any_of(events.begin(), events.end(),
                    [](const RaceEvent& e) { return e.type == RaceEventType::car_bump; }));
}

TEST_CASE("recycles four slots through five laps at every course") {
  for (const TrackMetadata& meta : rom().trackList) {
    const int index = meta.index;
    CAPTURE(meta.name);
    RaceSession s = createRaceSession(rom(), index, 0, GameMode::grand_prix, Difficulty::standard);
    std::vector<RacerState*> rivals;
    for (RacerState& r : s.racers) {
      if (!r.isPlayer) rivals.push_back(&r);
    }
    CHECK(rivals.size() == 4);
    while (!s.raceStarted) stepRaceSession(s, idle);
    RacerState& p = *s.player;
    const auto& gates = s.track->checkpoints;
    const int n = static_cast<int>(gates.size());
    int maxLapped = 0, waiting = 0, maxWaiting = 0, maxLeaders = 0;
    std::vector<int> railTicks(s.racers.size(), 0);
    // Give the pool a repeatable player path on every course. Lose ground at
    // the start, catch the leaders, then overtake slower traffic on later laps.
    for (int k = 0; k < n * 5; k++) {
      const int gate = k % n;
      const Checkpoint& a = gates[(gate + n - 1) % n];
      const Checkpoint& b = gates[gate];
      const int dx = b.x - a.x, dy = b.y - a.y;
      const int ticks = std::max(2, static_cast<int>(jsRound(jsHypot(dx, dy) / (k < 12 ? 4 : 9))));
      p.heading = p.moveAngle = vectorToFZeroAngle(dx, dy);
      p.lap = 1 + k / n;
      p.checkpointIndex = (gate + n - 1) % n;
      p.lastPassedHalfway = gate >= n / 2.0;
      for (int i = 0; i < ticks; i++) {
        p.x = a.x + dx * (double(i) / ticks);
        p.y = a.y + dy * (double(i) / ticks);
        std::vector<RaceEvent> events;
        s.opponents.step(s, events, 1.0 / 50);
        int staged = 0, lapped = 0;
        for (RacerState* rp : rivals) {
          RacerState& r = *rp;
          if (r.aiLapped) lapped++;
          if (r.aiPending) {
            staged++;
            railTicks[r.id] = 0;
            continue;
          }
          if (r.airborne && r.airFrames < 120) {
            railTicks[r.id] = 0;
            continue;
          }
          const SurfaceType surface = sampleTrackSurface(*s.track, s.detonatedMines, r.x, r.y).surface;
          // The cartridge allows a CPU to enter the scrape band. The
          // next tick must process that contact and the ship must recover.
          REQUIRE_MESSAGE(!(railTicks[r.id] && !r.wallContact), "Unprocessed CPU rail contact");
          const bool rail = surface == SurfaceType::rail_inner || surface == SurfaceType::rail_outer;
          railTicks[r.id] = rail ? railTicks[r.id] + 1 : 0;
          const bool isVoid = surface == SurfaceType::void_ || surface == SurfaceType::drop_void;
          REQUIRE_MESSAGE(!(r.airborne || !(r.x >= 0 && r.x < 8192 && r.y >= 0 && r.y < 4096) || isVoid ||
                            railTicks[r.id] >= s.tickRateHz),
                          "Slot " << r.id << " near gate " << gate << " on " << static_cast<int>(surface));
        }
        REQUIRE_MESSAGE(staged <= 1, "Multiple placement searches");
        waiting = staged ? waiting + 1 : 0;
        maxWaiting = std::max(maxWaiting, waiting);
        maxLapped = std::max(maxLapped, lapped);
        maxLeaders = std::max(maxLeaders, s.opponents.leadersAway());
      }
    }
    CHECK(maxWaiting < n);
    CHECK(maxLeaders > 0);
    CHECK(s.opponents.leadersAway() == 0);
    CHECK(maxLapped == 2);
    CHECK(s.drivers.size() == 4);
    CHECK(s.racers.size() == 5);
  }
}

// The renderer lights a CPU machine's racing plume from
// its driver's throttle, because only the player's physics writes RacerState::throttleHeld.
TEST_CASE("CPU drivers report their throttle while racing") {
  RaceSession s = createRaceSession(rom(), 0, 0, GameMode::grand_prix, Difficulty::standard);
  PlayerInput input = idle;
  input.gas = true;
  for (int tick = 0; tick < 600; tick++) stepRaceSession(s, input);
  REQUIRE(s.raceStarted);
  int racing = 0, accelerating = 0;
  for (const RacerState& r : s.racers) {
    if (r.isPlayer || r.aiPending || r.exploded) continue;
    CHECK_FALSE(r.throttleHeld);  // the bug: never written for CPU machines
    racing++;
    if (s.drivers.at(r.id).accelerating()) accelerating++;
  }
  CHECK(racing > 0);
  CHECK(accelerating > 0);
}

// $03:8845 runs Master on the Expert tables but sets $0F3D, which lifts the
// top CPU setting to $0900 ($00:E4A6, $E504). Expert traffic tops out at $0820.
TEST_CASE("Master CPU machines outrun Expert ones") {
  const auto fastest = [](Difficulty difficulty) {
    RaceSession s = createRaceSession(rom(), 0, 0, GameMode::grand_prix, difficulty);
    int32_t top = 0;
    for (int tick = 0; tick < 3000; tick++) {
      stepRaceSession(s, idle);
      for (const RacerState& r : s.racers)
        if (!r.isPlayer && !r.aiPending && !r.isHeroRival && r.surface != SurfaceType::dash) top = std::max(top, r.speed);
    }
    return top;
  };
  const int32_t expert = fastest(Difficulty::expert), master = fastest(Difficulty::master);
  MESSAGE("top traffic speed expert ", expert, " master ", master);
  CHECK(master > expert);
}
