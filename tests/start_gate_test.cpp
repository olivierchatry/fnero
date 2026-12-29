// The start gate (render/start_gate.h): the signals follow the countdown, and nothing hangs in the way.
#include <doctest/doctest.h>

#include <cmath>
#include <set>

#include "engine/fzero_race.h"
#include "render/voxel_mesher.h"
#include "test_rom.h"

using namespace fnero;

namespace {
const FZeroRomData& gateRom() {
  static const FZeroRomData data = parseFZeroRom(testRomBytes());
  return data;
}
}  // namespace

TEST_CASE("the start signals light one more lamp per beat and turn green with the race") {
  RaceSession s = createRaceSession(gateRom(), 0, 0, GameMode::practice, Difficulty::beginner, 60);
  BuiltVoxelTrack built = buildVoxelTrack(*s.track);
  StartGate& gate = built.startGate;
  updateStartGate(gate, s, 0);
  CHECK(gate.lit == 0);
  CHECK(gate.lightsOn().empty());
  int lit = 0;
  for (int i = 0; i < 60 * 5; i++) {
    stepRaceSession(s, {});
    updateStartGate(gate, s, 1 / 60.0);
    CHECK(gate.lit - lit >= 0);
    CHECK(gate.lit - lit <= 1);
    if (gate.lit > lit) CHECK(gate.level > 2);  // each beat flashes
    lit = gate.lit;
    CHECK((lit == 4) == s.raceStarted);
    if (lit > 0) CHECK((gate.color.g > gate.color.r) == s.raceStarted);
    for (int k = 0; k < 4; k++) CHECK((gate.lamps[size_t(k)].leds[0]->emissiveIntensity > 0) == (k < lit));
  }
  CHECK(lit == 4);
  CHECK(gate.lightsOn().size() == 4);
}

TEST_CASE("the start gate stands clear of the road, up to the highest camera, on every track") {
  for (int t = 0; t < 15; t++) {
    CAPTURE(t);
    const DecodedTrack& track = gateRom().decodeTrack(t);
    BuiltVoxelTrack built;
    built.startGate = buildStartGate(track, built);
    const auto surface = [&](float x, float z) {
      return classifyTile(track.tiles[size_t(z / TILE_WORLD_SIZE) * 1024 + size_t(x / TILE_WORLD_SIZE)]);
    };
    int blocking = 0, broken = 0;
    for (const TrackMesh& m : built.meshes)
      for (const glm::mat4& i : m.instances)
        for (size_t v = 0; v < m.geometry->positions.size(); v++) {
          const glm::vec3 p(m.matrixWorld * i * glm::vec4(m.geometry->positions[v], 1));
          if (!std::isfinite(p.x + p.y + p.z) || std::abs(glm::length(m.geometry->normals[v]) - 1) > 1e-3f) broken++;
          // The classic camera flies 11.5 over the deck; the contact shadows start at 0.06.
          if (p.y > 0.055f && p.y < 11.9f && isTrackSurface(surface(p.x, p.z))) blocking++;
        }
    CHECK(blocking == 0);
    CHECK(broken == 0);
    // The line lies on the road, right where the lap counts.
    CHECK(surface(float(track.startX * WORLD_SCALE - 1), built.startGate.lamps[0].pos.z) == SurfaceType::road);
  }
}
