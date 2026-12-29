// The wreck of the player's machine, on a made-up hull: no ROM needed.
#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <glm/gtc/matrix_transform.hpp>

#include "render/wreck.h"

using namespace fnero;

namespace {
// A solid wedge about the size of the real ones: blue, with a black belly.
Hull wedge() {
  Hull hull;
  hull.grid = {90, 48, 116, 1};
  hull.cells.resize(size_t(90) * 48 * 116);
  for (int y = 0; y < 48; y++)
    for (int z = 0; z < 116; z++)
      for (int x = 0; x < 90; x++)
        if (y < 12 + z / 4 && std::abs(x - 45) < 20 + z / 5) hull.cells[(size_t(y) * 116 + z) * 90 + x] = y < 3 ? 0x050505 : 0x2040d0;
  return hull;
}
constexpr double VOXEL = 0.055, STEP = 1.0 / 60;
bool finite(const glm::dvec3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

Wreck crash(const WreckParts& parts, const Wreck::Ground& ground, double seconds) {
  Wreck wreck(parts);
  wreck.start(glm::translate(glm::dmat4(1.0), glm::dvec3(10, 0.6, -20)), {1, 0.8, 0.2});
  for (int i = 0; i < int(seconds / STEP); i++) {
    wreck.update(STEP, {10, 0, -20 - std::min(i, 40) * 0.2}, {1, 0}, ground);  // the racer glides to a stop
    REQUIRE(wreck.cubes().size() <= Wreck::MAX_CUBES);
  }
  return wreck;
}
double lowest(const WreckPiece& p, const Wreck::Body& b) {
  double y = 1e9;
  for (const glm::vec3& v : p.geometry.positions) y = std::min(y, (b.pos + b.turn * glm::dvec3(v)).y);
  return y;
}
}  // namespace

TEST_CASE("wreck: the hull breaks into pieces of its own voxels, the keel first") {
  const WreckParts parts = breakHull(wedge(), VOXEL);
  CHECK(parts.pieces.size() >= 12);
  CHECK(parts.pieces.size() <= 40);
  glm::dvec3 low(1e9), high(-1e9);
  for (const WreckPiece& p : parts.pieces) {
    low = glm::min(low, p.centre - p.half), high = glm::max(high, p.centre + p.half);
    CHECK(p.voxels >= 24);
    CHECK(p.feet.size() >= 4);
    CHECK(p.geometry.uvs.size() == p.geometry.positions.size());
  }
  // Together they are as big as the hull was: 85 voxels at its widest, 40 at its highest.
  CHECK(high.x - low.x == doctest::Approx(85 * VOXEL).epsilon(0.05));
  CHECK(high.y - low.y == doctest::Approx(40 * VOXEL).epsilon(0.05));
  CHECK(high.z - low.z == doctest::Approx(116 * VOXEL).epsilon(0.05));
  CHECK(parts.chips.size() > 500);
  for (const WreckParts::Chip& c : parts.chips) CHECK(std::max({c.color.r, c.color.g, c.color.b}) > 0.5);  // no black crumbs
  CHECK(breakHull(Hull{}, VOXEL).pieces.empty());
}

TEST_CASE("wreck: the pieces come to rest on the road") {
  const WreckParts parts = breakHull(wedge(), VOXEL);
  const Wreck wreck = crash(parts, [](double, double) { return 0.0; }, 6);
  for (size_t i = 0; i < parts.pieces.size(); i++) {
    const Wreck::Body& b = wreck.bodies()[i];
    REQUIRE(finite(b.pos));
    CHECK(b.landed);
    CHECK(std::abs(lowest(parts.pieces[i], b)) < 0.1);
    CHECK(glm::length(b.vel) < 1.0);  // gravity, for a frame or two between contacts
  }
  Wreck again = wreck;  // a retry breaks the machine the same way
  again.start(glm::translate(glm::dmat4(1.0), glm::dvec3(10, 0.6, -20)), {1, 0.8, 0.2});
  CHECK(again.bodies()[1].vel == crash(parts, [](double, double) { return 0.0; }, 0).bodies()[1].vel);
  CHECK(glm::distance(wreck.heart(), {10, wreck.heart().y, -28}) < 4);  // the keel follows the racer's glide
  // The paint stays on the road, whatever the fire and the embers needed.
  size_t chips = 0;
  for (const Wreck::Cube& c : wreck.cubes()) {
    REQUIRE(finite(c.pos));
    chips += c.kind == Wreck::Cube::chip;
  }
  CHECK(chips == parts.chips.size());
}

TEST_CASE("wreck: off the course the pieces fall to the ground below") {
  const WreckParts parts = breakHull(wedge(), VOXEL);
  const Wreck wreck = crash(parts, [](double, double) { return -36.0; }, 6);
  for (size_t i = 0; i < parts.pieces.size(); i++) CHECK(std::abs(lowest(parts.pieces[i], wreck.bodies()[i]) + 36) < 0.1);
}

TEST_CASE("wreck: a paused race freezes it, and a new race clears it") {
  const Wreck::Ground road = [](double, double) { return 0.0; };
  Wreck wreck = crash(breakHull(wedge(), VOXEL), road, 0.5);
  const glm::dvec3 heart = wreck.heart();
  wreck.update(0, {99, 0, 99}, {1, 0}, road);
  CHECK(wreck.heart() == heart);
  CHECK(wreck.age() == doctest::Approx(0.5));
  wreck.clear();
  CHECK_FALSE(wreck.active());
  CHECK(wreck.cubes().empty());
  Wreck empty(WreckParts{});  // a hull without voxels must not crash
  empty.start(glm::dmat4(1.0), {1, 1, 1});
  empty.update(1.2, {0, 0, 0}, {0, 0}, road);
  CHECK(finite(empty.heart()));
}
