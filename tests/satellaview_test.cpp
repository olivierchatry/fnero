// BS F-Zero Grand Prix 2, the Satellaview game. Skipped without its ROM (env FNERO_BS_ROM, else rom/).
#include <doctest/doctest.h>

#include <array>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "audio/spc_player.h"
#include "engine/fzero_physics.h"
#include "engine/fzero_race.h"
#include "js_digest.h"
#include "rom/fzero_rom_parser.h"
#include "rom/machine_hulls.h"
#include "ui/snes_menu.h"

using namespace fnero;

namespace {

const std::vector<uint8_t>& bsBytes() {
  static const std::vector<uint8_t> bytes = [] {
    const char* env = std::getenv("FNERO_BS_ROM");
    const std::string path =
        env ? env : (std::filesystem::path(FNERO_DEFAULT_ROM).parent_path() / "BS F-Zero Grand Prix 2.smc").string();
    return std::filesystem::exists(path) ? readRomFile(path) : std::vector<uint8_t>();
  }();
  return bytes;
}

const FZeroRomData& bs() {
  static const FZeroRomData rom = parseFZeroRom(bsBytes());
  return rom;
}

#define NEEDS_BS_ROM() \
  if (bsBytes().empty()) { MESSAGE("no BS F-Zero ROM: skipped"); return; }

int hundredths(double sec) { return int(sec * 100 + 1e-6); }

// The pad of a driver that aims two checkpoints ahead.
PlayerInput chase(const RacerState& p, const DecodedTrack& track) {
  const Checkpoint& g = track.checkpoints[size_t(p.checkpointIndex + 2) % track.checkpoints.size()];
  const double d = signedAngleDiff16(vectorToFZeroAngle(g.x - p.x, g.y - p.y), p.heading);
  PlayerInput in;
  in.left = d < -0x300, in.right = d > 0x300;
  in.bankLeft = d < -0x1800, in.bankRight = d > 0x1800;
  in.brake = std::abs(d) > 0x2800 && p.speed > 0x600;
  in.gas = !in.brake;
  in.airGlide = p.airborne;
  return in;
}

}  // namespace

TEST_CASE("satellaview: reads the machines, courses and ghosts of the BS cartridge") {
  NEEDS_BS_ROM();
  const FZeroRomData& rom = bs();
  CHECK(rom.satellaview);
  CHECK_FALSE(rom.isPal);
  REQUIRE(rom.trackList.size() == 5);
  const std::array<int, 5> gates{59, 60, 75, 78, 68};
  const std::array<double, 5> times{120.33, 128.79, 126.48, 122.76, 101.71};
  const std::array<int, 5> drivers{2, 1, 3, 1, 0};
  for (int t = 0; t < 5; t++) {
    CAPTURE(t);
    const DecodedTrack& track = rom.decodeTrack(t);
    CHECK(int(track.checkpoints.size()) == gates[size_t(t)]);
    CHECK(track.backdrop);
    // The last gate closes the circuit at the start line.
    CHECK(std::hypot(track.checkpoints.back().x - track.startX, track.checkpoints.back().y - track.startY) < 600);
    const GhostRun& ghost = rom.ghosts[size_t(t)];
    CHECK(ghost.timeSec == doctest::Approx(times[size_t(t)]));
    CHECK(ghost.machine == drivers[size_t(t)]);
    // One record for every two frames of 1.5 hundredths.
    CHECK(std::abs(ghost.records.size() * 0.03 - ghost.timeSec) < 0.05);
    CHECK_NOTHROW(readSoundProgram(rom.rawRom, &track.meta));
  }
  CHECK_THROWS(rom.decodeTrack(5));
  CHECK(rom.machines[2].name == "LUNA BOMBER");
  CHECK(VENUE_NAMES[size_t(rom.trackList[2].venueId)] == "Sand Ocean");
  CHECK(VENUE_NAMES[size_t(rom.trackList[4].venueId)] == "Sand Ocean");
}

TEST_CASE("satellaview: accepts the dumps with a blank title or another region") {
  NEEDS_BS_ROM();
  std::vector<uint8_t> dump = bsBytes();
  std::fill(dump.begin() + 0x7fc0, dump.begin() + 0x7fd5, uint8_t(0));
  dump[0x7fd9] = 2;
  const FZeroRomData rom = parseFZeroRom(dump);
  CHECK(rom.satellaview);
  CHECK_FALSE(rom.isPal);
  CHECK(rom.trackList.size() == 5);
  dump.resize(0x80000);  // the program without its recorded runs
  CHECK(parseFZeroRom(dump).ghosts[0].records.empty());
  dump = bsBytes();
  dump[0x80000 + 0xfefc + 3] = 9;  // a ghost in a machine that does not exist
  CHECK_THROWS_AS(parseFZeroRom(dump), std::runtime_error);
}

