// The player's machine (engine/fzero_physics.h) and the start of a race.
#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <vector>

#include "engine/fzero_physics.h"
#include "engine/fzero_race.h"
#include "rom/fzero_rom_parser.h"
#include "test_rom.h"

using namespace fnero;

namespace {
const FZeroRomData& rom() {
  static const FZeroRomData data = parseFZeroRom(testRomBytes());
  return data;
}

const PlayerInput IDLE_INPUT{};

PlayerInput withGas(PlayerInput input = IDLE_INPUT) {
  input.gas = true;
  return input;
}
}  // namespace

TEST_CASE("matches authentic SNES quadratic speedometer km/h readouts") {
  CHECK(speedToKmh(0) == 0);
  CHECK(speedToKmh(0x0880) == 438);  // Golden Fox
  CHECK(speedToKmh(0x08c0) == 458);  // Blue Falcon
  CHECK(speedToKmh(0x08d0) == 463);  // Wild Goose
  CHECK(speedToKmh(0x0900) == 478);  // Fire Stingray
  CHECK(speedToKmh(0x0e00) == 962);  // Dash Plate
}

TEST_CASE("matches the PAL standing start and overspeed cycle of every machine") {
  // Machine, speed on ticks 60 and 1150, first tick at the limit, peak speed
  const std::array<std::array<int, 5>, 4> cases{{
      {0, 960, 2231, 1128, 2241},
      {1, 912, 2232, 1246, 2257},
      {2, 1346, 2159, 705, 2177},
      {3, 864, 2064, 2110, 2304},
  }};
  for (const auto& [id, early, late, first, peak] : cases) {
    CAPTURE(id);
    RaceSession s = createRaceSession(rom(), 0, id, GameMode::practice, Difficulty::standard, 50, false);
    RacerState& p = *s.player;
    p.heading = p.moveAngle = 0x3000;
    int firstHit = 0, fastest = 0;
    for (int tick = 1; tick <= 2250; tick++) {
      p.x = 2160;
      p.y = 377;
      std::vector<RaceEvent> events;
      stepPlayerPhysics(p, withGas(), rom(), *s.track, s.detonatedMines, events, 1.0 / 50);
      if (tick == 60) CHECK(p.speed == early);
      if (tick == 1150) CHECK(p.speed == late);
      if (!firstHit && p.speed >= rom().machines[id].topSpeed) firstHit = tick;
      fastest = std::max(fastest, p.speed);
    }
    CHECK(firstHit == first);
    CHECK(fastest == peak);
  }
}

TEST_CASE("applies grid revs after a number of ticks of throttle") {
  const std::array<std::array<int, 2>, 3> cases{{{0, 0}, {10, 0x200}, {172, 0x700}}};
  for (const auto& [ticks, speed] : cases) {
    CAPTURE(ticks);
    RaceSession s = createRaceSession(rom(), 0, 0, GameMode::practice, Difficulty::standard, 50, false);
    const double startX = s.player->x, startY = s.player->y;
    while (!s.raceStarted) {
      PlayerInput input = IDLE_INPUT;
      input.gas = s.countdownFrames <= ticks;
      stepRaceSession(s, input);
    }
    CHECK(s.player->x == startX);
    CHECK(s.player->y == startY);
    CHECK(s.player->speed == speed);
    if (speed == 0x700) {
      for (int i = 0; i < 41; i++) stepRaceSession(s, withGas());
      CHECK(s.player->speed == 480);
      stepRaceSession(s, withGas());
      CHECK(s.player->speed > 480);
    }
  }
}

TEST_CASE("supports S-Jet boost exceeding normal top speed and Pit Zone energy recharge") {
  RaceSession s = createRaceSession(rom(), 0, 0, GameMode::practice, Difficulty::standard, 60, false);
  s.raceStarted = true;
  s.player->boostCharges = 1;
  s.player->speed = 0x08c0;
  s.player->x = s.track->startX;
  s.player->y = s.track->startY;

  PlayerInput input = withGas();
  input.boost = true;
  const std::vector<RaceEvent> events = stepRaceSession(s, input);
  CHECK(std::any_of(events.begin(), events.end(),
                    [](const RaceEvent& e) { return e.type == RaceEventType::boost_start; }));
  CHECK(s.player->boostCharges == 0);
  CHECK(s.player->boostTimer == 256);
  CHECK(s.player->speed > 0x08c0);

  // Golden Fox recharges 4x faster than Wild Goose in Pit Zone
  CHECK(rom().machines[2].pitRechargeRate == rom().machines[1].pitRechargeRate * 4);
  CHECK(s.player->energy == MAX_ENERGY);
}

TEST_CASE("launches airborne off jump plates with glide (Down) extending airtime over dive (Up)") {
  const DecodedTrack& track = rom().decodeTrack(0);
  // Find a jump plate tile on Mute City I
  int jumpX = 0;
  int jumpY = 0;
  for (int ty = 0; ty < 512; ty++) {
    for (int tx = 0; tx < 1024; tx++) {
      const int t = track.tiles[ty * 1024 + tx];
      if (t >= 0xba && t <= 0xbf) {
        jumpX = tx * 8 + 4;
        jumpY = ty * 8 + 4;
        break;
      }
    }
    if (jumpX) break;
  }
  CHECK(jumpX > 0);

  const auto measureAirFrames = [&](bool glide, bool dive) {
    RaceSession s = createRaceSession(rom(), 0, 0, GameMode::practice, Difficulty::standard, 60, false);
    s.raceStarted = true;
    s.player->x = jumpX;
    s.player->y = jumpY;
    s.player->speed = 0x0880;
    int frames = 0;
    PlayerInput input = withGas();
    input.airGlide = glide;
    input.airDive = dive;
    for (int i = 0; i < 120; i++) {
      std::vector<RaceEvent> events;
      stepPlayerPhysics(*s.player, input, rom(), track, s.detonatedMines, events, 1.0 / 60);
      // Keep over road so landing doesn't hit void during test
      s.player->x = track.startX;
      s.player->y = track.startY;
      if (s.player->airborne) frames++;
      else if (frames > 0) break;
    }
    return frames;
  };

  const int glideFrames = measureAirFrames(true, false);
  const int neutralFrames = measureAirFrames(false, false);
  const int diveFrames = measureAirFrames(false, true);
  CHECK(glideFrames > neutralFrames);
  CHECK(neutralFrames > diveFrames);
}

TEST_CASE("starts Grand Prix with the three rivals and one trailing bumper on every course") {
  for (int t = 0; t < 15; t++) {
    CAPTURE(t);
    RaceSession s = createRaceSession(rom(), t, 0, GameMode::grand_prix, Difficulty::standard, 60);
    CHECK(s.racers.size() == 5);
    CHECK(std::count_if(s.racers.begin(), s.racers.end(), [](const RacerState& r) { return r.isHeroRival; }) == 3);
    CHECK(s.racers[4].x == s.track->startX - 352);
    CHECK(s.racers[4].y == s.track->startY);
    s.raceStarted = true;
    for (int f = 0; f < 30; f++) stepRaceSession(s, withGas());
    CHECK(std::isfinite(s.player->x));
    CHECK(std::isfinite(s.player->y));
    CHECK(s.player->speed > 0);
  }
}
