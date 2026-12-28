#pragma once
// Readback helpers for screenshots and image checks (--gfx-demo --screenshot).
//
// Contract:
// - downloadTexture() copies mip 0 / layer 0 (every slice of a 3D texture) to the CPU. It records a copy pass on
//   Device::cmd() and calls Device::submitAndWait(), so call it after the frame's passes (it ends the
//   current command buffer; the next cmd() starts a new one). Returns an EMPTY vector when the transfer
//   buffer, the submission, the wait or the mapping failed: callers check the size, never trust zeros.
// - writePng() writes 8-bit RGBA (stored/uncompressed deflate, no dependencies). False on a null
//   `rgba` and on any write error, including the final flush when the file is closed.
// - checkHalfFloat() scans R16G16B16A16_FLOAT bytes for NaN / Inf / negative values.
#include <cstdint>
#include <string>
#include <vector>

#include "gfx/resources.h"

namespace fnero::gfx {

std::vector<uint8_t> downloadTexture(Device& dev, const Texture& texture);
bool writePng(const std::string& path, uint32_t width, uint32_t height, const uint8_t* rgba);

struct HalfFloatStats {
  uint64_t nan = 0, inf = 0, negative = 0, values = 0;
  float maxValue = 0;
};
HalfFloatStats checkHalfFloat(const std::vector<uint8_t>& bytes);

}  // namespace fnero::gfx
