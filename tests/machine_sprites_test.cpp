#include <algorithm>
#include <cmath>
#include <doctest/doctest.h>
#include <set>
#include "rom/fzero_rom_parser.h"
#include "rom/machine_hulls.h"
#include "rom/machine_sprites.h"
#include "test_rom.h"

using namespace fnero;

namespace {
const FZeroRomData& rom() {
  static const FZeroRomData data = parseFZeroRom(testRomBytes());
  return data;
}
}

TEST_CASE("decodes the full-size turn and mirrored end views") {
  const int expected[4][3] = {{936, 1031, 900}, {938, 1112, 940}, {988, 1012, 962}, {916, 1086, 914}};
  for (int id = 0; id < 4; id++) {
    CAPTURE(id);
    const auto views = decodeMachineSprites(rom().rawRom, id);
    REQUIRE(views.size() == 13);
    CHECK(std::set<SpriteFrame>(views.begin(), views.end()).size() == 13);
    for (const auto& view : views) CHECK(view.size() == FRAME_WIDTH * FRAME_HEIGHT);
    const int indices[3] = {REAR, SIDE, FRONT};
    for (int k = 0; k < 3; k++) {
      const auto& view = views[indices[k]];
      CHECK(std::count_if(view.begin(), view.end(), [](uint8_t p) { return p != 0; }) == expected[id][k]);
    }
    for (int v : {REAR, FRONT}) {
      const auto& pixels = views[v];
      bool mirrored = true;
      for (int i = 0; i < static_cast<int>(pixels.size()); i++)
        mirrored &= pixels[i] == pixels[i + FRAME_WIDTH - 1 - 2 * (i % FRAME_WIDTH)];
      CHECK(mirrored);
    }
  }
}

TEST_CASE("retains the side silhouette and leaves each exhaust open") {
  for (int id = 0; id < 4; id++) {
    CAPTURE(id);
    const Hull& hull = machineHull(rom(), id + 4);
    const auto [width, height, depth, unit] = hull.grid;
    const auto& cells = hull.cells;
    const auto views = decodeMachineSprites(rom().rawRom, id);
    const auto& side = views[SIDE];
    // Undo the artist's independent scaling to the 48×32 frame.
    int first = 0, last = static_cast<int>(side.size()) - 1, end = 0;
    while (!side[first]) first++;
    while (!side[last]) last--;
    const int top = first / FRAME_WIDTH;
    const int bottom = FRAME_HEIGHT - 1 - (static_cast<int>(side.size()) - 1 - last) / FRAME_WIDTH;
    for (int i = 0; i < static_cast<int>(side.size()); i++)
      if (side[i]) end = std::max(end, i % FRAME_WIDTH);
    SpriteFrame projected{};
    for (int i = 0; i < static_cast<int>(cells.size()); i += width) {
      if (std::none_of(cells.begin() + i, cells.begin() + i + width, [](uint32_t c) { return c != 0; })) continue;
      const int z = i / width % depth;
      const int y = i / (width * depth);
      const int col = static_cast<int>(std::floor(static_cast<double>(z) * end / (depth - 1) + 0.5));
      const int row = static_cast<int>(std::floor(bottom - static_cast<double>(y) * (bottom - top) / (height - 1) + 0.5));
      projected[row * FRAME_WIDTH + col] = 1;
    }
    int overlap = 0, joined = 0;
    for (int i = 0; i < static_cast<int>(side.size()); i++) {
      overlap += side[i] && projected[i];
      joined += side[i] || projected[i];
    }
    CHECK(static_cast<double>(overlap) / joined > 0.88);
    for (const Jet& jet : hull.jets) {
      const int x = static_cast<int>(std::floor(jet.x + width / 2.0));
      const int z = static_cast<int>(std::floor(jet.z + depth / 2.0));
      const int face = static_cast<int>((jet.y * depth + z) * width + x);
      CHECK(cells.at(face) != 0);
      for (int k = 1; k < depth - z; k++) CHECK(cells.at(face + k * width) == 0);
    }
  }
}

TEST_CASE("gives full-height trailing rudders on Blue Falcon and Fire Stingray, and full-blade rudders on Goose and Fox") {
  const Hull& falcon = machineHull(rom(), 4);
  REQUIRE(falcon.rudders.size() == 2);
  for (const auto& r : falcon.rudders) {
    CHECK(r.base == 0);
    CHECK(r.top == falcon.grid.height);
  }
  const Hull& stingray = machineHull(rom(), 7);
  REQUIRE(stingray.rudders.size() == 1);
  CHECK(stingray.rudders[0].base == 0);
  CHECK(stingray.rudders[0].top == stingray.grid.height);
  const Hull& goose = machineHull(rom(), 5);
  REQUIRE(goose.rudders.size() == 1);
  CHECK(goose.rudders[0].top - goose.rudders[0].base >= 8);
  const Hull& fox = machineHull(rom(), 6);
  REQUIRE(fox.rudders.size() == 2);
  CHECK(fox.rudders[0].top - fox.rudders[0].base >= 18);
}

TEST_CASE("derives turbine anchors from the loaded cartridge and caches per ROM") {
  const Hull& original = machineHull(rom(), 4);
  CHECK(&machineHull(rom(), 4) == &original);
  FZeroRomData copy = parseFZeroRom(rom().rawRom);
  // Blank the strip at rows 16–23 of the rear half-sprite. This breaks
  // the two turbine markings, mirrored on the right in this view.
  std::fill(copy.rawRom.begin() + 0x40000 + 3 * 32, copy.rawRom.begin() + 0x40000 + 6 * 32, uint8_t{0});
  CHECK(machineHull(copy, 4).jets.size() == 0);
  CHECK(machineHull(rom(), 4).jets.size() == 4);
}