// Recorded from the BS cartridge in Snes9x: practice without a rival, one S-Jet, clock $51 at 187, and the
// pad of chase() for 450 frames. $B20, $D60, $BD0, $BE0, $B70.80, $B90.A0, $C9, $C8, $D20,
// $CC0 | ($D50 & 12), $CD0, $D5, $D7. Rows are courses, columns machines.
TEST_CASE("satellaview: drives every machine on every course as the cartridge does") {
  NEEDS_BS_ROM();
  const std::array<std::array<const char*, 4>, 5> expected = {{
      {"ff33090a28ea4569", "1282bc227e5aa1b4", "a019dbbc96fc9928", "5b89dfe433c799ce"},
      {"441589d40bcfd97a", "68c0314d58939a6d", "6fcfbb32527c2462", "aaef59eee7d8703f"},
      {"ee753310b03817d1", "f7291efb70eaf79f", "654ebee2837297a5", "cb5bcece1d80412f"},
      {"bba9e6eec3f132cc", "c332d39893f344e7", "6a5c5d01a4ca7461", "0e3195553600f7d6"},
      {"dd9399a3234f4c31", "4a42887acb63af27", "1e131d851e31f3eb", "a2f33f020ea95b0a"},
  }};
  for (int t = 0; t < 5; t++) {
    for (int id = 0; id < 4; id++) {
      CAPTURE(t);
      CAPTURE(id);
      RaceSession s = createRaceSession(bs(), t, id, GameMode::practice, Difficulty::standard, std::nullopt, false);
      RacerState& p = *s.player;
      p.boostCharges = 1;
      p.course.clock = 187;
      jsdigest::JsonArray frames;
      for (int f = 0; f < 450; f++) {
        std::vector<RaceEvent> events;
        stepPlayerPhysics(p, chase(p, *s.track), bs(), *s.track, s.detonatedMines, events, 0.015);
        frames.raw(jsdigest::JsonArray()
                       .num(p.speed).num(p.speedFrac).num(p.heading).num(p.moveAngle).num(p.x).num(p.y)
                       .num(toInt32(p.energy) & 0xffff).num(p.invulnFrames).num(p.wallStunFrames).num(p.wallContact)
                       .num(p.tileId).num(p.steerAccum & 0xffff).num(p.steerRamp)
                       .str());
      }
      CHECK(jsdigest::digest16(frames.str()) == expected[size_t(t)][size_t(id)]);
    }
  }
}

// Recorded from the opening grids: distance behind the line and lane, by machine.
TEST_CASE("satellaview: lines up the Grand Prix grid of the cartridge") {
  NEEDS_BS_ROM();
  struct Grid {
    int back, lane;
  };
  const Grid grids[4][4] = {{{44, 16}, {50, 48}, {20, -48}, {34, -16}},
                            {{50, 16}, {58, 48}, {24, -48}, {40, -16}},
                            {{32, 16}, {40, 48}, {18, -48}, {26, -16}},
                            {{36, 16}, {40, 48}, {20, -48}, {30, -16}}};
  const int rivals[4][3] = {{1, 3, 2}, {0, 3, 2}, {1, 0, 3}, {1, 0, 2}};
  for (int id = 0; id < 4; id++) {
    CAPTURE(id);
    const RaceSession s = createRaceSession(bs(), 0, id, GameMode::grand_prix, Difficulty::beginner);
    CHECK(s.tickRateHz == 60);
    for (int slot = 0; slot < 4; slot++) {
      const RacerState& r = s.racers[size_t(slot)];
      if (slot < 3) CHECK(r.machineIndex == rivals[id][slot]);
      CHECK(s.track->startX - r.x == grids[id][r.machineIndex].back);
      CHECK(r.y - s.track->startY == grids[id][r.machineIndex].lane);
    }
  }
}

TEST_CASE("satellaview: the ghost replays the cartridge's run and sets the time to beat") {
  NEEDS_BS_ROM();
  RaceSession s = createRaceSession(bs(), 0, 0, GameMode::practice, Difficulty::standard, std::nullopt, true, GHOST_RIVAL);
  REQUIRE(s.ghost);
  REQUIRE(s.racers.size() == 2);
  const RacerState& ghost = s.racers[1];
  CHECK(ghost.isGhost);
  CHECK(ghost.machineIndex == 2);
  CHECK(s.player->y == s.track->startY);  // alone in the middle of the road
  const auto& run = s.ghost->records;
  const auto tick = [&] { stepRaceSession(s, {}); };
  while (!s.raceStarted) tick();
  int frame = 0;
  for (; frame < 600; frame++) {
    tick();
    if (frame % 2) continue;
    REQUIRE(ghost.x == run[size_t(frame / 2)].x);
    REQUIRE(ghost.y == run[size_t(frame / 2)].y);
    REQUIRE(ghost.heading == run[size_t(frame / 2)].heading);
  }
  CHECK(hundredths(s.player->raceTime) == 900);
  CHECK(s.player->rank == 1);
  CHECK(s.recording.records.size() == 300);
  while (frame < int(run.size()) * 2) tick(), frame++;
  CHECK(hundredths(s.player->raceTime) == 12033);  // the ghost's own time, on the frame its run ends
  CHECK(s.player->rank == 1);
  tick();
  CHECK(s.player->rank == 2);
  CHECK(ghost.finished);
  s.player->finished = true;  // the clock stops at the line, not after the glide
  const double total = s.player->raceTime;
  tick();
  CHECK(s.player->raceTime == total);
}

