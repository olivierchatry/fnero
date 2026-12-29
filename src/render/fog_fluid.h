#pragma once
// The air around the player as a GPU fluid ("stable fluids", Stam). Began as src/render/fogFluid.ts, a
// flat 256x256 sheet; here it is a 3D box, so that the fog can roll up behind the wings, spill over the
// ships and flow around buildings. Passes: shaders/fog_*.comp. Drawn by shaders/volume_march.frag.
//
// Contract:
// - setGround() once per track: what is solid (the road, the buildings, the floodlight masts).
// - step(dt, focus, ships, blasts) moves the air by dt. The box is centred on the focus, but never sinks into
//   the ground. It records compute passes into Device::cmd(): call it outside any open gfx::Pass, before the
//   passes that draw the fog.
// - air(): how far (xyz, world units) the air in a cell has been carried from where it was calm, and the
//   ground fog in it (a). wake(): r how much the ships have gathered that fog (-1 cleared, 0 calm),
//   g exhaust heat. Ships never add fog. Cell i is centred on origin + (i + 0.5) * FOG_CELL.
#include <array>
#include <glm/glm.hpp>
#include <span>

#include "gfx/pipeline.h"
#include "gfx/resources.h"

namespace fnero {

struct DecodedTrack;
struct VenueLayout;

inline constexpr glm::ivec3 FOG_CELLS{160, 20, 160};
inline constexpr double FOG_CELL = 0.4;  // world units: the box is 64 x 8 x 64

/** A machine flying through the fog. */
struct FogShip {
  glm::vec3 pos, right, forward;  // hull centre and axes
  glm::vec3 moved;                // since the last step
  float thrust;                   // exhaust, 0..2.4
  float loadLeft, loadRight;      // how hard each wing works, 0..1.5
  // Of the hull, from its centre: half the width, the height, and where (forwards) it begins and ends.
  // Zero width: no cockpit.
  glm::vec4 cockpit{0.0f};
};

/** Air thrown outwards at once: a landing, a crash, an explosion. */
struct FogBlast {
  glm::vec3 pos;
  float radius, speed, heat;
};

class FogFluid {
 public:
  explicit FogFluid(gfx::Device& dev);

  glm::dvec2 wind{3, 1.5};
  glm::dvec2 windOffset{0.0};  // how far the wind has blown since the start
  glm::vec3 origin{0.0f};      // world position of the box's low corner

  const gfx::Texture& air() const { return air_[read_]; }
  const gfx::Texture& wake() const { return wake_[read_]; }
  void setGround(const DecodedTrack& track, const VenueLayout& venue);
  /** Forget the previous track: the next step starts from calm fog. */
  void reset() { fresh_ = true; }
  void step(double dt, const glm::dvec3& focus, std::span<const FogShip> ships, std::span<const FogBlast> blasts = {});

 private:
  struct Uniforms;
  // One slice of a frame: it ends at `at` (0..1) of the ships' way and covers `part` of it.
  void substep(double dt, float at, float part, const glm::dvec3& focus, std::span<const FogShip> ships,
               std::span<const FogBlast> blasts);
  gfx::Device& dev_;
  gfx::Texture ground_;
  glm::vec4 groundRect_{0.0f};  // world corner, 1 / world size
  std::array<gfx::Texture, 2> vel_, air_, wake_, pressure_;
  gfx::Texture curl_, div_, flow_;
  gfx::ComputePipeline curlP_, forces_, divP_, pressP_, gradP_, advect_;
  glm::dvec3 corner_{0.0};  // of the box, in cells of the drifting air
  int read_ = 0;
  bool fresh_ = true;
  double time_ = 0;
};

}  // namespace fnero
