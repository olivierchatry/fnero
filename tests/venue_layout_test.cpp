// CPU logic of the venue port (no GPU device): theme selection, placements, floodlights, motion and
// atmosphere of render/voxel_environment + render/venue_motion. No vitest counterpart; these guard
// the seeded-random order and the TS constants that the screenshots only show indirectly.
#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

#include "render/voxel_environment.h"
#include "render/voxel_mesher.h"
#include "rom/fzero_rom_parser.h"
#include "test_rom.h"

using namespace fnero;

namespace {
const FZeroRomData& rom() {
  static const FZeroRomData data = parseFZeroRom(testRomBytes());
  return data;
}

bool finite(const glm::mat4& m) {
  for (int c = 0; c < 4; c++)
    for (int r = 0; r < 4; r++)
      if (!std::isfinite(m[c][r])) return false;
  return true;
}
}  // namespace

TEST_CASE("venue theme per track covers every style") {
  const VenueStyle expected[15] = {VenueStyle::city,   VenueStyle::ocean,  VenueStyle::desert, VenueStyle::wind,
                                   VenueStyle::silence, VenueStyle::city,  VenueStyle::port,   VenueStyle::canyon,
                                   VenueStyle::ice,    VenueStyle::ice,    VenueStyle::city,   VenueStyle::wind,
                                   VenueStyle::port,   VenueStyle::canyon, VenueStyle::fire};
  std::set<int> styles;
  for (int t = 0; t < 15; t++) {
    CAPTURE(t);
    const TrackMetadata& m = rom().decodeTrack(t).meta;
    const VenueTheme theme = getVenueTheme(m.venueId, m.variant);
    CHECK(theme.style == expected[t]);
    styles.insert(int(theme.style));
  }
  CHECK(styles.size() == 9);
  // Mute City variants: day, sunset, night.
  CHECK(getVenueTheme(7, 0).sky == 0x1838a0);
  CHECK(getVenueTheme(7, 1).glowColor == 0xff44cc);
  CHECK(getVenueTheme(7, 2).fog == 0x3e4288);
}

TEST_CASE("venue layouts are deterministic, finite and keep clear of the road") {
  for (int t = 0; t < 15; t++) {
    CAPTURE(t);
    const DecodedTrack& track = rom().decodeTrack(t);
    const VenueLayout a = buildVenueLayout(track);
    const VenueLayout b = buildVenueLayout(track);
    REQUIRE(a.placements.size() == b.placements.size());
    for (size_t i = 0; i < a.placements.size(); i++) {
      CHECK(a.placements[i].x == b.placements[i].x);
      CHECK(a.placements[i].sy == b.placements[i].sy);
    }
    const size_t target = a.style == VenueStyle::ocean ? 160 : 420;
    CHECK(a.foundations.size() <= target);
    CHECK(a.foundations.size() > target / 2);
    CHECK(a.props.count == a.placements.size());
    CHECK(a.trim.count >= a.foundations.size() * 4);
    CHECK(a.trim.matrices == b.trim.matrices);
    CHECK(a.trim.colors == b.trim.colors);
    for (const auto* d : {&a.props, &a.trim, &a.glowCaps, &a.sky, &a.poles, &a.cones, &a.fcones, &a.bulbs, &a.staticBeams})
      for (uint32_t i = 0; i < d->count; i++) CHECK(finite(d->matrices[i]));
    // Every circuit gets floodlights (odd checkpoints) and they aim down at the road deck.
    CHECK(!a.floodlights.empty());
    CHECK(a.floodlights.size() <= 16);
    for (const Floodlight& f : a.floodlights) {
      CHECK(f.head.y == doctest::Approx(27.6));
      CHECK(f.target.y == 0);
    }
    CHECK(a.hasLamps == (a.style == VenueStyle::city || a.style == VenueStyle::silence ||
                         a.style == VenueStyle::port || a.style == VenueStyle::fire || a.style == VenueStyle::wind));
    CHECK(a.hasSearchlights == ((a.style == VenueStyle::city || a.style == VenueStyle::port) && a.glowCaps.count > 0));
    if (a.hasStaticBeams) CHECK(a.staticBeams.count == (a.style == VenueStyle::fire ? 34u : 14u));
    CHECK(a.floodIntensity == (a.isNight ? 750 : 300));
  }
}

