#pragma once
// Port of src/render/voxelParticles.ts.
//
// - VoxelParticleSystem (pure logic, no GPU): particle state plus the InstancedMesh's CPU data
//   (instanceMatrix as Float32 mat4s, instanceColor) exactly as the TS writes it.
// - VoxelParticleMesh (GPU): THREE.InstancedMesh(BoxGeometry(1,1,1), MeshBasicMaterial(white),
//   MAX_PARTICLES); upload() streams whatever the system flagged `needsUpdate`, draw() renders it in
//   the opaque pass (frustumCulled = false).
// Math.random is a per-system std::mt19937 with a fixed seed (reproducible tests and captures).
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

inline constexpr int MAX_PARTICLES = 900;

class VoxelParticleSystem {
 public:
  VoxelParticleSystem();

  void spawn(double x, double y, double z, double vx, double vy, double vz, uint32_t colorHex, double size,
             double maxAge, double gravity = -18, double glow = 1);
  void emitSparks(double x, double y, double z, int count, Carry carry = STILL, double intensity = 1);
  /** Matte puffs kicked up from the road surface. They drag, so they trail out from under the hull. */
  void emitDust(double x, double y, double z, int count, Carry carry = STILL);
  void emitExplosion(double x, double y, double z, uint32_t shipColorHex, int count = 90, Carry carry = STILL);
  void emitPitHeal(double x, double y, double z, Carry carry = STILL);
  void clear();
  void update(double dt);

  // mesh.getMatrixAt / the instance attributes.
  const glm::mat4& getMatrixAt(int index) const { return instanceMatrix[index]; }
  std::vector<glm::mat4> instanceMatrix;
  std::vector<glm::vec3> instanceColor;
  bool matrixNeedsUpdate = false, colorNeedsUpdate = false;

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
  };
  double random();  // Math.random()

  std::vector<VoxelParticle> particles;
  Object3D dummy;
  int cursor = 0;
  std::mt19937_64 rng{0x5eed};
};

class VoxelParticleMesh {
 public:
  VoxelParticleMesh() = default;
  explicit VoxelParticleMesh(gfx::Device& dev);
  // Outside passes: uploads the instance data the system flagged and clears the flags.
  void upload(VoxelParticleSystem& system);
  void draw(gfx::Pass& pass, const gfx::RenderTarget& target, gfx::MeshRenderer& renderer) const;

  gfx::InstancedMesh mesh;
  gfx::BasicMaterial mat;  // MeshBasicMaterial({ color: 0xffffff })
};

}  // namespace fnero
