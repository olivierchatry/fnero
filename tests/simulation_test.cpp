// Port of the simulation cases of tests/simulation.test.ts.
// The three geometry cases of that suite (lamp posts, track meshing, voxel
// hovercrafts) exercise src/render and are ported with the render modules.
#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <string>
#include <vector>

#include "engine/fzero_physics.h"
#include "engine/fzero_race.h"
#include "js_digest.h"
#include "rom/fzero_rom_parser.h"
#include "test_rom.h"

using namespace fnero;
using jsdigest::closeTo;

namespace {
const FZeroRomData& rom() {
  static const FZeroRomData data = parseFZeroRom(testRomBytes());
  return data;
}

const PlayerInput IDLE{};

struct TilePoint {
  int x, y;
};

std::optional<TilePoint> findTileOfSurface(const DecodedTrack& track, SurfaceType surface) {
  const auto [minTx, maxTx, minTy, maxTy] = track.bounds;
  for (int ty = minTy; ty <= maxTy; ty++) {
    for (int tx = minTx; tx <= maxTx; tx++) {
      if (classifyTile(track.tiles[ty * 1024 + tx]) == surface) return TilePoint{tx * 8 + 4, ty * 8 + 4};
    }
  }
  return std::nullopt;
}

std::vector<RaceEventType> types(const std::vector<RaceEvent>& events) {
  std::vector<RaceEventType> out;
  for (const RaceEvent& e : events) out.push_back(e.type);
  return out;
}

bool has(const std::vector<RaceEvent>& events, RaceEventType type) {
  return std::any_of(events.begin(), events.end(), [&](const RaceEvent& e) { return e.type == type; });
}

const std::vector<RaceEventType> bump{RaceEventType::car_bump};
}  // namespace

TEST_CASE("stops at the combined widths and lengths of the two rendered machines") {
  const double width = 48.0 * 64 / 155;
  // The practice grid pairs the 123x88 Falcon with the 109x88 Fox, both facing east.
  const double reach = width * (123 + 109) / (2 * 88);
  const std::array<std::array<double, 2>, 4> offsets{{{0, width}, {0, -width}, {reach, 0}, {-reach, 0}}};
  for (const auto& [dx, dy] : offsets) {
    CAPTURE(dx);
    CAPTURE(dy);
    RaceSession s = createRaceSession(rom(), 0, 0, GameMode::practice, Difficulty::standard);
    RacerState& p = s.racers[0];
    RacerState& rival = s.racers[1];
    rival.x = p.x + dx * 1.001;
    rival.y = p.y + dy * 1.001;
    CHECK(resolveCarCollisionsForTest(s).size() == 0);
    rival.x = p.x + dx * 0.999;
    rival.y = p.y + dy * 0.999;
    CHECK(types(resolveCarCollisionsForTest(s)) == bump);
    CHECK(closeTo(rival.x - p.x, dx, 6));
    CHECK(closeTo(rival.y - p.y, dy, 6));
    p.invulnFrames = 0;
    CHECK(resolveCarCollisionsForTest(s).size() == 0);
  }
}

TEST_CASE("allows the tapered noses to pass and uses each CPU hull heading during a turn") {
  RaceSession s = createRaceSession(rom(), 0, 0, GameMode::practice, Difficulty::standard);
  RacerState& p = s.racers[0];
  RacerState& rival = s.racers[1];
  rival.x = p.x + 18;
  rival.y = p.y + 18;
  CHECK(resolveCarCollisionsForTest(s).size() == 0);
  rival.x = p.x;
  rival.y = p.y + 22;
  CHECK(resolveCarCollisionsForTest(s).size() == 0);
  rival.visualHeading = 0;  // The Fox nose now faces the broad side of the Falcon.
  CHECK(types(resolveCarCollisionsForTest(s)) == bump);
  CHECK(closeTo(rival.y - p.y, (48.0 * 64 / 155) * (88 + 109) / (2 * 88), 6));
}

TEST_CASE("clears deep overlaps against a rail even during the damage cooldown") {
  RaceSession s = createRaceSession(rom(), 0, 0, GameMode::practice, Difficulty::standard);
  RacerState& p = s.racers[0];
  RacerState& rival = s.racers[1];
  rival.y = 447;  // Last road pixel before the rail at the Mute City I grid.
  p.y = rival.y - 11;
  const double initial = p.energy;
  CHECK(types(resolveCarCollisionsForTest(s)) == bump);
  CHECK(rival.y == 447);
  CHECK(closeTo(rival.y - p.y, 48.0 * 64 / 155, 6));
  p.y += 8;
  CHECK(resolveCarCollisionsForTest(s).size() == 0);
  CHECK(p.energy == initial - rom().machines[0].damageCar);
  CHECK(closeTo(rival.y - p.y, 48.0 * 64 / 155, 6));
}

