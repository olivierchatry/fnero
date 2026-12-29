#pragma once
// Port of src/render/spriteHull.ts. CPU voxel data only.
#include <cstdint>
#include <memory>
#include <vector>

#include "rom/fzero_rom_parser.h"
#include "rom/machine_sprites.h"

namespace fnero {

struct HullPart;  // rom/machine_hulls.h

struct Jet {
  double x, y, z, radius;
};

struct VoxelSize {
  int32_t width, height, depth;
  double unit;
};

struct VoxelGrid {
  VoxelSize grid;
  std::vector<uint32_t> cells;  // (y * depth + z) * width + x; 0 is air, else 0xRRGGBB
};

// Bounds in voxel indices. The hinge is the front edge of the moving panel.
struct Rudder {
  int32_t left, right, base, top, hinge;
};

struct Hull : VoxelGrid {
  std::vector<Jet> jets;
  uint32_t paint = 0;
  std::vector<Rudder> rudders;
  mutable std::shared_ptr<const std::vector<HullPart>> parts;  // cache for hullParts()
  mutable std::shared_ptr<const void> fineMeshes;              // render-side cache (Task 12, voxel_machines)
};

// `sprites` is the result of decodeMachineSprites for this machine. Machines 4..7 are the four of
// BS F-Zero Grand Prix 2.
// Task 12 (C++ only): `resolution` > 1 sculpts the same model on a grid `resolution` times finer
// per axis (unit / resolution), sampling the sprite views at sub-pixel steps. Grid, rudders and
// jets are exact multiples of the resolution-1 hull, so hinges and jets keep their world positions.
// The painted panels (rear, nose and flank pixels) are read with their stair-steps bevelled: where
// two equal neighbours meet across a pixel corner, they take its corner triangle (EPX / Scale2x rule)
// instead of every pixel becoming a block of resolution x resolution voxels.
// resolution 1 is the TS port, unchanged.
Hull sculptHull(int machine, const std::array<RGB, 16>& palette, const std::vector<SpriteFrame>& sprites,
                int resolution = 1);

}  // namespace fnero
