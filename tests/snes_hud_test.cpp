// The start signs of the race HUD, against Snes9x captures of the European cartridge (Mute City I).
#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>
#include <vector>

#include "engine/fzero_race.h"
#include "rom/fzero_rom_parser.h"
#include "test_rom.h"
#include "ui/snes_hud.h"

using namespace fnero;

namespace {
const FZeroRomData& rom() {
  static const FZeroRomData data = parseFZeroRom(testRomBytes());
  return data;
}

// The band of the 256x224 screen where only the signs are drawn: lines 72-103.
struct Band {
  std::vector<uint32_t> px;
  int left = 256, right = -1;  // columns of the outermost drawn pixels
  bool empty() const { return right < 0; }
};

Band signBand(const RaceSession& s) {
  ui::SnesCanvas c;
  c.resize(256, 224);
  c.clear();
  ui::drawSnesHud(c, rom(), {}, s);
  Band b;
  b.px.assign(c.data() + 72 * 256, c.data() + 104 * 256);
  for (int i = 0; i < int(b.px.size()); i++)
    if (b.px[size_t(i)]) b.left = std::min(b.left, i % 256), b.right = std::max(b.right, i % 256);
  return b;
}

RaceSession newRace() { return createRaceSession(rom(), 0, 0, GameMode::grand_prix, Difficulty::beginner); }
}  // namespace

TEST_CASE("a rectangle beside the canvas draws nothing") {
  ui::SnesCanvas c;
  c.resize(8, 8);
  c.fill(12, 7, 4, 4, 1), c.fill(-9, 0, 4, 4, 1), c.fill(0, 8, 8, 8, 1);
  CHECK(std::count(c.data(), c.data() + 64, 0u) == 64);
  c.fill(6, 7, 4, 4, 1);
  CHECK(std::count(c.data(), c.data() + 64, 1u) == 2);
}

TEST_CASE("READY stays on screen without blinking from the first countdown tick to the green light") {
  RaceSession s = newRace();
  CHECK(signBand(s).empty());  // the camera is still circling down
  stepRaceSession(s, {});
  const Band ready = signBand(s);
  REQUIRE(!ready.empty());
  int changed = 0;
  for (stepRaceSession(s, {}); !s.raceStarted; stepRaceSession(s, {})) changed += signBand(s).px != ready.px;
  CHECK(changed == 0);
  CHECK(signBand(s).px != ready.px);  // GO!!
}

TEST_CASE("GO flies off to the left at the green light and !! follows it, as on the cartridge") {
  RaceSession s = newRace();
  while (!s.raceStarted) stepRaceSession(s, {});
  std::vector<Band> f;  // f[n]: n frames after GO!! came up
  for (int n = 0; n <= 32; n++, stepRaceSession(s, {})) f.push_back(signBand(s));
  REQUIRE(!f[0].empty());
  CHECK(f[6].px == f[0].px);
  CHECK(f[0].left - f[7].left == 1);
  CHECK(f[0].left - f[12].left == 20);
  CHECK(f[0].left - f[18].left == 77);
  CHECK(f[0].right == f[11].right);
  CHECK(f[0].right - f[12].right == 1);
  CHECK(f[0].right - f[20].right == 8);
  CHECK(f[0].right - f[27].right == 78);
  CHECK(f[0].right - f[31].right == 142);
  CHECK(f[32].empty());
}
