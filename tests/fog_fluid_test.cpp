// The air around the ships (render/fog_fluid.h), run on the real GPU. No TS counterpart.
#include <SDL3/SDL.h>
#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <glm/gtc/packing.hpp>
#include <vector>

#include "gfx/capture.h"
#include "gfx/device.h"
#include "render/fog_fluid.h"
#include "render/voxel_environment.h"
#include "rom/fzero_rom_parser.h"

using namespace fnero;

namespace {
constexpr double SPEED = 115;           // units/s, about full speed
constexpr glm::dvec3 START{200, 0.75, 400};

// What the air looks like after a flight toward -z that ends at `ship`.
struct Wake {
  std::vector<uint8_t> air, wake;
  glm::vec3 origin, ship;
  static glm::vec4 texel(const std::vector<uint8_t>& raw, glm::ivec3 c) {
    const auto* h = reinterpret_cast<const uint16_t*>(raw.data()) + size_t((c.z * FOG_CELLS.y + c.y) * FOG_CELLS.x + c.x) * 4;
    return {glm::unpackHalf1x16(h[0]), glm::unpackHalf1x16(h[1]), glm::unpackHalf1x16(h[2]), glm::unpackHalf1x16(h[3])};
  }
  // How far the air at a place right of, above and behind the ship has moved since it was calm.
  glm::vec3 moved(float right, float y, float behind) const {
    const glm::ivec3 c((glm::vec3(ship.x + right, y, ship.z + behind) - origin) / float(FOG_CELL));
    return glm::vec3(texel(air, glm::clamp(c, glm::ivec3(0), FOG_CELLS - 1)));
  }
  // How much the fog there is gathered: 0 in calm fog, -1 where there is none left.
  float gathered(float right, float y, float behind) const {
    const glm::ivec3 c((glm::vec3(ship.x + right, y, ship.z + behind) - origin) / float(FOG_CELL));
    return texel(wake, glm::clamp(c, glm::ivec3(0), FOG_CELLS - 1)).r;
  }
};

// Flies for half a second over an endless road, with `load` on both wings.
Wake fly(gfx::Device& dev, double fps, float load, glm::dvec2 wind = {0, 0}, bool wall = false, glm::vec4 cockpit = {}) {
  FogFluid fog(dev);
  fog.wind = wind;
  DecodedTrack track{};
  track.bounds = {0, 200, 0, 511};
  track.tiles.assign(1024 * 512, 0x82);
  VenueLayout venue;
  if (wall) venue.placements.push_back({START.x + 8, 5, START.z, 6, 10, 200, 0, false});  // starts 5 units to the right
  fog.setGround(track, venue);
  glm::dvec3 ship = START;
  const double step = SPEED / fps;
  for (int i = 0; i < int(fps / 2); i++) {
    ship.z -= step;
    const FogShip s{glm::vec3(ship), {1, 0, 0}, {0, 0, -1}, {0, 0, float(-step)}, 1, load, load, cockpit};
    fog.step(1 / fps, {ship.x, 0, ship.z}, {&s, load > 0 ? 1u : 0u});
  }
  Wake w{gfx::downloadTexture(dev, fog.air()), gfx::downloadTexture(dev, fog.wake()), fog.origin, glm::vec3(ship)};
  REQUIRE(!w.air.empty());
  REQUIRE(!w.wake.empty());
  const gfx::HalfFloatStats a = gfx::checkHalfFloat(w.air), b = gfx::checkHalfFloat(w.wake);
  CHECK(a.nan + a.inf + b.nan + b.inf == 0);
  return w;
}
}  // namespace

