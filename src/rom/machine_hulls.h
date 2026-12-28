#pragma once
// Port of src/render/machineHulls.ts.
#include <cmath>
#include <memory>
#include <optional>
#include <vector>

#include "rom/fzero_rom_parser.h"
#include "rom/js_math.h"
#include "rom/sprite_hull.h"

namespace fnero {

// $00:FB65 draws a 48 px metasprite. At the player's row, $09:EC00
// maps 155/64 screen px to one simulation px.
inline constexpr double MACHINE_WIDTH = 48.0 * 64 / 155;
inline constexpr double JUMP_SCALE = 1.45;

inline double bankLift(double roll) { return std::abs(jsSin(roll)) * MACHINE_WIDTH / 2; }

// Cached per ROM object; the reference lives as long as `rom`.
const Hull& machineHull(const FZeroRomData& rom, int paletteIndex, bool explosive = false);

struct HullPivot {
  double x, y, z;
};

struct HullPart : VoxelGrid {
  // Position in hull voxels. Rudders pivot about local Y at their leading edge.
  std::optional<HullPivot> pivot;
  // Render-side cache (render/voxel_machines: the part's greedy mesh), tied to the part's lifetime.
  mutable std::shared_ptr<const void> meshCache;
  // Simulation-side cache (engine/hull_contact: the part's outer corners), tied to the part's
  // lifetime like the TS WeakMap. Never keyed by address: a reloaded ROM can reuse it.
  mutable std::shared_ptr<const void> cornersCache;
};

// Task 12 (C++ only, render side): the same model on a grid twice as fine per axis (half the unit).
// The sculpted machines are re-sculpted at half-pixel steps; the traffic hull is evaluated from its
// continuous shape. Rudders, hinges and jets are the exact doubles of machineHull()'s, so they keep
// their world positions. Each part is then fitted to the convex hull of its machineHull() part:
// nothing pokes outside it and every one of its corners is kept, so the posed bounds (and the contact
// outline of hull_contact) are exactly those of the collision hull. Collision never uses this hull.
// Not cached (the renderer keeps only its meshes, see voxel_machines); a few tens of ms per hero.
inline constexpr int FINE_HULL_RESOLUTION = 2;
Hull machineHullFine(const FZeroRomData& rom, int paletteIndex, bool explosive = false);

// Split once, keeping the complete neutral model intact for .vox export.
// Cached on the hull; the reference lives as long as `hull`.
const std::vector<HullPart>& hullParts(const Hull& hull);
// Task 12: the same split, consuming `hull` (its voxels move into the parts; nothing is copied).
std::vector<HullPart> hullParts(Hull&& hull);

}  // namespace fnero
