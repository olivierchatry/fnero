#pragma once
// - buildVoxelHovercraft (pure CPU, no GPU device): the rig's transform nodes, the greedy-meshed hull
//   and rudder geometries, the contact shadow disc, its materials and the Thrusters.
// - MachineRenderer (GPU): uploads rigs and draws them: hull and rudders, then the transparent contact
//   shadow and thruster meshes sorted by renderOrder and depth.
//
// Per frame:
//   orientMachine(rig, pose); rig.body.position.y = ...; rig.shadow.scale/visible = ...;
//   rig.setThrust(throttle, boost, timeSec, altitude);
//   rig.updateMatrixWorld();
//   machines.upload(rig);                    // outside passes: first-use meshes + trail stream
//   shadow pass: machines.drawShadowCaster(...); main pass: machines.drawOpaque(...) for every rig,
//   then machines.drawTransparent(pass, hdr, meshRenderer, camera, rigs) after the opaque scene.
#include <cstdint>
#include <functional>
#include <glm/glm.hpp>
#include <memory>
#include <span>
#include <vector>

#include "gfx/material.h"
#include "gfx/math.h"
#include "gfx/mesh.h"
#include "gfx/pass.h"
#include "render/object3d.h"
#include "render/thrusters.h"
#include "rom/fzero_rom_parser.h"
#include "rom/machine_hulls.h"

namespace fnero {

// A mesh of the rig: its node and (shared, immutable) geometry.
struct RigMesh : Object3D {
  std::shared_ptr<const gfx::Geometry> geometry;
};

struct VoxelHovercraftGpu;  // GPU copies, created by MachineRenderer::upload

struct VoxelHovercraftRig {
  VoxelHovercraftRig();
  ~VoxelHovercraftRig();
  VoxelHovercraftRig(const VoxelHovercraftRig&) = delete;  // thrusters point at root and body
  VoxelHovercraftRig& operator=(const VoxelHovercraftRig&) = delete;

  Object3D root;
  Object3D body;               // child of root; scaled to fitWidth
  RigMesh hull;                // child of body
  std::vector<RigMesh> rudders;  // children of hull
  RigMesh shadow;              // child of root, transparent
  Thrusters thrusters;
  gfx::StandardMaterial hullMat;
  gfx::BasicMaterial shadowMat;
  uint32_t primaryHex = 0;
  glm::vec4 cockpit{0.0f};       // cockpitOf(), world units
  int32_t model = -1;            // free for the scene

  // Hull.geometry and the rudders' geometries are meshed from machineHullFine()
  // (once per model, see prewarmVoxelHovercrafts).
  // These are the same parts meshed from machineHull() at the original resolution, in the same node
  // space (identical pivots). MachineRenderer draws them instead while `fineDetail` is false: a far
  // machine keeps the original voxels rather than aliasing its finer steps (see selectDetail).
  std::shared_ptr<const gfx::Geometry> hullCoarse;
  std::vector<std::shared_ptr<const gfx::Geometry>> ruddersCoarse;
  double fineVoxelSize = 0;  // world size of one fine voxel (body scale included)
  bool fineDetail = true;
  bool pinFine = false;  // the scene's player: always the fine hull, at any resolution
  bool ghost = false;    // half transparent, without a sun shadow

  /** One thruster assembly per ROM jet (nozzle, flame, halo). */
  /** Live engine colour (team hue, shifted toward ice-blue while boosting). */
  const glm::dvec3& engineColor() const { return thrusters.color; }
  /** throttle ≈ speed fraction (0..1.6), boost = S-Jet / dash plate, altitude above deck. */
  void setThrust(double throttle, bool boost, double timeSec, double altitude, bool engaged = true) {
    thrusters.update(throttle, boost, timeSec, altitude, engaged);
  }
  // Every node from root down, parents first.
  void updateMatrixWorld();

  std::unique_ptr<VoxelHovercraftGpu> gpu;
};

// The cockpit that stands out of the hull, for the air that flows over it (FogShip::cockpit): half its
// width, its height, and where it begins and ends ahead of the hull's centre. In hull voxels.
glm::dvec4 cockpitOf(const Hull& hull);

// x, y, z strides in the sculpting grid. Each face is wound outwards.
gfx::Geometry hullGeometry(const HullPart& part);

// Meshes every model's fine render hull now, in parallel (the heroes take a few tens of ms
// each), so no menu or race frame builds one. Call at ROM load; buildVoxelHovercraft builds any model
// still missing on first use.
void prewarmVoxelHovercrafts(const FZeroRomData& rom);

/** fitWidth: scale the machine to this world width; 0 keeps the voxel grid's own size. */
std::unique_ptr<VoxelHovercraftRig> buildVoxelHovercraft(const FZeroRomData& rom, int paletteIndex,
                                                         bool isExplosiveBumper = false, double fitWidth = 0);

class MachineRenderer {
 public:
  MachineRenderer() = default;
  // Thruster pipelines are built for the formats of `target` (the HDR scene target).
  MachineRenderer(gfx::Device& dev, const gfx::RenderTarget& target);

  // Outside passes, after setThrust: creates the rig's meshes on first use, streams its trails and
  // poses its nozzle petals.
  void upload(VoxelHovercraftRig& rig);
  // Once per frame before the shadow pass, after rig.updateMatrixWorld(): keep the fine hull
  // while one of its voxels spans at least about a pixel of the `viewportHeight`-pixel view, else draw
  // the original-resolution hull (with hysteresis so a machine at a steady gap does not flicker).
  // Rigs never passed here, and rigs with pinFine, keep the fine hull.
  static void selectDetail(VoxelHovercraftRig& rig, const gfx::Camera& camera, uint32_t viewportHeight);
  // Hull + rudders (castShadow = receiveShadow = true) and nozzle petals (receiveShadow only).
  // Skips invisible rigs.
  void drawOpaque(gfx::Pass& pass, const gfx::RenderTarget& target, gfx::MeshRenderer& renderer,
                  const VoxelHovercraftRig& rig) const;
  // The same meshes half transparent, over the finished opaque scene: the practice ghost (rig.ghost).
  void drawGhost(gfx::Pass& pass, const gfx::RenderTarget& target, gfx::MeshRenderer& renderer,
                 const VoxelHovercraftRig& rig) const;
  void drawShadowCaster(gfx::Pass& pass, const gfx::RenderTarget& shadowTarget, gfx::MeshRenderer& renderer,
                        const VoxelHovercraftRig& rig) const;
  // Transparent meshes of all rigs: by renderOrder (contact shadow 0,
  // mirror 1, nozzle 2, trail 3, plume 4, halo 5), then back to front, then in the order of `rigs`.
  // sceneTransparent: the scene's other renderOrder-0 transparent objects (venue sky voxels,
  // light pools, beams), sorted at the world origin, so they slot into the same back-to-front list as the contact shadows.
  void drawTransparent(gfx::Pass& pass, const gfx::RenderTarget& target, gfx::MeshRenderer& renderer,
                       const gfx::Camera& camera, std::span<const VoxelHovercraftRig* const> rigs,
                       const std::function<void()>& sceneTransparent = {}) const;

 private:
  // opacity 1 draws opaque.
  void drawBody(gfx::Pass& pass, const gfx::RenderTarget& target, gfx::MeshRenderer& renderer,
                const VoxelHovercraftRig& rig, float opacity) const;

  gfx::Device* dev_ = nullptr;
  ThrusterRenderer thrusters_;
  gfx::Texture petalGlow_;  // emissive map: 0 on the petals' outside, 1 down in the throat
};

}  // namespace fnero