TEST_CASE("resolves a pack independently of the player camera and skips a ship jumping over it") {
  RaceSession s = createRaceSession(rom(), 0, 0, GameMode::grand_prix, Difficulty::standard);
  RacerState& a = s.racers[0];
  RacerState& b = s.racers[1];
  RacerState& c = s.racers[2];
  int i = 0;
  for (RacerState* r : {&a, &b, &c}) {
    r->x = 2160;
    r->y = 335 + 17 * i++;
  }
  s.player->x = b.x;
  s.player->y = b.y;
  s.player->heading = 0;
  s.player->z = 15;
  s.player->airborne = true;
  CHECK(resolveCarCollisionsForTest(s).size() == 0);
  CHECK(closeTo(b.y - a.y, 48.0 * 64 / 155, 3));
  CHECK(closeTo(c.y - b.y, 48.0 * 64 / 155, 3));
}

TEST_CASE("lets a machine clear the roof of a bumper before it lands") {
  RaceSession s = createRaceSession(rom(), 0, 0, GameMode::practice, Difficulty::standard);
  RacerState& p = s.racers[0];
  RacerState& rival = s.racers[1];
  rival.x = p.x;
  rival.y = p.y + 12;
  rival.paletteIndex = 3;
  rival.aiIsExplosiveBumper = true;
  p.airborne = true;
  p.z = 8;
  CHECK(resolveCarCollisionsForTest(s).size() == 0);
  p.z = 2;
  CHECK(types(resolveCarCollisionsForTest(s)) == std::vector<RaceEventType>{RaceEventType::mine_explode});
  CHECK(closeTo(rival.y - p.y, 48.0 * 64 / 155, 6));
}

TEST_CASE("completes a full lap around Mute City I cleanly in authentic ~25-45s lap time") {
  RaceSession s = createRaceSession(rom(), 0, 0, GameMode::practice, Difficulty::standard, 60, false);
  s.raceStarted = true;
  const auto& cps = s.track->checkpoints;
  const int n = static_cast<int>(cps.size());

  bool completedLap = false;
  for (int f = 0; f < 60 * 50; f++) {
    RacerState& p = *s.player;
    const NearestCheckpoint info = findNearestCheckpoint(cps, p.x, p.y, p.checkpointIndex);
    const Checkpoint& target = cps[(info.index + 2) % n];
    const double desired = vectorToFZeroAngle(target.x - p.x, target.y - p.y);
    const double diff = signedAngleDiff16(desired, p.heading);

    PlayerInput inp = IDLE;
    inp.gas = std::abs(diff) < 0x2000;
    inp.brake = std::abs(diff) > 0x2800 && p.speed > 0x0500;
    inp.left = diff < -0x0280;
    inp.right = diff > 0x0280;
    inp.bankLeft = diff < -0x1200;
    inp.bankRight = diff > 0x1200;
    inp.airGlide = true;
    stepRaceSession(s, inp);
    if (p.lap >= 2) {
      completedLap = true;
      break;
    }
  }

  CHECK(completedLap);
  CHECK(s.player->exploded == false);
  CHECK(s.player->boostCharges == 1);  // earned 1 S-Jet charge for completing Lap 1!
  REQUIRE(!s.player->lapTimes.empty());
  CHECK(s.player->lapTimes[0] > 22);
  CHECK(s.player->lapTimes[0] < 50);
}

