#pragma once
// Port of src/render/voxelMesher.ts.
//
// - buildVoxelTrack (pure CPU, no GPU device): the THREE.Group as a flat list of meshes. Each
//   TrackMesh is one THREE.Mesh (or InstancedMesh when `instances` is set) with its world matrix,
//   shared geometry and shared material, like three's object references.
// - VoxelTrackRenderer (GPU): uploads every distinct geometry once and draws the meshes (opaque,
//   receiveShadow per mesh) and the shadow casters.
#include <array>
#include <cstdint>
#include <glm/glm.hpp>
#include <memory>
#include <unordered_map>
#include <vector>

#include "gfx/material.h"
#include "gfx/mesh.h"
#include "gfx/pass.h"
#include "gfx/resources.h"
#include "rom/fzero_rom_parser.h"

namespace fnero {

/**
 * World coordinate scale:
 * 1 SNES pixel = 0.25 world units.
 * 1 Mode 7 tile (8x8 SNES px) = 2.0 world units (the TS: 2x2 1.0-unit voxels; Task 12: 8x8, below).
 */
inline constexpr double WORLD_SCALE = 0.25;
inline constexpr double TILE_WORLD_SIZE = 8 * WORLD_SCALE;      // 2.0 units per Mode 7 tile
inline constexpr double SUB_VOXEL_SIZE = TILE_WORLD_SIZE / 2;  // 1.0 unit per sub-tile voxel

/**
 * Task 12 (C++ only, beyond the TS): one voxel per SNES pixel. This is the single per-tile subdivision
 * of the deck's voxels (the TS meshes 2x2 per tile). Surfaces are still classified per tile and keep
 * the TS profile per tile (heights, rails, hazards); the tile graphics then shape it per voxel: the
 * guardrail lights rise as stepped domes, rough ground carries the tile art's clods, jump ramps climb
 * in 4x finer steps and the deck's rim is bevelled along the void. Colours come from the tile pixels
 * and the track palette through a tile atlas (BuiltVoxelTrack::deck).
 */
inline constexpr int TRACK_VOXELS_PER_TILE = 8;
inline constexpr double TRACK_VOXEL_SIZE = TILE_WORLD_SIZE / TRACK_VOXELS_PER_TILE;  // 0.25 units

struct TrackMesh {
  // Task 12: VoxelTrackRenderer frees the deck meshes' (deckMap) vertex data once uploaded.
  mutable std::shared_ptr<const gfx::Geometry> geometry;
  std::shared_ptr<gfx::StandardMaterial> material;
  glm::mat4 matrixWorld{1.0f};
  std::vector<glm::mat4> instances;  // non-empty: THREE.InstancedMesh instance matrices
  bool castShadow = false, receiveShadow = false;
  bool deckMap = false;  // Task 12: the material reads BuiltVoxelTrack::deck (set by VoxelTrackRenderer)
  int32_t mine = -1;  // index into BuiltVoxelTrack::mines: hidden with its mine prop
};

struct BuiltVoxelTrack {
  std::vector<TrackMesh> meshes;
  /** Animated emissive materials (dash plates, pit zones, energy rails) */
  struct {
    std::shared_ptr<gfx::StandardMaterial> dash, pit, railGlow;
    std::vector<std::shared_ptr<gfx::StandardMaterial>> countdownLights;
  } emissiveMaterials;
  /** Active 3D voxel land mines keyed by (ty * 1024 + tx): index into `mineVisible` (THREE.Group.visible) */
  std::unordered_map<int32_t, int32_t> mineObjects;
  std::vector<bool> mineVisible;
  /**
   * Task 12: the colours of the deck voxels. `atlas` holds every distinct 8x8 tile block (64 blocks a
   * row, RGBA8 r | g << 8 | b << 16 | a << 24 as the 0..255 colours the TS put in vertex colours,
   * used linearly: UNORM, not sRGB), mips 0..3 each averaged inside its blocks. `tiles` has one
   * RGBA16F texel per bounds tile: the block's mean colour (0..1) and its block number in alpha.
   * Block 0 is the void colour. The deck meshes carry deck tile coordinates as UVs (pbr.frag
   * deckColor). VoxelTrackRenderer uploads them and frees these copies.
   */
  mutable struct {
    int32_t tilesWidth = 0, tilesHeight = 0;
    std::vector<uint16_t> tiles;
    int32_t atlasWidth = 0, atlasHeight = 0;
    std::array<std::vector<uint32_t>, 4> atlas;
  } deck;
};

/**
 * Build the complete elevated 3D voxel track mesh directly from the decoded SNES ROM track.
 * Uses 8x8 voxels per Mode 7 tile (Task 12; the TS uses 2x2) with hidden-face culling, directional AO,
 * 3D stepped jump ramps, raised glowing energy guardrails, recessed pit lanes, bumpy dirt,
 * glossy ice, support pylons, start/finish gantry, and interactive 3D voxel mines.
 */
BuiltVoxelTrack buildVoxelTrack(const DecodedTrack& track);

class VoxelTrackRenderer {
 public:
  VoxelTrackRenderer() = default;
  // Uploads (outside passes) and frees the deck copies in `built`, which must stay alive and
  // unchanged in its mesh list. Throws std::logic_error if `built` was already uploaded once.
  VoxelTrackRenderer(gfx::Device& dev, const BuiltVoxelTrack& built);
  // Detaches the deck textures from the (shared) deck materials.
  ~VoxelTrackRenderer();
  VoxelTrackRenderer(const VoxelTrackRenderer&) = delete;
  VoxelTrackRenderer& operator=(const VoxelTrackRenderer&) = delete;
  void draw(gfx::Pass& pass, const gfx::RenderTarget& target, gfx::MeshRenderer& renderer) const;
  void drawShadowCasters(gfx::Pass& pass, const gfx::RenderTarget& shadowTarget, gfx::MeshRenderer& renderer) const;

 private:
  const BuiltVoxelTrack* built_ = nullptr;
  std::vector<std::shared_ptr<gfx::Mesh>> meshes_;             // per TrackMesh (shared by geometry)
  std::vector<std::unique_ptr<gfx::InstancedMesh>> instanced_;  // per TrackMesh, when instanced
  std::unique_ptr<gfx::Texture> deckAtlas_, deckTiles_;
  gfx::GpuHandle<SDL_GPUSampler, SDL_ReleaseGPUSampler> deckSampler_;
};

}  // namespace fnero
