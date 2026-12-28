#include "render/voxel_particles.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace fnero {

namespace {
constexpr double PI = 3.141592653589793;
// Debris keeps most of the machine's speed. Without it the chase camera, 13 units
// behind at over 100 units/s, passes every impact within a few frames.
constexpr double CARRY = 0.92;
constexpr double DUST_CARRY = 0.78;
// Matrix4().makeScale(0, 0, 0)
const glm::mat4 ZERO = glm::mat4(glm::vec4(0), glm::vec4(0), glm::vec4(0), glm::vec4(0, 0, 0, 1));
}  // namespace

double VoxelParticleSystem::random() { return std::uniform_real_distribution<double>(0.0, 1.0)(rng); }

/**
 * High-performance InstancedMesh 3D voxel particle system:
 * renders sparks, boost trails, pit recharge voxels, Death Wind streaks,
 * jump dust, and dramatic 120-cube hovercraft & mine shatter explosions!
 */
VoxelParticleSystem::VoxelParticleSystem()
    : instanceMatrix(MAX_PARTICLES, ZERO), instanceColor(MAX_PARTICLES, glm::vec3(1.0f)), particles(MAX_PARTICLES) {
  matrixNeedsUpdate = true;
  colorNeedsUpdate = true;
}

void VoxelParticleSystem::spawn(double x, double y, double z, double vx, double vy, double vz, uint32_t colorHex,
                                double size, double maxAge, double gravity, double glow) {
  VoxelParticle& p = particles[cursor];
  cursor = (cursor + 1) % MAX_PARTICLES;
  p.active = true;
  p.x = x, p.y = y, p.z = z;
  p.vx = vx, p.vy = vy, p.vz = vz;
  p.rx = random() * 6;
  p.ry = random() * 6;
  p.vrx = (random() - 0.5) * 14;
  p.vry = (random() - 0.5) * 14;
  p.size = size;
  p.age = 0;
  p.maxAge = maxAge;
  p.gravity = gravity;
  // glow > 1 pushes the colour into HDR so the bloom pass picks it up.
  p.color = colorFromHex(colorHex) * glow;
}

void VoxelParticleSystem::emitSparks(double x, double y, double z, int count, Carry carry, double intensity) {
  const std::array<uint32_t, 4> cols{0xffffff, 0xffee55, 0xffaa22, 0xff7711};
  for (int i = 0; i < count; i++) {
    const double a = random() * PI * 2;
    const double spd = (2 + random() * 9) * intensity;
    // Arguments are evaluated in order, like JS (each Math.random() call in sequence).
    const double px = x + (random() - 0.5) * 0.6;
    const double py = y + random() * 0.5;
    const double pz = z + (random() - 0.5) * 0.6;
    const double vx = carry.x * CARRY + std::cos(a) * spd;
    const double vy = 3 + random() * 9 * intensity;
    const double vz = carry.z * CARRY + std::sin(a) * spd;
    const double size = 0.16 + random() * 0.26;
    const double maxAge = 0.35 + random() * 0.4;
    spawn(px, py, pz, vx, vy, vz, cols[i % cols.size()], size, maxAge, -28, 4);
  }
}

void VoxelParticleSystem::emitDust(double x, double y, double z, int count, Carry carry) {
  for (int i = 0; i < count; i++) {
    const double a = random() * PI * 2;
    const double spd = 3 + random() * 6;
    const double vx = carry.x * DUST_CARRY + std::cos(a) * spd;
    const double vy = 1.5 + random() * 3;
    const double vz = carry.z * DUST_CARRY + std::sin(a) * spd;
    const double size = 0.35 + random() * 0.45;
    const double maxAge = 0.35 + random() * 0.35;
    spawn(x + std::cos(a) * 1.8, y, z + std::sin(a) * 1.8, vx, vy, vz, i % 2 ? 0x9a9184 : 0x6e675d, size, maxAge, -4);
  }
}