TEST_CASE("triggers Dash Plates on Death Wind I, Pit Recharge on Mute City I, and Mine Explosion on Red Canyon I") {
  // 1. Dash Plate on Death Wind I (track 3)
  RaceSession dw = createRaceSession(rom(), 3, 0, GameMode::practice, Difficulty::standard, 60, false);
  const auto dashPt = findTileOfSurface(*dw.track, SurfaceType::dash);
  REQUIRE(dashPt.has_value());
  dw.player->x = dashPt->x;
  dw.player->y = dashPt->y;
  dw.player->speed = 0x0800;
  const NearestCheckpoint cpInfo = findNearestCheckpoint(dw.track->checkpoints, dashPt->x, dashPt->y, 0);
  dw.player->heading = cpInfo.tangentAngle;
  dw.player->moveAngle = cpInfo.tangentAngle;
  std::vector<RaceEvent> dashEvs;
  PlayerInput gasInput = IDLE;
  gasInput.gas = true;
  for (int f = 0; f < 10; f++) {
    stepPlayerPhysics(*dw.player, gasInput, rom(), *dw.track, dw.detonatedMines, dashEvs, 1.0 / 60);
  }
  CHECK(has(dashEvs, RaceEventType::dash_plate));
  CHECK(speedToKmh(dw.player->speed) > 700);

  // 2. Pit Recharge on Mute City I (track 0): Golden Fox heals 4x faster than Wild Goose
  const auto pitPt = findTileOfSurface(rom().decodeTrack(0), SurfaceType::pit);
  REQUIRE(pitPt.has_value());
  RaceSession foxSession = createRaceSession(rom(), 0, 2, GameMode::practice, Difficulty::standard, 60, false);
  RaceSession gooseSession = createRaceSession(rom(), 0, 1, GameMode::practice, Difficulty::standard, 60, false);
  foxSession.player->x = pitPt->x;
  foxSession.player->y = pitPt->y;
  foxSession.player->energy = 600;
  gooseSession.player->x = pitPt->x;
  gooseSession.player->y = pitPt->y;
  gooseSession.player->energy = 600;
  for (int f = 0; f < 65; f++) {
    if (f == 35) CHECK(foxSession.player->energy == 600);
    foxSession.player->x = pitPt->x;
    foxSession.player->y = pitPt->y;
    gooseSession.player->x = pitPt->x;
    gooseSession.player->y = pitPt->y;
    std::vector<RaceEvent> events;
    stepPlayerPhysics(*foxSession.player, IDLE, rom(), *foxSession.track, foxSession.detonatedMines, events,
                      1.0 / 60);
    stepPlayerPhysics(*gooseSession.player, IDLE, rom(), *gooseSession.track, gooseSession.detonatedMines, events,
                      1.0 / 60);
  }
  CHECK(foxSession.player->energy - 600 == 30 * rom().machines[2].pitRechargeRate);
  CHECK(foxSession.player->energy - 600 == (gooseSession.player->energy - 600) * 4);

  // 3. Land Mine on Red Canyon I (track 7)
  RaceSession rc = createRaceSession(rom(), 7, 0, GameMode::practice, Difficulty::standard, 60, false);
  const auto minePt = findTileOfSurface(*rc.track, SurfaceType::mine);
  REQUIRE(minePt.has_value());
  rc.player->x = minePt->x;
  rc.player->y = minePt->y;
  const double prevEnergy = rc.player->energy;
  std::vector<RaceEvent> mineEvs;
  stepPlayerPhysics(*rc.player, gasInput, rom(), *rc.track, rc.detonatedMines, mineEvs, 1.0 / 60);
  CHECK(has(mineEvs, RaceEventType::mine_explode));
  CHECK(rc.player->energy == prevEnergy - rom().machines[0].damageMine);
  CHECK(rc.player->airborne == true);
  CHECK(rc.detonatedMines.size() > 0);
}

// C++-only parity regression (no vitest counterpart). A full Expert Grand Prix on Mute City I
// with an autopilot and periodic S-Jets, hashed like the TS digests: sha256(JSON.stringify(frames)).
// With libm std::hypot instead of jsHypot, a hull separation at tick 6811 differs in the last ulp.
// Expected values were produced once from the original TS engine (since removed) running the same loop:
// createRaceSession(rom, 0, 0, 'grand_prix', 'expert'), 7000 stepRaceSession calls, the same per-racer
// fields.
TEST_CASE("matches the TS engine through a long Mute City I Grand Prix") {
  RaceSession s = createRaceSession(rom(), 0, 0, GameMode::grand_prix, Difficulty::expert);
  s.countdownFrames = 172;  // the TS engine's green light, 3.44 s at 50 Hz; ours follows the cartridge's 3.56 s
  jsdigest::JsonArray frames, prefix;
  int bumps = 0;
  for (int tick = 0; tick < 7000; tick++) {
    if (tick == 6810) prefix = frames;
    const RacerState& p = *s.player;
    const auto& cps = s.track->checkpoints;
    const int n = static_cast<int>(cps.size());
    const NearestCheckpoint info = findNearestCheckpoint(cps, p.x, p.y, p.checkpointIndex);
    const Checkpoint& target = cps[(info.index + 2) % n];
    const double diff = signedAngleDiff16(vectorToFZeroAngle(target.x - p.x, target.y - p.y), p.heading);
    PlayerInput input;
    input.gas = std::abs(diff) < 0x2000;
    input.brake = std::abs(diff) > 0x2800 && p.speed > 0x500;
    input.left = diff < -0x280;
    input.right = diff > 0x280;
    input.bankLeft = diff < -0x1200;
    input.bankRight = diff > 0x1200;
    input.boost = tick % 600 == 300;
    input.airGlide = true;
    for (const RaceEvent& e : stepRaceSession(s, input)) bumps += e.type == RaceEventType::car_bump;
    jsdigest::JsonArray racers;
    for (const RacerState& r : s.racers) {
      racers.raw(jsdigest::JsonArray()
                     .num(r.x).num(r.y).num(r.z).num(r.speed).num(r.heading).num(r.moveAngle).num(r.energy)
                     .num(r.visualHeading).num(r.visualRoll).num(r.rank).num(r.lap).num(r.machineIndex)
                     .num(r.aiPending ? 1 : 0).num(r.exploded ? 1 : 0)
                     .str());
    }
    frames.raw(racers.str());
  }
  CHECK(jsdigest::digest16(prefix.str()) == "196f8d3ab5b4f038");  // ticks 1..6810
  CHECK(jsdigest::digest16(frames.str()) == "316786869738aed6");  // ticks 1..7000
  CHECK(bumps == 28);
  CHECK(s.player->lap == 4);
  CHECK(s.player->rank == 6);
}

