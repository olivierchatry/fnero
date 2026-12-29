#pragma once
// The end of the player's machine (C++ only; the CPU machines never explode). The hull breaks along
// jagged cuts into pieces made of its own voxels. They hang in the air for a moment, then fall on the
// road, or past its edge into the void, while the cuts cool down and the reactor dies.
//
// Contract:
// - breakHull(): pure CPU, some 60 ms: once per race while it loads, not when the machine explodes.
// - Wreck: pure CPU. start() with the hull's world matrix on the frame it explodes, then update() every
//   frame. It only reads the race: the pieces follow the racer's own glide to a stop.
// - WreckRenderer: upload() outside passes, then drawShadowCasters() and drawOpaque() in theirs.
#include <cstdint>
#include <functional>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <random>
#include <vector>

#include "gfx/material.h"
#include "gfx/mesh.h"
#include "gfx/pass.h"
#include "rom/sprite_hull.h"

namespace fnero {

struct WreckPiece {
  // Around its own centre, in world units. uv.x: how hot the voxel is after the blast, 0 paint .. 1 cut;
  // uv.y: which row of the heat texture it flickers with.
  gfx::Geometry geometry;
  glm::dvec3 centre, half;  // its box, from the hull's origin
  std::vector<glm::dvec3> feet;  // its outermost corners, around its centre: what it can stand on
  size_t voxels = 0;
};

struct WreckParts {
  struct Chip {
    glm::dvec3 at, color;
  };
  std::vector<WreckPiece> pieces;  // the first is the keel, with the reactor
  std::vector<Chip> chips;         // painted voxels of the skin, for the loose cubes
  double voxel = 0;                // their size, world units
};

// `voxel`: world size of one voxel of `hull`. The pieces are twice as coarse.
WreckParts breakHull(const Hull& hull, double voxel);

/** Colour of a glowing voxel, linear HDR: 1 white hot, 0.6 orange, 0.3 dull red, 0 dark. */
glm::vec3 heatColor(double heat);
/** World matrix of a unit box drawn out along its way `v` (units/s), as a spark looks to a camera. */
glm::dmat4 streakMatrix(const glm::dvec3& pos, const glm::dvec3& v, double thick, double exposure);

class Wreck {
 public:
  using Ground = std::function<double(double x, double z)>;  // height of what a falling piece meets

  struct Body {
    glm::dvec3 pos{0.0}, vel{0.0}, spin{0.0};
    glm::dquat turn{1, 0, 0, 0};
    double carry = 1, trail = 0;
    bool landed = false;
  };
  struct Cube {
    enum Kind : uint8_t { fire, spark, chip, ember } kind = fire;
    glm::dvec3 pos{0.0}, vel{0.0}, color{1.0};
    double tilt = 0, yaw = 0, spin = 0, size = 0, age = 0, life = 0, heat = 0, drag = 0, gravity = 0, carry = 1;
  };
  static constexpr size_t MAX_CUBES = 3200;

  explicit Wreck(WreckParts parts);
  bool active() const { return active_; }
  void clear();
  /** hull: the hull's world matrix. engine: its engine colour, for the flash. */
  void start(const glm::dmat4& hull, const glm::dvec3& engine);
  /** origin: where the racer is now. dt = 0 (a paused race) changes nothing. */
  void update(double dt, const glm::dvec3& origin, const glm::dvec2& wind, const Ground& ground);

  double age() const { return age_; }                        // seconds since the explosion
  const glm::dvec3& heart() const { return bodies_[0].pos; }  // the keel
  glm::vec3 light() const;                                   // what the fire gives off: a point light, in candela
  double kick() const { return kick_; }                       // a detonation in the last update(), 0..1
  double glow() const;                                       // heat of the cuts
  const WreckParts& parts() const { return parts_; }
  const std::vector<Body>& bodies() const { return bodies_; }
  const std::vector<Cube>& cubes() const { return cubes_; }

 private:
  double random() { return double(rng_() >> 11) * 0x1.0p-53; }
  double random(double low, double high) { return low + (high - low) * random(); }
  glm::dvec3 randomDirection();
  Cube& spawn(Cube::Kind kind, const glm::dvec3& pos, const glm::dvec3& vel);
  void fireball(const glm::dvec3& at, int count, double speed, double size);
  void sparks(const glm::dvec3& at, int count, double speed, double heat);
  void ember(const glm::dvec3& at, double heat);

  WreckParts parts_;
  std::vector<Body> bodies_;
  std::vector<Cube> cubes_;
  size_t cursor_ = 0;
  bool active_ = false;
  double age_ = 0, time_ = 0, emberDebt_ = 0;  // time_ runs slower than age_ while the pieces hang
  double kick_ = 0;
  double hitBottom_ = 0;                       // age at which the keel met the ground far below the road, or 0
  glm::dvec3 origin_{0.0}, engine_{1.0};
  std::mt19937_64 rng_{0xdead};
};

class WreckRenderer {
 public:
  WreckRenderer() = default;
  WreckRenderer(gfx::Device& dev, const WreckParts& parts);
  void upload(const Wreck& wreck, const glm::vec3& camera);
  void drawShadowCasters(gfx::Pass& pass, const gfx::RenderTarget& target, gfx::MeshRenderer& renderer) const;
  void drawOpaque(gfx::Pass& pass, const gfx::RenderTarget& target, gfx::MeshRenderer& renderer) const;

 private:
  std::vector<gfx::Mesh> pieces_;
  std::vector<glm::mat4> matrices_;
  gfx::InstancedMesh painted_, glowing_;
  gfx::Texture heat_;  // u: heat of the voxel, v: rows that flicker apart
};

}  // namespace fnero
