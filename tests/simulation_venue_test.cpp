// Lamp-post case of tests/simulation.test.ts ("Full F-Zero 3D Voxel simulation & geometry
// verification"), which exercises src/render/voxelEnvironment.ts (see simulation_test.cpp).
#include <doctest/doctest.h>

#include <cmath>

#include "render/voxel_environment.h"
#include "rom/fzero_rom_parser.h"
#include "test_rom.h"

using namespace fnero;

namespace {
const FZeroRomData& rom() {
  static const FZeroRomData data = parseFZeroRom(testRomBytes());
  return data;
}
}  // namespace

TEST_CASE("plants lamp posts just off the road edge on every ROM track") {
  for (int t = 0; t < 15; t++) {
    CAPTURE(t);
    const DecodedTrack& track = rom().decodeTrack(t);
    const std::vector<LampPost> lamps = findLampPosts(track);
    CHECK(lamps.size() > 5);
    for (const LampPost& l : lamps) {
      const int tile = track.tiles[size_t(std::floor(l.z / 2) * 1024 + std::floor(l.x / 2))];
      const SurfaceType s = classifyTile(tile);
      CHECK((s == SurfaceType::void_ || s == SurfaceType::drop_void));
      // Arm overhangs the road.
      const double hx = l.x + l.dirX * 3.4, hz = l.z + l.dirZ * 3.4;
      CHECK(classifyTile(track.tiles[size_t(std::floor(hz / 2) * 1024 + std::floor(hx / 2))]) != SurfaceType::void_);
    }
  }
}
