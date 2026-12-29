// Any byte buffer must either parse or throw std::runtime_error, and everything built from a parsed ROM
// (courses, collision hulls, fine render hulls) must either build or throw it too. Run this file
// under -fsanitize=address,undefined to prove the "no crash, no out-of-bounds" half.
#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <random>
#include <stdexcept>
#include <string>
#include <typeinfo>
#include <vector>

#include "engine/fzero_physics.h"
#include "engine/fzero_race.h"
#include "engine/hull_contact.h"
#include "rom/fzero_rom_parser.h"
#include "rom/machine_hulls.h"
#include "rom/machine_sprites.h"
#include "rom/sprite_hull.h"
#include "test_rom.h"

using namespace fnero;

namespace {

size_t snesPc(int bank, int addr) { return size_t(bank & 0x7f) * 0x8000 + size_t(addr - 0x8000); }

int u16(const std::vector<uint8_t>& rom, size_t pc) { return rom[pc] | (rom[pc + 1] << 8); }

// Everything a load builds (main.cpp's validation and prewarm), the fine hulls only when asked.
void buildEverything(const std::vector<uint8_t>& bytes, bool fine, bool race) {
  const FZeroRomData rom = parseFZeroRom(bytes);
  for (int t = 0; t < 15; t++) rom.decodeTrack(t);
  for (int p = 0; p < 8; p++) {
    for (const bool explosive : {false, true}) {
      if (explosive && p >= 4) continue;
      const Hull& hull = machineHull(rom, p, explosive);
      hullParts(hull);
      if (fine) hullParts(machineHullFine(rom, p, explosive));
    }
  }
  if (race) {
    for (const int track : {0, 4, 14}) {
      RaceSession s = createRaceSession(rom, track, 0, GameMode::grand_prix, Difficulty::standard);
      PlayerInput gas{};
      gas.gas = true;
      for (int tick = 0; tick < 240; tick++) stepRaceSession(s, gas);
    }
  }
}

// Parses-or-throws-runtime_error. Anything else (std::length_error, bad_alloc, a crash) fails.
enum class Outcome { built, rejected };
Outcome tryBuild(const std::vector<uint8_t>& bytes, bool fine, bool race = false) {
  try {
    buildEverything(bytes, fine, race);
    return Outcome::built;
  } catch (const std::runtime_error&) {
    return Outcome::rejected;
  } catch (const std::exception& e) {
    FAIL("unexpected exception type " << typeid(e).name() << ": " << e.what());
  }
  return Outcome::rejected;
}

std::vector<uint8_t> withTitle(std::vector<uint8_t> bytes) {
  const char title[] = "F-ZERO               ";
  if (bytes.size() >= 0x7fd5) std::copy(title, title + 21, bytes.begin() + 0x7fc0);
  return bytes;
}

}  // namespace

TEST_CASE("rejects truncated, empty, oversized and odd-sized buffers before decoding") {
  const std::vector<uint8_t>& real = testRomBytes();
  for (const size_t size : {size_t(0), size_t(1), size_t(0x7fd5), size_t(524287), size_t(524288 - 0x8000)}) {
    CAPTURE(size);
    const std::vector<uint8_t> cut(real.begin(), real.begin() + std::min(size, real.size()));
    CHECK_THROWS_AS(parseFZeroRom(cut), std::runtime_error);
  }
  std::vector<uint8_t> odd = real;
  odd.push_back(0);
  CHECK_THROWS_AS(parseFZeroRom(odd), std::runtime_error);
  CHECK_FALSE(isPlausibleRomFileSize(MAX_ROM_FILE_BYTES + 0x8000));
  CHECK_FALSE(isPlausibleRomFileSize(uintmax_t(5) << 30));
  CHECK(isPlausibleRomFileSize(524288));
  CHECK(isPlausibleRomFileSize(524288 + 512));
  CHECK(isPlausibleRomFileSize(1024 * 1024));
  // The 512-byte copier header is still stripped.
  std::vector<uint8_t> headered(512, 0xee);
  headered.insert(headered.end(), real.begin(), real.end());
  CHECK(parseFZeroRom(headered).checksum == parseFZeroRom(real).checksum);
}

TEST_CASE("refuses machines that the rails could push below a standstill") {
  std::vector<uint8_t> rom = testRomBytes();
  rom[snesPc(0, 0xfacb)] = 0, rom[snesPc(0, 0xfacc)] = 0;  // the first machine's rail speed
  CHECK_THROWS_AS(parseFZeroRom(rom), std::runtime_error);
}

