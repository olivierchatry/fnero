// The render-dependent cases of tests/simulation.test.ts (track meshing and hovercraft models).
// The lamp-post case is ported with voxelEnvironment.
#include <doctest/doctest.h>

#include <cmath>
#include <glm/gtc/packing.hpp>
#include <stdexcept>

#include "gfx/device.h"
#include "js_digest.h"
#include "render/object3d.h"
#include "render/voxel_machines.h"
#include "render/voxel_mesher.h"
#include "rom/fzero_rom_parser.h"
#include "rom/machine_hulls.h"
#include "rom/machine_sprites.h"
#include "rom/sprite_hull.h"
#include "test_rom.h"

using namespace fnero;
using jsdigest::closeTo;

namespace {
const FZeroRomData& simRenderRom() {
  static const FZeroRomData data = parseFZeroRom(testRomBytes());
  return data;
}
}  // namespace

TEST_CASE("meshes all 15 ROM tracks into valid 3D voxel geometry with zero NaNs") {
  const FZeroRomData& rom = simRenderRom();
  for (int t = 0; t < 15; t++) {
    CAPTURE(t);
    const DecodedTrack& track = rom.decodeTrack(t);
    const BuiltVoxelTrack built = buildVoxelTrack(track);
    double totalTris = 0;

    for (const TrackMesh& mesh : built.meshes) {
      const gfx::Geometry& geo = *mesh.geometry;
      CHECK(geo.positions.size() > 0);
      // Spot-check finite positions
      CHECK(std::isfinite(geo.positions[0].x));
      CHECK(std::isfinite(geo.positions[0].y));
      CHECK(std::isfinite(geo.positions[0].z));
      totalTris += !geo.indices.empty() ? geo.indices.size() / 3.0 : geo.positions.size() / 3.0;
    }

    CHECK(totalTris > 5000);
    // Finer voxels, Task 12: the deck's relief is meshed per SNES pixel (rail lights, rough clods,
    // jump steps, bevelled rims); the TS bound was 650000.
    CHECK(totalTris < 1400000);
  }
}

TEST_CASE("builds all 4 hero voxel hovercrafts and 4 AI hovercars cleanly") {
  const FZeroRomData& rom = simRenderRom();
  const double raceWidth = (48.0 * 64 / 155) * WORLD_SCALE;
  for (int m = 0; m < 4; m++) {
    CAPTURE(m);
    auto hero = buildVoxelHovercraft(rom, 4 + m, false, raceWidth);
    CHECK(hero->flames().size() >= 2);
    hero->updateMatrixWorld();
    Box3 bounds;
    bounds.expandByGeometry(*hero->hull.geometry, hero->hull.matrixWorld);
    for (const RigMesh& rudder : hero->rudders) bounds.expandByGeometry(*rudder.geometry, rudder.matrixWorld);
    CHECK(closeTo(bounds.max.x - bounds.min.x, raceWidth, 5));
    CHECK(closeTo(bounds.max.x + bounds.min.x, 0, 5));

    auto ai = buildVoxelHovercraft(rom, m, m == 3);
    CHECK(ai->flames().size() == 2);
  }
}

