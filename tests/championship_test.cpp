// C++-only tests (no vitest counterpart): the main.ts game-flow logic ported to game/championship.h.
#include <doctest/doctest.h>


#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

#include "game/championship.h"
#include "test_rom.h"

using namespace fnero;

namespace {
const FZeroRomData& rom() {
  static const FZeroRomData r = parseFZeroRom(testRomBytes());
  return r;
}
RacerState finisher(int32_t rank) {
  RacerState p;
  p.rank = rank;
  p.finished = true;
  p.raceTime = 125.5;
  p.bestLapTime = 24.25;
  p.lapTimes = {25.1, 24.9, 24.25, 25.0, 26.25};
  return p;
}
}  // namespace

TEST_CASE("formats race times and ordinals like main.ts") {
  CHECK(formatTime(std::nullopt) == "--'--\"--");
  CHECK(formatTime(std::numeric_limits<double>::infinity()) == "--'--\"--");
  CHECK(formatTime(0) == "0'00\"00");
  CHECK(formatTime(83.456) == "1'23\"45");
  CHECK(formatTime(600.999) == "10'00\"99");
  CHECK(std::string(ordinalSuffix(1)) == "ST");
  CHECK(std::string(ordinalSuffix(2)) == "ND");
  CHECK(std::string(ordinalSuffix(3)) == "RD");
  CHECK(std::string(ordinalSuffix(4)) == "TH");
  CHECK(std::string(ordinalSuffix(11)) == "TH");
  CHECK(std::string(ordinalSuffix(12)) == "TH");
  CHECK(std::string(ordinalSuffix(21)) == "ST");
  // Number.prototype.toFixed: ties on the exact binary value round up, others to nearest.
  CHECK(jsToFixed(1.0625, 3) == "1.063");
  CHECK(jsToFixed(83.4564, 3) == "83.456");
  CHECK(jsToFixed(1.0005, 3) == "1.000");  // 1.0005 is 1.000499999... in binary
  CHECK(jsToFixed(9.9996, 3) == "10.000");
  CHECK(jsToFixed(-0.0001, 3) == "-0.000");
}

TEST_CASE("persists the best lap per track and keeps only faster ones") {
  const std::string path = (std::filesystem::temp_directory_path() / "fnero_best_laps_test.txt").string();
  std::remove(path.c_str());
  {
    BestLapStore store(path);
    CHECK_FALSE(store.load(3).has_value());
    store.saveIfFaster(3, std::nullopt);  // null lap: nothing saved
    CHECK_FALSE(store.load(3).has_value());
    store.saveIfFaster(3, 31.23456);
    store.saveIfFaster(3, 32.0);  // slower: ignored
    store.saveIfFaster(7, 40.5);
    CHECK(store.load(3) == doctest::Approx(31.235));  // stored as toFixed(3)
  }
  {
    BestLapStore reopened(path);
    CHECK(reopened.load(3) == doctest::Approx(31.235));
    CHECK(reopened.load(7) == doctest::Approx(40.5));
    reopened.saveIfFaster(3, 30.0);
    CHECK(reopened.load(3) == doctest::Approx(30.0));
  }
  std::ifstream in(path);
  std::string all((std::istreambuf_iterator<char>(in)), {});
  CHECK(all.find("fnero_best_lap_t3=30.000") != std::string::npos);
  CHECK(all.find("fnero_best_lap_t7=40.500") != std::string::npos);
  {  // corrupt values read as missing (parseFloat -> NaN -> null)
    std::ofstream bad(path, std::ios::trunc);
    bad << "fnero_best_lap_t3=abc\nfnero_best_lap_t4=\ngarbage\n";
  }
  BestLapStore corrupt(path);
  CHECK_FALSE(corrupt.load(3).has_value());
  CHECK_FALSE(corrupt.load(4).has_value());
  std::remove(path.c_str());
}

TEST_CASE("a failed best-lap save keeps the previous file and value") {
  namespace fs = std::filesystem;
  const std::string path = (fs::temp_directory_path() / "fnero_best_laps_fail_test.txt").string();
  fs::remove_all(path + ".tmp");
  std::remove(path.c_str());
  {
    BestLapStore store(path);
    store.saveIfFaster(2, 45.0);
  }
  auto contents = [&] {
    std::ifstream in(path);
    return std::string((std::istreambuf_iterator<char>(in)), {});
  };
  const std::string before = contents();
  CHECK(before == "fnero_best_lap_t2=45.000\n");
  fs::create_directory(path + ".tmp");  // the temp file cannot be created: the write fails
  BestLapStore store(path);
  store.saveIfFaster(2, 40.0);
  CHECK(store.load(2) == doctest::Approx(45.0));  // like a setItem that threw
  CHECK(contents() == before);
  fs::remove_all(path + ".tmp");
  store.saveIfFaster(2, 40.0);  // storage works again
  CHECK(store.load(2) == doctest::Approx(40.0));
  CHECK(contents() == "fnero_best_lap_t2=40.000\n");
  CHECK_FALSE(fs::exists(path + ".tmp"));
  std::remove(path.c_str());
}