TEST_CASE("readRomFile checks the size before reading and reports errors") {
  namespace fs = std::filesystem;
  const fs::path dir = fs::temp_directory_path() / "fnero_rom_hardening_test";
  fs::create_directories(dir);
  CHECK_THROWS_AS(readRomFile((dir / "missing.sfc").string()), std::runtime_error);
  {
    // A sparse 64 MB file: refused from its size, without reading it.
    const fs::path big = dir / "big.sfc";
    { std::ofstream(big, std::ios::binary).put('x'); }
    fs::resize_file(big, uintmax_t(64) << 20);
    CHECK_THROWS_AS(readRomFile(big.string()), std::runtime_error);
    fs::remove(big);
  }
  {
    const fs::path odd = dir / "odd.sfc";
    { std::ofstream(odd, std::ios::binary) << "not a rom"; }
    CHECK_THROWS_AS(readRomFile(odd.string()), std::runtime_error);
    fs::remove(odd);
  }
  CHECK(readRomFile(testRomPath()) == testRomBytes());
  fs::remove_all(dir);
}

TEST_CASE("zero-filled, random and bit-flipped ROMs parse and build, or throw runtime_error") {
  const std::vector<uint8_t>& real = testRomBytes();
  std::mt19937 rng(20261228);
  int built = 0, rejected = 0;
  const auto run = [&](const std::vector<uint8_t>& bytes, bool fine, bool race) {
    (tryBuild(bytes, fine, race) == Outcome::built ? built : rejected)++;
  };

  // Zero-filled and random cartridges with a valid title.
  run(withTitle(std::vector<uint8_t>(524288, 0)), true, false);
  run(withTitle(std::vector<uint8_t>(524288, 0xff)), true, false);
  for (int i = 0; i < 3; i++) {
    std::vector<uint8_t> noise(524288);
    for (uint8_t& b : noise) b = uint8_t(rng());
    run(withTitle(std::move(noise)), true, false);
  }
  // The real ROM with one region blanked: sprites, course records, packed maps, tables.
  struct Region {
    size_t from, to;
  };
  for (const Region r : {Region{0x40000, 0x42400}, Region{0x50000, 0x52400}, Region{0x10000, 0x18000},
                         Region{0x18000, 0x20000}, Region{0x60000, 0x68000}, Region{0x0000, 0x8000}}) {
    std::vector<uint8_t> blank = real;
    std::fill(blank.begin() + r.from, blank.begin() + r.to, 0);
    run(withTitle(std::move(blank)), true, false);
  }
  // Bit flips: dense in one region at a time, so each case reaches the decoder it targets.
  for (const Region r : {Region{0x40000, 0x60000}, Region{0x10000, 0x18000}, Region{0x0000, 0x8000},
                         Region{0x18000, 0x20000}, Region{0x60000, 0x80000}, Region{0x00000, 0x80000}}) {
    for (int variant = 0; variant < 6; variant++) {
      std::vector<uint8_t> flipped = real;
      const int flips = variant < 3 ? 8 : 256;
      for (int f = 0; f < flips; f++) {
        const size_t at = r.from + rng() % (r.to - r.from);
        flipped[at] ^= uint8_t(1u << (rng() % 8));
      }
      run(withTitle(std::move(flipped)), variant == 0, variant < 2);
    }
  }
  MESSAGE("malformed ROMs: " << built << " built, " << rejected << " rejected");
  CHECK(built + rejected == 2 + 3 + 6 + 36);
  CHECK(rejected > 0);
}

TEST_CASE("rejects malformed sprites: empty views and rudders outside the hull") {
  const FZeroRomData rom = parseFZeroRom(testRomBytes());
  // Every view empty ([left, right) = [48, 0), column 48 / -1 sampled).
  const std::vector<SpriteFrame> empty(FRONT + 1, SpriteFrame{});
  for (int m = 0; m < 4; m++) CHECK_THROWS_AS(sculptHull(m, rom.spritePalettes[4 + m], empty), std::runtime_error);
  // Golden Fox side view cropped to rows 10..16 (rudder base -3, top 87 of a 47-cell grid).
  std::vector<SpriteFrame> fox = decodeMachineSprites(rom.rawRom, 2);
  for (int y = 0; y < FRAME_HEIGHT; y++)
    if (y < 10 || y > 16)
      for (int x = 0; x < FRAME_WIDTH; x++) fox[SIDE][y * FRAME_WIDTH + x] = 0;
  for (const int res : {1, 2}) CHECK_THROWS_AS(sculptHull(2, rom.spritePalettes[6], fox, res), std::runtime_error);
  // A single opaque pixel per view still sculpts something, or throws; never reads outside.
  std::vector<SpriteFrame> dots(FRONT + 1, SpriteFrame{});
  for (SpriteFrame& f : dots) f[16 * FRAME_WIDTH + 24] = 5;
  for (int m = 0; m < 4; m++) {
    for (const int res : {1, 2}) {
      try {
        Hull hull = sculptHull(m, rom.spritePalettes[4 + m], dots, res);
        hullParts(std::move(hull));
      } catch (const std::runtime_error&) {
      }
    }
  }
  // splitParts checks the extents again before copying.
  Hull bad = machineHull(rom, 6);
  bad.parts.reset();
  bad.rudders.push_back({0, bad.grid.width + 1, 0, 1, 0});
  CHECK_THROWS_AS(hullParts(std::move(bad)), std::runtime_error);
  CHECK_THROWS_AS(decodeMachineSprites(std::span<const uint8_t>(rom.rawRom).first(0x40000), 0), std::runtime_error);
}