// Finer voxels, Task 12 (C++ only): the deck is coloured per SNES pixel, and the hero hulls have a
// render-only twin on a grid twice as fine whose rudders and jets stay where the collision hull has them.
TEST_CASE("finer voxels: per-pixel deck atlas and double-resolution hulls aligned with the coarse ones") {
  const FZeroRomData& rom = simRenderRom();
  const BuiltVoxelTrack built = buildVoxelTrack(rom.decodeTrack(0));
  const auto& deck = built.deck;
  const auto [minTx, maxTx, minTy, maxTy] = rom.decodeTrack(0).bounds;
  CHECK(deck.tilesWidth == maxTx - minTx + 1);
  CHECK(deck.tilesHeight == maxTy - minTy + 1);
  CHECK(deck.tiles.size() == size_t(deck.tilesWidth) * deck.tilesHeight * 4);  // RGBA16F
  CHECK(deck.atlasWidth % TRACK_VOXELS_PER_TILE == 0);
  CHECK(deck.atlasHeight % TRACK_VOXELS_PER_TILE == 0);
  CHECK(deck.atlas[0].size() == size_t(deck.atlasWidth) * deck.atlasHeight);  // packed RGBA8 texels
  // A voxel's colour: its tile's block in the atlas, pixel for pixel. Plain road is the tile art; the
  // start line 0x9B is the designed black and white checker on the tile's own pixels.
  const DecodedTrack& track = rom.decodeTrack(0);
  const auto texel = [&](int32_t tx, int32_t ty, int32_t x, int32_t y) {
    const size_t tile = size_t(ty - minTy) * deck.tilesWidth + size_t(tx - minTx);
    const int32_t block = int32_t(glm::unpackHalf1x16(deck.tiles[tile * 4 + 3]));
    const int32_t perRow = deck.atlasWidth / TRACK_VOXELS_PER_TILE;
    const int32_t ax = block % perRow * TRACK_VOXELS_PER_TILE + x, ay = block / perRow * TRACK_VOXELS_PER_TILE + y;
    return deck.atlas[0][size_t(ay) * deck.atlasWidth + size_t(ax)];
  };
  const auto rgb = [](const RGB& c) { return uint32_t(c.r) | uint32_t(c.g) << 8 | uint32_t(c.b) << 16 | 0xff000000u; };
  int roads = 0, starts = 0;
  for (int32_t ty = minTy; ty <= maxTy; ty++) {
    for (int32_t tx = minTx; tx <= maxTx; tx++) {
      const int32_t id = track.tiles[size_t(ty) * 1024 + tx];
      if (id != 0x9a && id != 0x9b) continue;
      (id == 0x9a ? roads : starts)++;
      for (int32_t y = 0; y < 8; y++) {
        for (int32_t x = 0; x < 8; x++) {
          const RGB c = track.palette[track.tilesetPixels[size_t(id) * 64 + y * 8 + x] & 0x7f];
          const uint32_t got = texel(tx, ty, x, y);
          if (id == 0x9a) CHECK(got == rgb(c));
          else CHECK((got == rgb({245, 248, 255}) || got == rgb({30, 34, 42})));
        }
      }
      if (roads > 20 && starts > 0) break;
    }
    if (roads > 20 && starts > 0) break;
  }
  CHECK(roads > 0);
  CHECK(starts > 0);

  for (int palette = 0; palette < 8; palette++) {
    CAPTURE(palette);
    const Hull& coarse = machineHull(rom, palette);
    const Hull& fine = machineHullFine(rom, palette);
    const int r = FINE_HULL_RESOLUTION;
    CHECK(fine.grid.width == coarse.grid.width * r);
    CHECK(fine.grid.height == coarse.grid.height * r);
    CHECK(fine.grid.depth == coarse.grid.depth * r);
    CHECK(fine.grid.unit * r == coarse.grid.unit);
    REQUIRE(fine.rudders.size() == coarse.rudders.size());
    for (size_t i = 0; i < fine.rudders.size(); i++) {
      CHECK(fine.rudders[i].left == coarse.rudders[i].left * r);
      CHECK(fine.rudders[i].right == coarse.rudders[i].right * r);
      CHECK(fine.rudders[i].base == coarse.rudders[i].base * r);
      CHECK(fine.rudders[i].top == coarse.rudders[i].top * r);
      CHECK(fine.rudders[i].hinge == coarse.rudders[i].hinge * r);
    }
    REQUIRE(fine.jets.size() == coarse.jets.size());
    for (size_t i = 0; i < fine.jets.size(); i++) {
      CHECK(fine.jets[i].x == coarse.jets[i].x * r);
      CHECK(fine.jets[i].z == coarse.jets[i].z * r);
    }
  }
}

// Codex final review, finding 15: the GPU upload frees the deck copies, so a second renderer over the
// same BuiltVoxelTrack is refused before it touches the device (here a device that was never opened).
TEST_CASE("a BuiltVoxelTrack that was already uploaded is refused") {
  BuiltVoxelTrack built = buildVoxelTrack(simRenderRom().decodeTrack(0));
  REQUIRE(built.deck.tilesWidth > 0);
  gfx::Device closed;
  built.deck.tiles = {};  // what the first VoxelTrackRenderer leaves behind
  CHECK_THROWS_AS(VoxelTrackRenderer(closed, built), std::logic_error);
  BuiltVoxelTrack other = buildVoxelTrack(simRenderRom().decodeTrack(0));
  for (TrackMesh& m : other.meshes)
    if (m.deckMap) m.geometry.reset();
  CHECK_THROWS_AS(VoxelTrackRenderer(closed, other), std::logic_error);
}

// Gemini final review, finding 14: the Scale2x bevel must not pull transparent air into a convex
// corner of a painted panel (that corner then took the fallback paint). Pinned cell digests of the
// fine hulls after the fix; before it, Blue Falcon x2 hashed d1fe8fb793f493d9 and Fire Stingray x2
// d0574f06f8466627 (same solid counts, recoloured corners). Re-pin only for an intended hull change.
TEST_CASE("fine hull bevels keep convex panel corners in their own colour") {
  const FZeroRomData& rom = simRenderRom();
  auto digest = [&](int machine) {
    const Hull h = sculptHull(machine, rom.spritePalettes[size_t(4 + machine)], decodeMachineSprites(rom.rawRom, machine), 2);
    uint64_t hash = 1469598103934665603ull;
    for (uint32_t c : h.cells) hash = (hash ^ c) * 1099511628211ull;
    return hash;
  };
  CHECK(digest(0) == 0xc891d64995e3a659ull);
  CHECK(digest(3) == 0x02b1fb8ec462f827ull);
}