TEST_CASE("satellaview: a Grand Prix and a chosen rival run on every course") {
  NEEDS_BS_ROM();
  for (int t = 0; t < 5; t++) {
    CAPTURE(t);
    RaceSession gp = createRaceSession(bs(), t, t % 4, GameMode::grand_prix, Difficulty::master);
    RaceSession duel = createRaceSession(bs(), t, 1, GameMode::practice, Difficulty::standard, std::nullopt, true, t % 4);
    CHECK(duel.racers[1].machineIndex == t % 4);
    CHECK(duel.racers[1].y - duel.track->startY == -16);
    for (int f = 0; f < 3000; f++) {
      stepRaceSession(gp, chase(*gp.player, *gp.track));
      stepRaceSession(duel, chase(*duel.player, *duel.track));
    }
    CHECK(duel.racers[1].lap >= 2);  // the CPU finds its way round
  }
}

TEST_CASE("satellaview: builds a hull of its own for each machine") {
  NEEDS_BS_ROM();
  const std::array<size_t, 4> jets{2, 1, 4, 4};  // the ENGINE UNIT line of the spec windows
  for (int m = 0; m < 4; m++) {
    CAPTURE(m);
    const Hull& hull = machineHull(bs(), 4 + m);
    CHECK(hull.jets.size() == jets[size_t(m)]);
    double side = 0;
    for (const Jet& j : hull.jets) side += j.x;
    CHECK(side == doctest::Approx(0));  // a pair on each side
    CHECK_NOTHROW(machineHullFine(bs(), 4 + m));
  }
}

TEST_CASE("satellaview: the practice menu asks for the car, the rival and the course") {
  using ui::SnesMenu, ui::UiAction;
  SnesMenu menu;
  ui::SnesMenuState s;
  s.satellaview = true;
  bool started = false;
  const auto press = [&](bool ui::SnesMenuInput::* key) {
    ui::SnesMenuInput in;
    in.*key = true;
    std::vector<UiAction> out;
    menu.update(in, s, out);
    for (const UiAction& a : out) {
      if (a.kind == UiAction::tabPractice) s.mode = GameMode::practice;
      if (a.kind == UiAction::tabGp) s.mode = GameMode::grand_prix;
      if (a.kind == UiAction::rival) s.rival = a.value;
      if (a.kind == UiAction::track) s.track = a.value;
      if (a.kind == UiAction::league) s.league = a.value;
      if (a.kind == UiAction::startRace) started = true;
      CHECK(a.kind != UiAction::switchRom);  // there is no other game
    }
  };
  using In = ui::SnesMenuInput;
  press(&In::switchRom);
  press(&In::down);
  press(&In::confirm);
  press(&In::confirm);
  CHECK(menu.screen() == SnesMenu::Screen::spec);
  press(&In::confirm);
  CHECK(menu.screen() == SnesMenu::Screen::rival);
  for (const auto& [key, rival] : std::vector<std::pair<bool In::*, int>>{
           {&In::right, 1}, {&In::down, 3}, {&In::left, 2}, {&In::down, ui::kNoRival}, {&In::left, ui::kNoRival},
           {&In::down, GHOST_RIVAL}, {&In::down, GHOST_RIVAL}, {&In::up, ui::kNoRival}, {&In::up, 2}, {&In::up, 0}, {&In::up, 0}}) {
    press(key);
    CHECK(s.rival == rival);
  }
  press(&In::confirm);
  CHECK(menu.showsTrack());
  press(&In::left);
  CHECK(s.track == 4);
  press(&In::right);
  press(&In::right);
  CHECK(s.track == 1);
  CHECK_FALSE(started);
  press(&In::confirm);
  CHECK(started);

  // Grand Prix: the ACE LEAGUE and the class are the only rows.
  menu.reset();
  for (int i = 0; i < 3; i++) press(&In::confirm);
  CHECK(menu.screen() == SnesMenu::Screen::select);
  for (int i = 0; i < 5; i++) press(&In::down);
  CHECK(s.league == 0);
}