TEST_CASE("a saved ghost run comes back whole, and a damaged file has none") {
  const std::string path = (std::filesystem::temp_directory_path() / "fnero_ghost_test.bin").string();
  std::remove(path.c_str());
  CHECK_FALSE(loadGhost(path));
  GhostRun run;
  run.machine = 3, run.timeSec = 119.985;  // the clock counts in 1.5 hundredths and shows whole ones
  for (uint16_t i = 0; i < 4000; i++) run.records.push_back({uint16_t(2168 + i), uint16_t(4095 - i), uint16_t(i * 12), 0x500});
  REQUIRE(saveGhost(path, run));
  const std::optional<GhostRun> back = loadGhost(path);
  REQUIRE(back);
  CHECK(back->machine == 3);
  CHECK(back->timeSec == doctest::Approx(119.98));
  REQUIRE(back->records.size() == run.records.size());
  CHECK(back->records.back().x == run.records.back().x);
  CHECK(back->records.back().heading == run.records.back().heading);

  run.records[7].y = 4096;  // off the map
  REQUIRE(saveGhost(path, run));
  CHECK_FALSE(loadGhost(path));
  std::ofstream(path, std::ios::trunc) << "short";
  CHECK_FALSE(loadGhost(path));
  std::remove(path.c_str());
}

TEST_CASE("runs a Grand Prix championship through the results screen") {
  const auto& tracks = rom().trackList;
  GrandPrixState gp;
  const int32_t league = 1;  // QUEEN: tracks 5..9

  // Win race 1: +1000, NEXT button names race 2, the primary click advances.
  RacerState p = finisher(1);
  RaceResultView v = buildRaceResult(p, GameMode::grand_prix, tracks[5], tracks, "BLUE FALCON", league, gp);
  CHECK(v.title == "1ST PLACE!");
  CHECK(v.titleColor == 0xffd43b);
  CHECK(v.kicker == tracks[5].name);
  CHECK(gp.score == 1000);
  CHECK(v.primaryVisible);
  CHECK(v.primaryLabel == "NEXT: " + tracks[6].name);
  REQUIRE(v.summaryLines.size() == 3);
  CHECK(v.summaryLines[0] == "MACHINE: <b>BLUE FALCON</b>");
  CHECK(v.summaryLines[2] == "LEAGUE: <b>QUEEN</b> (1/5) \u2022 SCORE: <b>1000</b> \u2022 SPARES: <b>3</b>");
  CHECK(v.splits[2] == doctest::Approx(24.25));
  CHECK(resultPrimaryTrack(p, GameMode::grand_prix, 5, league, gp) == 6);
  CHECK(gp.raceOffset == 1);

  // 2nd and 3rd place score 700 and 500.
  p = finisher(2);
  buildRaceResult(p, GameMode::grand_prix, tracks[6], tracks, "X", league, gp);
  CHECK(gp.score == 1700);
  CHECK(resultPrimaryTrack(p, GameMode::grand_prix, 6, league, gp) == 7);
  p = finisher(3);
  v = buildRaceResult(p, GameMode::grand_prix, tracks[7], tracks, "X", league, gp);
  CHECK(gp.score == 2200);
  CHECK(v.titleColor == 0x22e6ff);

  // Rank-out costs a spare and offers it; the primary click retries the same track.
  p = finisher(8);
  p.rankedOut = true;
  v = buildRaceResult(p, GameMode::grand_prix, tracks[7], tracks, "X", league, gp);
  CHECK(v.kicker == "GRAND PRIX CUTOFF MISSED");
  CHECK(v.title == "RANKED OUT (8TH)");
  CHECK(v.titleColor == 0xff8833);
  CHECK(gp.spareMachines == 2);
  CHECK(gp.score == 2200);
  CHECK(v.primaryLabel == "USE SPARE (\u00d72)");
  const int32_t offset = gp.raceOffset;
  CHECK(resultPrimaryTrack(p, GameMode::grand_prix, 7, league, gp) == 7);
  CHECK(gp.raceOffset == offset);

  // Explosions: out of bounds vs destroyed; spares never go below 0 and the button disappears.
  p = RacerState{};
  p.exploded = true;
  p.fellOut = true;
  v = buildRaceResult(p, GameMode::grand_prix, tracks[7], tracks, "X", league, gp);
  CHECK(v.kicker == "OUT OF BOUNDS");
  CHECK(v.title == "CRASH OUT!");
  CHECK(gp.spareMachines == 1);
  p.fellOut = false;
  v = buildRaceResult(p, GameMode::grand_prix, tracks[7], tracks, "X", league, gp);
  CHECK(v.kicker == "MACHINE DESTROYED");
  CHECK(gp.spareMachines == 0);
  CHECK_FALSE(v.primaryVisible);
  buildRaceResult(p, GameMode::grand_prix, tracks[7], tracks, "X", league, gp);
  CHECK(gp.spareMachines == 0);

  // Winning the last race of the league crowns the champion, with no next race.
  gp.raceOffset = 4;
  p = finisher(1);
  v = buildRaceResult(p, GameMode::grand_prix, tracks[9], tracks, "X", league, gp);
  CHECK(v.title == "QUEEN CHAMPION!");
  CHECK_FALSE(v.primaryVisible);
  CHECK(resultPrimaryTrack(p, GameMode::grand_prix, 9, league, gp) == 9);

  gp.reset();
  CHECK(gp.raceOffset == 0);
  CHECK(gp.spareMachines == 3);
  CHECK(gp.score == 0);
}

TEST_CASE("practice results have no championship line, score or button") {
  const auto& tracks = rom().trackList;
  GrandPrixState gp;
  RacerState p = finisher(2);
  const RaceResultView v = buildRaceResult(p, GameMode::practice, tracks[0], tracks, "X", 0, gp);
  CHECK(v.title == "2ND PLACE!");
  CHECK(v.summaryLines.size() == 2);
  CHECK_FALSE(v.primaryVisible);
  CHECK(gp.score == 0);
  p.exploded = true;
  buildRaceResult(p, GameMode::practice, tracks[0], tracks, "X", 0, gp);
  CHECK(gp.spareMachines == 3);  // practice crashes cost nothing
}