TEST_CASE("every race has two distant voxel layers and a complete sky gradient") {
  for (int i = 0; i < 15; ++i) {
    const auto& track = rom().decodeTrack(i);
    CAPTURE(track.meta.name);
    const auto layout = buildVenueLayout(track);
    const auto& g = layout.horizon;
    REQUIRE_FALSE(g.indices.empty());
    CHECK(g.positions.size() == g.colors.size());
    CHECK(g.positions.size() == g.normals.size());
    CHECK(g.positions.size() == g.uvs.size());
    CHECK(*std::max_element(g.indices.begin(), g.indices.end()) < g.positions.size());
    bool front = false, back = false, inRange = true;
    for (const auto& p : g.positions) {
      const float radius = std::hypot(p.x, p.z);
      front |= radius < 1700;
      back |= radius > 1900;
      inRange &= radius > 1400 && glm::length(p) < 2300 && p.y > 0;
    }
    CHECK(front);
    CHECK(back);
    CHECK(inRange);
    const bool wind = track.meta.venueId == 4;
    CHECK(layout.skullEye.has_value() == wind);
    if (!wind) CHECK(std::any_of(g.uvs.begin(), g.uvs.end(), [](const auto& uv) { return uv.x != 0; }));
    const bool drift = std::any_of(g.colors.begin(), g.colors.end(), [](const auto& c) { return c.w != 0; });
    CHECK(drift == (layout.style == VenueStyle::ocean || layout.style == VenueStyle::desert));
    for (const auto& band : layout.atmosphere.skyBands) {
      CHECK(band.w == 1.0f);
      CHECK(std::isfinite(glm::length(band)));
    }
  }
}

TEST_CASE("voxel relief crosses the panorama seam without duplicate walls") {
  DecodedTrack track{};
  track.meta.venueId = 7;
  CHECK(buildVoxelHorizon(track).geometry.positions.empty());
  auto bg = std::make_shared<RaceBackdrop>();
  const int w = RaceBackdrop::frontWidth;
  for (int y = 30; y < 33; ++y)
    for (int x : {w - 1, 0, 1}) bg->front[y * w + x] = 100;
  track.backdrop = bg;
  auto g = buildVoxelHorizon(track).geometry;
  // The same relief away from the seam must require exactly as many faces.
  bg->front.fill(0);
  for (int y = 30; y < 33; ++y)
    for (int x : {12, 13, 14}) bg->front[y * w + x] = 100;
  CHECK(g.indices.size() == buildVoxelHorizon(track).geometry.indices.size());
  std::set<int> radii;
  for (const auto& p : g.positions) radii.insert(int(std::round(std::hypot(p.x, p.z))));
  CHECK(radii.size() >= 5);
}

TEST_CASE("Silence keeps the last row of violet dithering out of the planet's voxel shadow") {
  DecodedTrack track{};
  track.meta.venueId = 1;
  auto bg = std::make_shared<RaceBackdrop>();
  const int w = RaceBackdrop::backWidth;
  for (int x = 0; x < w; ++x) bg->back[21 * w + x] = 96 + 2 + (x & 1);
  bg->back[22 * w + 160] = 112 + 2;  // Same violet, now part of the planet.
  track.backdrop = bg;
  const auto horizon = buildVoxelHorizon(track);
  CHECK(horizon.sky[4].w == 1.0f);
  // One source pixel is a 3x3 slab. Nine front faces, twelve perimeter
  // walls, and four steps to the raised centre. No faces between neighbours.
  CHECK(horizon.geometry.indices.size() == (9 + 12 + 4) * 6);
}

TEST_CASE("Sand Ocean moves the feet of dust columns without moving adjacent dunes") {
  DecodedTrack track{};
  track.meta.venueId = 2;
  auto bg = std::make_shared<RaceBackdrop>();
  const int w = RaceBackdrop::backWidth;
  bg->back[42 * w + 10] = 97;
  bg->back[42 * w + 11] = 105;
  track.backdrop = bg;
  const auto horizon = buildVoxelHorizon(track);
  const auto& colors = horizon.geometry.colors;
  CHECK(std::any_of(colors.begin(), colors.end(), [](const auto& c) { return c.w < 0; }));
  CHECK(std::any_of(colors.begin(), colors.end(), [](const auto& c) { return c.w == 0; }));
}

TEST_CASE("Death Wind's moving searchlight stays on the luminous voxel in the skull") {
  for (int t : {3, 11}) {
    auto layout = buildVenueLayout(rom().decodeTrack(t));
    REQUIRE(layout.skullEye);
    const auto& g = layout.horizon;
    bool atEye = false;
    for (size_t i = 0; i + 3 < g.positions.size(); i += 4) {
      if (g.colors[i].b > 5 && glm::distance((g.positions[i] + g.positions[i + 2]) * 0.5f, *layout.skullEye) < 0.1f)
        atEye = true;
    }
    CHECK(atEye);
    const glm::vec3 a(2, 4, 20), b(1600, 7, 540);
    const auto initial = layout.skullBeam(a);
    layout.update(3.0, b.x, b.z);
    const auto later = layout.skullBeam(b);
    CHECK(later.direction.y > 0.5f);
    CHECK(glm::length(later.direction) == doctest::Approx(1));
    CHECK(later.direction != initial.direction);
    CHECK(layout.skullBeam(a).origin == initial.origin);
    CHECK(glm::distance(initial.origin - layout.horizonCenter(a), later.origin - layout.horizonCenter(b)) < 0.001f);
  }
  auto track = rom().decodeTrack(3);
  track.backdrop.reset();
  CHECK(buildVenueLayout(track).skullBeam({0, 0, 0}).direction == glm::vec3(0));
}

