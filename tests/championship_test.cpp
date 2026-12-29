// Best laps, ghost runs and the Grand Prix championship (game/championship.h).
#include <doctest/doctest.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

#include "game/championship.h"

using namespace fnero;

namespace {
RacerState finisher(int32_t rank) {
  RacerState p;
  p.rank = rank;
  p.finished = true;
  return p;
}
}  // namespace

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
    CHECK(store.load(3) == doctest::Approx(31.235));  // stored to the millisecond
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
  {  // corrupt values read as missing
    std::ofstream bad(path, std::ios::trunc);
    bad << "fnero_best_lap_t3=abc\nfnero_best_lap_t4=\nfnero_best_lap_t5=1e100\nfnero_best_lap_t6=-3\nfnero_best_lap_t7=1oops\ngarbage\n";
  }
  BestLapStore corrupt(path);
  CHECK_FALSE(corrupt.load(3).has_value());
  for (const int track : {4, 5, 6, 7}) CHECK_FALSE(corrupt.load(track).has_value());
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
  CHECK(store.load(2) == doctest::Approx(45.0));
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
  run.records[7].y = 4095;
  REQUIRE(saveGhost(path, run));
  const uintmax_t whole = std::filesystem::file_size(path);
  for (const uintmax_t size : {whole - 3, whole + 8, uintmax_t(1) << 20, uintmax_t(12), uintmax_t(4)}) {
    std::filesystem::resize_file(path, size);  // cut, or followed by zeros
    CHECK_FALSE(loadGhost(path));
  }
  // 60 s is written 01 00 00: not 00 60 00, nor 00 5a 00.
  run.timeSec = 60, run.records.resize(2000);
  REQUIRE(saveGhost(path, run));
  CHECK(loadGhost(path));
  for (const char* clock : {"\x00\x60", "\x00\x5a"}) {
    std::fstream(path, std::ios::binary | std::ios::in | std::ios::out).write(clock, 2);
    CHECK_FALSE(loadGhost(path));
  }
  for (const std::string& bytes : {std::string("short"), std::string(12, '\0')}) {
    std::ofstream(path, std::ios::trunc) << bytes;
    CHECK_FALSE(loadGhost(path));
  }
  std::remove(path.c_str());
}

TEST_CASE("runs a Grand Prix championship through the results screen") {
  const GameMode mode = GameMode::grand_prix;
  const int32_t league = 1;  // QUEEN: tracks 5..9
  GrandPrixState gp;

  // 1st, 2nd and 3rd place score 1000, 700 and 500, and the next race follows.
  const int32_t scores[] = {1000, 1700, 2200};
  for (int32_t rank = 1; rank <= 3; rank++) {
    const RacerState p = finisher(rank);
    CHECK(applyRaceResult(p, mode, gp));
    CHECK(gp.score == scores[rank - 1]);
    CHECK(resultPrimaryTrack(p, mode, 4 + rank, league, gp) == 5 + rank);
    CHECK(gp.raceOffset == rank);
  }

  // Rank-out costs a spare machine, which retries the same track.
  RacerState p = finisher(8);
  p.rankedOut = true;
  CHECK(applyRaceResult(p, mode, gp));
  CHECK(gp.spareMachines == 2);
  CHECK(gp.score == 2200);
  CHECK(resultPrimaryTrack(p, mode, 8, league, gp) == 8);
  CHECK(gp.raceOffset == 3);

  // So do explosions, until none is left; the count never goes below 0.
  p = RacerState{};
  p.exploded = true;
  CHECK(applyRaceResult(p, mode, gp));
  CHECK(gp.spareMachines == 1);
  CHECK_FALSE(applyRaceResult(p, mode, gp));
  CHECK_FALSE(applyRaceResult(p, mode, gp));
  CHECK(gp.spareMachines == 0);

  // Nothing follows the last race of the league.
  gp.raceOffset = 4;
  p = finisher(1);
  CHECK_FALSE(applyRaceResult(p, mode, gp));
  CHECK(resultPrimaryTrack(p, mode, 9, league, gp) == 9);

  // Practice has no championship: no score, and crashes cost nothing.
  gp.reset();
  CHECK_FALSE(applyRaceResult(p, GameMode::practice, gp));
  p.exploded = true;
  CHECK_FALSE(applyRaceResult(p, GameMode::practice, gp));
  CHECK(gp.score == 0);
  CHECK(gp.spareMachines == 3);
}