// Each hazard destroys a racing machine; after the finish line the autopilot must survive it, or the
// result screen turns a win into a crash.
TEST_CASE("nothing destroys the player after the finish line") {
  for (const bool finished : {false, true}) {
    CAPTURE(finished);
    // A rival, with the power bar almost empty.
    RaceSession hit = createRaceSession(rom(), 0, 0, GameMode::practice, Difficulty::standard);
    hit.player->finished = finished;
    hit.player->energy = 1;
    hit.racers[1].x = hit.player->x;
    hit.racers[1].y = hit.player->y + 12;
    CHECK(has(resolveCarCollisionsForTest(hit), RaceEventType::car_bump));
    CHECK(hit.player->exploded == !finished);

    // A mine on Red Canyon I.
    RaceSession mine = createRaceSession(rom(), 7, 0, GameMode::practice, Difficulty::standard, 50, false);
    const auto minePt = findTileOfSurface(*mine.track, SurfaceType::mine);
    REQUIRE(minePt.has_value());
    mine.player->finished = finished;
    mine.player->energy = 1;
    mine.player->x = minePt->x;
    mine.player->y = minePt->y;
    std::vector<RaceEvent> events;
    stepPlayerPhysics(*mine.player, IDLE, rom(), *mine.track, mine.detonatedMines, events, 1.0 / 50);
    CHECK(has(events, RaceEventType::mine_explode));
    CHECK(mine.player->exploded == !finished);

    // A jump that comes down short: the finished machine lands and keeps rolling.
    RaceSession fall = createRaceSession(rom(), 6, 3, GameMode::practice, Difficulty::standard, 50, false);
    const auto voidPt = findTileOfSurface(*fall.track, SurfaceType::void_);
    REQUIRE(voidPt.has_value());
    RacerState& p = *fall.player;
    p.finished = finished;
    p.x = voidPt->x;
    p.y = voidPt->y;
    p.speed = 0x180;
    p.airborne = true;
    p.z = 0.5;
    p.vz = -0x120;
    stepPlayerPhysics(p, IDLE, rom(), *fall.track, fall.detonatedMines, events, 1.0 / 50);
    CHECK(p.exploded == !finished);
    CHECK(p.airborne == !finished);
  }
}

TEST_CASE("supports L/R shoulder crab-strafe and prevents guardrail wall tunneling at top speed") {
  RaceSession s = createRaceSession(rom(), 0, 0, GameMode::practice, Difficulty::standard, 60, false);
  s.player->x = s.track->startX;
  s.player->y = s.track->startY;
  s.player->speed = 0x08c0;
  const double origHeading = s.player->heading;
  const double origMove = s.player->moveAngle;

  std::vector<RaceEvent> events;
  PlayerInput strafe = IDLE;
  strafe.gas = true;
  strafe.bankRight = true;
  stepPlayerPhysics(*s.player, strafe, rom(), *s.track, s.detonatedMines, events, 1.0 / 60);
  CHECK(s.player->heading == origHeading);
  CHECK(signedAngleDiff16(s.player->moveAngle, origMove) > 0);

  // Slam hard toward North guardrail for 40 frames at high speed -> must stay bounded, never tunnel to void!
  s.player->heading = 0x1000;
  s.player->moveAngle = 0x1000;
  PlayerInput gasInput = IDLE;
  gasInput.gas = true;
  for (int f = 0; f < 40; f++) {
    stepPlayerPhysics(*s.player, gasInput, rom(), *s.track, s.detonatedMines, events, 1.0 / 60);
  }
  CHECK(s.player->surface != SurfaceType::void_);
  CHECK(s.player->energy < 2048);  // took guardrail scrape/slam damage
}
