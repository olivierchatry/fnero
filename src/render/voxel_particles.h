#pragma once
// - VoxelParticleSystem (pure logic, no GPU): sparks, dust and debris, with their instance data.
// - VoxelParticleMesh (GPU): draws them as unlit cubes in the opaque pass.
// The random numbers come from a fixed seed: reproducible tests and captures.
#include <cstdint>
#include <glm/glm.hpp>
#include <random>
#include <vector>

#include "gfx/material.h"
#include "gfx/mesh.h"
#include "gfx/pass.h"
#include "render/object3d.h"

namespace fnero {

/** Ground velocity of the machine that caused an effect, in world units per second. */
struct Carry {
  double x, z;
};
inline constexpr Carry STILL{0, 0};

inline constexpr int MAX_PARTICLES = 1800;

class VoxelParticleSystem {
 public:
  VoxelParticleSystem();

  void spawn(double x, double y, double z, double vx, double vy, double vz, uint32_t colorHex, double size,
             double maxAge, double gravity = -18, double glow = 1);
  /** An impact: hot metal flies off all round, in streaks and a few heavier drops. */
  void emitSparks(double x, double y, double z, int count, Carry carry = STILL, double intensity = 1);
  /** Metal that rubs on metal: streaks that fly off behind the contact, `carry` being its velocity. */
  void emitGrind(double x, double y, double z, int count, Carry carry, double intensity = 1);
  /** Matte puffs kicked up from the road surface. They drag, so they trail out from under the hull. */
  void emitDust(double x, double y, double z, int count, Carry carry = STILL);
  void emitExplosion(double x, double y, double z, uint32_t shipColorHex, int count = 90, Carry carry = STILL);
  void emitPitHeal(double x, double y, double z, Carry carry = STILL);
  void clear();
  /** view: velocity of what the camera follows; the sparks streak against it. eye: none in the face. */
  void update(double dt, Carry view = STILL, const glm::dvec3& eye = glm::dvec3(1e9));

  // Instance data of the particles alive after the last update().
  std::vector<glm::mat4> matrices;
  std::vector<glm::vec3> colors;

 private:
  struct VoxelParticle {
    bool active = false;
    double x = 0, y = 0, z = 0;
    double vx = 0, vy = 0, vz = 0;
    double rx = 0, ry = 0, vrx = 0, vry = 0;
    double size = 0.4;
    double age = 0;
    double maxAge = 1;
    double gravity = 0;
    glm::dvec3 color{1.0};
    double heat = 0;     // > 0: a spark, which cools down as it flies. See heatColor()
    bool pops = false;  // it bursts into a star at the end
  };
  void spark(const glm::dvec3& pos, const glm::dvec3& vel, double size, double maxAge, double heat, bool pops = false);
  double random();  // Math.random()

  std::vector<VoxelParticle> particles;
  int cursor = 0;
  std::mt19937_64 rng{0x5eed};
};

class VoxelParticleMesh {
 public:
  VoxelParticleMesh() = default;
  explicit VoxelParticleMesh(gfx::Device& dev);
  void upload(const VoxelParticleSystem& system);  // outside passes
  void draw(gfx::Pass& pass, const gfx::RenderTarget& target, gfx::MeshRenderer& renderer) const;

  gfx::InstancedMesh mesh;
  gfx::BasicMaterial mat;  // MeshBasicMaterial({ color: 0xffffff })
};

}  // namespace fnero