void VoxelParticleSystem::emitExplosion(double x, double y, double z, uint32_t shipColorHex, int count, Carry carry) {
  const std::array<uint32_t, 6> cols{shipColorHex, 0xff5500, 0xffcc22, 0xffffff, 0xff2200, 0x333844};
  for (int i = 0; i < count; i++) {
    const double theta = random() * PI * 2;
    const double phi = random() * PI * 0.65;
    const double spd = 8 + random() * 28;
    const double px = x + (random() - 0.5) * 2.4;
    const double py = y + 0.8 + random() * 1.6;
    const double pz = z + (random() - 0.5) * 2.4;
    const double size = 0.55 + random() * 0.65;
    const double maxAge = 0.7 + random() * 0.8;
    spawn(px, py, pz, carry.x * CARRY + std::cos(theta) * std::sin(phi) * spd, 6 + std::cos(phi) * spd * 0.9,
          carry.z * CARRY + std::sin(theta) * std::sin(phi) * spd, cols[i % cols.size()], size, maxAge, -32,
          i % 6 == 5 ? 1 : 2.2);
  }
}

void VoxelParticleSystem::emitPitHeal(double x, double y, double z, Carry carry) {
  const std::array<uint32_t, 3> cols{0xff55dd, 0x55ffee, 0xffffff};
  for (int i = 0; i < 6; i++) {
    const double px = x + (random() - 0.5) * 4.5;
    const double pz = z + (random() - 0.5) * 4.5;
    const double vx = carry.x * CARRY + (random() - 0.5) * 2;
    const double vy = 6 + random() * 7;
    const double vz = carry.z * CARRY + (random() - 0.5) * 2;
    spawn(px, y + 0.2, pz, vx, vy, vz, cols[i % cols.size()], 0.4, 0.45, 2, 2);
  }
}

void VoxelParticleSystem::clear() {
  for (int i = 0; i < MAX_PARTICLES; i++) {
    particles[i].active = false;
    instanceMatrix[i] = ZERO;
  }
  matrixNeedsUpdate = true;
}

void VoxelParticleSystem::update(double dt) {
  bool anyChanged = false;
  for (int i = 0; i < MAX_PARTICLES; i++) {
    VoxelParticle& p = particles[i];
    if (!p.active) continue;
    anyChanged = true;
    p.age += dt;
    if (p.age >= p.maxAge) {
      p.active = false;
      dummy.scale = glm::dvec3(0.0);
      instanceMatrix[i] = glm::mat4(dummy.matrix());
      continue;
    }

    p.vy += p.gravity * dt;
    p.x += p.vx * dt;
    p.y += p.vy * dt;
    p.z += p.vz * dt;
    // Bounce particles off road deck y=0
    if (p.y < 0.15 && p.vy < 0 && p.gravity < -5) {
      p.y = 0.15;
      p.vy *= -0.42;
      p.vx *= 0.78;
      p.vz *= 0.78;
    }
    p.rx += p.vrx * dt;
    p.ry += p.vry * dt;

    const double lifeFrac = 1 - p.age / p.maxAge;
    const double sc = p.size * std::max(0.05, lifeFrac);
    dummy.position = {p.x, p.y, p.z};
    dummy.rotation = {p.rx, p.ry, 0};
    dummy.scale = glm::dvec3(sc);
    instanceMatrix[i] = glm::mat4(dummy.matrix());
    instanceColor[i] = glm::vec3(p.color);
  }
  if (anyChanged) {
    matrixNeedsUpdate = true;
    colorNeedsUpdate = true;
  }
}

// --- GPU ------------------------------------------------------------------------------------------

VoxelParticleMesh::VoxelParticleMesh(gfx::Device& dev) : mesh(dev, gfx::boxGeometry(1, 1, 1), MAX_PARTICLES) {
  mat.color = glm::vec3(1.0f);
}

void VoxelParticleMesh::upload(VoxelParticleSystem& system) {
  if (!system.matrixNeedsUpdate && !system.colorNeedsUpdate) return;
  for (int i = 0; i < MAX_PARTICLES; i++) {
    mesh.setMatrixAt(i, system.instanceMatrix[i]);
    mesh.setColorAt(i, system.instanceColor[i]);
  }
  mesh.upload();
  system.matrixNeedsUpdate = system.colorNeedsUpdate = false;
}

void VoxelParticleMesh::draw(gfx::Pass& pass, const gfx::RenderTarget& target, gfx::MeshRenderer& renderer) const {
  renderer.draw(pass, target, mesh, glm::mat4(1.0f), mat);
}

}  // namespace fnero
