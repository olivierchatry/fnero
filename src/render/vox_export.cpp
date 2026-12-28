#include "render/vox_export.h"

#include <algorithm>
#include <string_view>
#include <unordered_map>

namespace fnero {

std::vector<uint8_t> encodeVox(const Hull& hull) {
  const auto [width, height, depth, unit] = hull.grid;
  const auto& cells = hull.cells;
  const auto count = static_cast<uint32_t>(cells.size() - std::count(cells.begin(), cells.end(), 0u));
  std::vector<uint8_t> data(20 + 24 + 16 + 4 * size_t(count) + 12 + 1024);
  size_t offset = 0;
  const auto tag = [&](std::string_view id) {
    for (const char c : id) data[offset++] = static_cast<uint8_t>(c);
  };
  const auto integer = [&](uint32_t n) {
    for (int shift = 0; shift < 32; shift += 8) data[offset++] = static_cast<uint8_t>(n >> shift);
  };
  const auto chunk = [&](std::string_view id, uint32_t size, uint32_t children = 0) {
    tag(id);
    integer(size);
    integer(children);
  };
  tag("VOX ");
  integer(150);
  chunk("MAIN", 0, static_cast<uint32_t>(data.size() - 20));
  chunk("SIZE", 12);
  // VOX is Z-up. The nose points along +Y, corresponding to -Z in Three.js.
  integer(width);
  integer(depth);
  integer(height);
  chunk("XYZI", 4 + 4 * count);
  integer(count);
  std::unordered_map<uint32_t, size_t> palette;
  std::vector<uint32_t> colors;  // insertion order, as a JS Map iterates
  for (size_t i = 0; i < cells.size(); i++) {
    const uint32_t color = cells[i];
    if (!color) continue;
    const auto [entry, added] = palette.try_emplace(color, palette.size() + 1);
    if (added) colors.push_back(color);
    data[offset++] = static_cast<uint8_t>(i % width);
    data[offset++] = static_cast<uint8_t>(depth - 1 - i / width % depth);
    data[offset++] = static_cast<uint8_t>(i / (size_t(width) * depth));
    data[offset++] = static_cast<uint8_t>(entry->second);
  }
  chunk("RGBA", 1024);
  // The chunk holds 256 colours; JS silently drops writes past the end of the buffer.
  if (colors.size() > 256) colors.resize(256);
  for (const uint32_t color : colors) {
    data[offset++] = static_cast<uint8_t>(color >> 16);
    data[offset++] = static_cast<uint8_t>(color >> 8);
    data[offset++] = static_cast<uint8_t>(color);
    data[offset++] = 255;
  }
  return data;
}

}  // namespace fnero