TEST_CASE("Mute City variants colour the same skyline with different cartridge palettes") {
  const auto day = buildVoxelHorizon(rom().decodeTrack(0));
  const auto night = buildVoxelHorizon(rom().decodeTrack(10));
  CHECK(day.geometry.positions == night.geometry.positions);
  CHECK(day.geometry.colors != night.geometry.colors);
  CHECK(day.sky != night.sky);
}

TEST_CASE("venue atmosphere follows the TS table and the Mute City I override") {
  const VenueLayout day = buildVenueLayout(rom().decodeTrack(0));  // Mute City I
  CHECK_FALSE(day.isNight);
  CHECK(day.atmosphere.bloom == doctest::Approx(0.23));
  CHECK(day.atmosphere.heightFog == doctest::Approx(0.006));
  CHECK(day.atmosphere.volumeHaze == doctest::Approx(0.009));
  const VenueLayout night = buildVenueLayout(rom().decodeTrack(10));  // Mute City III
  CHECK(night.isNight);
  CHECK(night.atmosphere.bloom == doctest::Approx(1.0));
  CHECK(night.atmosphere.volumeHaze == doctest::Approx(0.024));
  const VenueLayout wind = buildVenueLayout(rom().decodeTrack(3));
  CHECK(wind.atmosphere.windyFog);
  CHECK(wind.atmosphere.groundFog == doctest::Approx(0.68));
  const VenueLayout fire = buildVenueLayout(rom().decodeTrack(14));
  CHECK(fire.atmosphere.haze == doctest::Approx(1.0));
  CHECK(fire.floorEmissiveIntensity == 3);
  CHECK(fire.lavaGlowPixels.size() == 64 * 64 * 4);
}

TEST_CASE("venue motion fills its instances and wraps around the player") {
  for (int t : {0, 1, 3, 8, 14}) {
    CAPTURE(t);
    VenueLayout L = buildVenueLayout(rom().decodeTrack(t));
    VenueMotion& m = *L.motion;
    m.update(12.5, 1000, 600);
    CHECK(m.colorsDirty);
    CHECK(m.count > 0);
    CHECK(m.count <= m.matrices.size());
    const bool traffic = L.style == VenueStyle::city || L.style == VenueStyle::port || L.style == VenueStyle::silence;
    if (traffic) CHECK(m.count == 72 * 5);
    if (!traffic && L.style != VenueStyle::wind) {
      CHECK(m.count == 440);
      for (uint32_t i = 0; i < m.count; i++) {
        CHECK(std::abs(m.matrices[i][3].x - 1000) <= 117.5 + 1e-3);
        CHECK(std::abs(m.matrices[i][3].z - 600) <= 117.5 + 1e-3);
      }
    }
    m.update(13.0, 1000, 600);
    CHECK_FALSE(m.colorsDirty);
  }
}

TEST_CASE("searchlights sweep upward from their glow caps") {
  VenueLayout L = buildVenueLayout(rom().decodeTrack(6));  // Port Town I
  REQUIRE(L.hasSearchlights);
  L.update(3.0, 0, 0);
  for (size_t i = 0; i < L.sweeps.size(); i++) {
    const glm::mat4& m = L.searchlights.matrices[i];
    // The cone axis (-Y of the instance) points up.
    CHECK(-m[1].y > 0);
    CHECK(m[3].y == doctest::Approx(L.sweeps[i].y));
  }
}

TEST_CASE("floodlights ramp up on the road, none switches on") {
  for (int t = 0; t < 15; t++) {
    CAPTURE(t);
    const DecodedTrack track = rom().decodeTrack(t);
    const std::vector<Floodlight> floods = buildVenueLayout(track).floodlights;
    REQUIRE_FALSE(floods.empty());
    std::map<const Floodlight*, float> last;
    float maxJump = 0, peak = 0;
    const auto& cps = track.checkpoints;
    for (size_t i = 0; i < cps.size(); i++) {
      const glm::dvec2 a(cps[i].x * WORLD_SCALE, cps[i].y * WORLD_SCALE);
      const auto& n = cps[(i + 1) % cps.size()];
      const glm::dvec2 b(n.x * WORLD_SCALE, n.y * WORLD_SCALE);
      const int steps = std::max(1, int(std::ceil(glm::length(b - a) / 2)));  // about one 60 fps frame of racing
      for (int k = 0; k < steps; k++) {
        const glm::dvec2 p = glm::mix(a, b, double(k) / steps);
        std::map<const Floodlight*, float> now;
        for (const NearFlood& f : nearestFloods(floods, p.x, p.y)) now[f.light] = f.fade;
        for (const Floodlight& f : floods) {
          if (i || k) maxJump = std::max(maxJump, std::abs(now[&f] - last[&f]));
          peak = std::max(peak, now[&f]);
        }
        last = now;
      }
    }
    CHECK(maxJump < 0.05f);
    CHECK(peak > 0.99f);
  }
}