TEST_CASE("the air rolls up behind the wings, and only there") {
#ifdef __EMSCRIPTEN__
  MESSAGE("skipped, no GPU in Node");
  return;
#endif
  SDL_SetHint(SDL_HINT_MAC_BACKGROUND_APP, "1");
  struct Video {
    bool on = SDL_InitSubSystem(SDL_INIT_VIDEO);
    ~Video() { SDL_QuitSubSystem(SDL_INIT_VIDEO); }
  } video;
  gfx::Device dev;
  if (video.on) dev.gpu = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_MSL, false, nullptr);
  if (!dev.gpu) {
    MESSAGE("skipped, no GPU here: " << SDL_GetError());
    return;
  }
  dev.msl = (SDL_GetGPUShaderFormats(dev.gpu) & SDL_GPU_SHADERFORMAT_MSL) != 0;

  // Calm fog drifts with the wind without a ripple.
  const Wake calm = fly(dev, 60, 0, {20, -9});
  float ripple = 0;
  for (int z = 0; z < FOG_CELLS.z; z++)
    for (int y = 0; y < FOG_CELLS.y; y++)
      for (int x = 0; x < FOG_CELLS.x; x++) ripple = std::max(ripple, glm::length(glm::vec3(Wake::texel(calm.air, {x, y, z}))));
  CHECK(ripple < 0.01f);

  // Behind the ship (its wingtips are 2.4 out, 1.2 above the road) the air turns up on the outside of each tip
  // and down on the inside.
  const Wake w = fly(dev, 60, 1);
  for (float side : {-1.0f, 1.0f}) CHECK(w.moved(side * 3.6f, 1.2f, 6).y > w.moved(side * 1.4f, 1.2f, 6).y + 0.5f);
  CHECK(glm::length(w.moved(0, 1.2f, -12)) < 0.05f);  // nothing yet ahead of the ship

  // It gathers the fog at the tips and leaves a clear lane, but adds no fog and leaves the rest alone.
  for (float side : {-1.0f, 1.0f}) {
    CHECK(w.gathered(side * 2.4f, 1.2f, 6) > 0.3f);
    CHECK(std::abs(w.gathered(side * 12, 1.2f, 6)) < 0.01f);
  }
  CHECK(w.gathered(0, 1, 6) < -0.8f);
  CHECK(w.gathered(0, 1, 10) < -0.6f);
  CHECK(w.gathered(0, 1, -6) == 0);
  float thickest = 0;
  for (int z = 0; z < FOG_CELLS.z; z++)
    for (int y = 0; y < FOG_CELLS.y; y++)
      for (int x = 0; x < FOG_CELLS.x; x++) thickest = std::max(thickest, Wake::texel(w.air, {x, y, z}).a);
  CHECK(thickest <= 1.11f);  // the thickest bank of ambientFog()

  // The wake is the same at every frame rate.
  const Wake fast = fly(dev, 120, 1);
  float apart = 0, size = 0;
  for (float behind = 2; behind < 20; behind += 0.8f)
    for (float right = -5; right <= 5; right += 0.8f)
      for (float y = 0.3f; y < 4; y += 0.4f) {
        apart += glm::length(w.moved(right, y, behind) - fast.moved(right, y, behind));
        size += glm::length(w.moved(right, y, behind));
      }
  CHECK(size > 0);
  CHECK(apart < size * 0.25f);

  // A building stops it.
  const Wake walled = fly(dev, 60, 1, {0, 0}, true);
  float open = 0, inside = 0;
  for (float behind = 6; behind < 24; behind += 0.8f)
    for (float y = 0.6f; y < 3; y += 0.4f) {
      open = std::max(open, glm::length(w.moved(6.5f, y, behind)));
      inside = std::max(inside, glm::length(walled.moved(6.5f, y, behind)));
    }
  CHECK(open > 0.3f);
  CHECK(inside < 0.05f);

  // A cockpit parts the air: up over its top, out along its sides. Behind it the air closes again.
  const glm::vec4 cockpit{0.9f, 2.3f, 2, -0.6f};
  const Wake bare = fly(dev, 60, 0.01f), parted = fly(dev, 60, 0.01f, {0, 0}, false, cockpit);
  const auto by = [&](float right, float y, float behind) { return parted.moved(right, y, behind) - bare.moved(right, y, behind); };
  const float top = START.y + cockpit.y;
  CHECK(by(0, top + 0.2f, 0).y > 0.25f);
  for (float side : {-1.0f, 1.0f}) CHECK(by(side * 1.2f, top - 0.6f, 0).x * side > 0.15f);
  CHECK(by(0, top + 0.2f, 5).y < by(0, top + 0.2f, 0).y * 0.6f);
  CHECK(glm::length(by(0, top, -5)) < 0.05f);

  // The box goes along into a jump and never sinks into the road.
  FogFluid fog(dev);
  fog.step(0.01, {0, 30, 0}, {});
  CHECK(fog.origin.y + FOG_CELLS.y * FOG_CELL / 2 == doctest::Approx(30).epsilon(0.02));
  fog.step(0.01, {0, -40, 0}, {});
  CHECK(fog.origin.y == doctest::Approx(-1.6));
  dev.submitAndWait();
}
