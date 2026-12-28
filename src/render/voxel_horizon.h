#pragma once

#include <array>
#include <optional>

#include "gfx/mesh.h"
#include "rom/fzero_rom_parser.h"

namespace fnero {

// Linear sky colours at increasing elevations. A zero weight selects the
// ordinary venue gradient if the cartridge has no readable race backdrop.
using SkyBands = std::array<glm::vec4, 9>;

struct VoxelHorizon {
  // One voxel per subpixel on each axis. Vertex colour holds the base light
  // and angular drift, normals the emission, UVs its angular frequency and phase.
  static constexpr int detail = 3;
  gfx::Geometry geometry;
  SkyBands sky{};
  std::optional<glm::vec3> skullEye;  // local to the front ring
};

struct HorizonBeam {
  glm::vec3 origin{0}, direction{0};  // zero direction disables scattering
};

// One inward-facing mesh for both layers. The GPU animates the voxel attributes.
VoxelHorizon buildVoxelHorizon(const DecodedTrack& track);

}  // namespace fnero