TEST_CASE("validates courses: empty, short, outside the world, unknown bank, bad heading table") {
  const std::vector<uint8_t>& real = testRomBytes();
  const size_t record = snesPc(0x02, u16(real, snesPc(0x02, 0xe0f9)));  // Mute City I's first segment
  {
    std::vector<uint8_t> empty = real;
    empty[record] = 0;  // the primary list ends before its first segment
    const FZeroRomData rom = parseFZeroRom(empty);
    CHECK_THROWS_AS(rom.decodeTrack(0), std::runtime_error);
    CHECK_NOTHROW(rom.decodeTrack(1));
  }
  {
    std::vector<uint8_t> wrapped = real;
    wrapped[record + 5] = 0xf0;  // x0 = 0xf0xx: past the 8192-pixel world
    wrapped[record + 6] = 0xff;
    CHECK_THROWS_AS(parseFZeroRom(wrapped).decodeTrack(0), std::runtime_error);
  }
  {
    std::vector<uint8_t> heading = real;
    heading[0x68b9] = 200;  // a course heading past the 192-step circle tables
    CHECK_THROWS_AS(parseFZeroRom(heading), std::runtime_error);
  }
  {
    std::vector<uint8_t> traffic = real;
    traffic[0x5fc0] = 9;  // more lapped traffic than the running order holds
    CHECK_THROWS_AS(parseFZeroRom(traffic), std::runtime_error);
  }
  {
    std::vector<uint8_t> venue = real;
    venue[snesPc(0x02, 0xe129)] = 0xcf;  // venue 15 of 9
    CHECK_THROWS_AS(parseFZeroRom(venue), std::runtime_error);
  }
  {
    // Mute City's Table 1 pointer moved to bank index 7 ($00:A484 lists only 7 banks).
    std::vector<uint8_t> bank = real;
    const size_t entry = snesPc(0x03, 0x9f00 + 7 * 8);
    bank[entry + 1] = uint8_t((bank[entry + 1] & 0x0f) | 0x70);
    CHECK_THROWS_AS(parseFZeroRom(bank).decodeTrack(0), std::runtime_error);
  }
  // A two-point course with hint 0 (the -3 search offset used to give index -1),
  // and wrapped 16-bit coordinates (the squared length used to overflow int32).
  const std::vector<Checkpoint> two{{100, 100, 0, 0, 0, 0}, {65000, 65000, 0, 0, 0, 0}};
  const NearestCheckpoint near = findNearestCheckpoint(two, 120, 120, 0);
  CHECK(near.index >= 0);
  CHECK(near.index < 2);
}

// The process-wide corner cache treated a reused HullPart* as the original part,
// and the projection cache compared a raw hull address, so reloading the same ROM changed shapes.
TEST_CASE("reloading the same ROM keeps every collision outline") {
  const std::vector<uint8_t>& bytes = testRomBytes();
  struct Shape {
    std::vector<HullPoint> points;
    double low, high;
  };
  // The same racer objects across reloads: the projection cache is keyed by their addresses.
  const FZeroRomData seedRom = parseFZeroRom(bytes);
  RaceSession seed = createRaceSession(seedRom, 0, 0, GameMode::practice, Difficulty::standard);
  std::vector<RacerState> probes(8, seed.racers[0]);
  for (int p = 0; p < 8; p++) {
    probes[p].paletteIndex = p;
    probes[p].aiIsExplosiveBumper = false;
  }
  const auto shapes = [&](const FZeroRomData& rom) {
    std::vector<Shape> out;
    for (const RacerState& r : probes) {
      const auto projection = projectHull(rom, r);
      out.push_back({projection->points, projection->low, projection->high});
    }
    return out;
  };
  auto current = std::make_unique<FZeroRomData>(parseFZeroRom(bytes));
  const std::vector<Shape> first = shapes(*current);
  for (int reload = 1; reload <= 8; reload++) {
    CAPTURE(reload);
    // Odd reloads build the next ROM before releasing the previous one , even
    // reloads release first, which invites the allocator to hand back the same addresses.
    if (reload % 2 == 0) current.reset();
    auto next = std::make_unique<FZeroRomData>(parseFZeroRom(bytes));
    const std::vector<Shape> again = shapes(*next);
    current = std::move(next);
    for (int p = 0; p < 8; p++) {
      CAPTURE(p);
      REQUIRE(again[p].points.size() == first[p].points.size());
      for (size_t i = 0; i < first[p].points.size(); i++) {
        CHECK(again[p].points[i].x == first[p].points[i].x);
        CHECK(again[p].points[i].y == first[p].points[i].y);
      }
      CHECK(again[p].low == first[p].low);
      CHECK(again[p].high == first[p].high);
    }
  }
}
