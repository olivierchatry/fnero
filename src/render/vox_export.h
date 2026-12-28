#pragma once
// Port of the encoder in scripts/exportMachines.ts.
#include <cstdint>
#include <vector>

#include "rom/sprite_hull.h"

namespace fnero {

// MagicaVoxel 150, a single model with an explicit RGBA palette.
// https://github.com/ephtracy/voxel-model/blob/master/MagicaVoxel-file-format-vox.txt
std::vector<uint8_t> encodeVox(const Hull& hull);

}  // namespace fnero
