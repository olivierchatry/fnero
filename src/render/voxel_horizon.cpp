#include "render/voxel_horizon.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <span>

#include "gfx/math.h"

namespace fnero {
namespace {

using Palette = std::array<glm::vec3, 128>;
constexpr int frontGround = 48, backGround = 45;
constexpr int visibleBottom = 52;  // scroll inset plus the scanlines before the switch to Mode 7

// BG2 has no transparency. Both subpalettes repeat the seven sky shades
// so that a single tile can contain a landmark against a dithered gradient.
// The same shades are also used *outside* their sky bands for clouds,
// mountains and the shadows on the planets. Keep those pixels as solids.
bool isSky(int venue, int y, int index) {
  const int c = index & 15;
  if (venue == 3) return index >= 117 || (index >= 99 && index <= 102);  // Port Town's magenta sky
  if (c == 0 || c > 7) return false;
  if (venue == 7 || venue == 8) return y < 38 || c > 2;  // Mute City / White Land
  if (venue == 6) return y < 42 || c >= 5;               // Fire Field
  // Inclusive scanline ranges of the shared sky ramp, before the scroll offset.
  constexpr int first[] = {0, 0, 13, 21, 28, 33, 37, 42};
  constexpr int last[] = {0, 18, 24, 31, 35, 39, 43, 44};
  if (venue == 1) {  // Silence changes to violet earlier.
    constexpr int violetFirst[] = {0, 0, 12, 18, 24, 28, 38, 42};
    constexpr int violetLast[] = {0, 15, 21, 26, 35, 39, 43, 44};
    return y >= violetFirst[c] && y <= violetLast[c];
  }
  return y >= first[c] && y <= last[c];
}

constexpr int detail = VoxelHorizon::detail;
constexpr int rows = frontGround * detail;
constexpr int maxDepth = 6 * detail;

// The larger socket on Death Wind is blue (107) in the front map.
// Check the actual art before attaching a light to this part of the ridge.
constexpr int eyeX = 293, eyeY = 33;

struct Cell {
  uint8_t index = 0, depth = 0;
};

// Each occupied cell faces the track. Each change of depth along a shared
// edge adds one wall, even when it spans several steps. Count once so the
// five large attribute/index arrays don't keep reallocating at track load.
size_t faceCount(const std::vector<Cell>& grid) {
  const int w = int(grid.size()) / rows;
  size_t count = 0;
  for (int i = 0; i < int(grid.size()); ++i) {
    const int d = grid[i].depth;
    count += d != 0;
    count += d != grid[i % w == 0 ? i + w - 1 : i - 1].depth;
    count += d != (i < w ? 0 : grid[i - w].depth);
    if (i + w >= int(grid.size())) count += d != 0;
  }
  return count;
}

// Expand connected diagonals one subvoxel into a corner, without eroding
// thin antennae, contours or the centre sample of any source pixel.
std::vector<Cell> relief(std::span<const uint8_t> pixels, int width, int venue, bool front) {
  const int w = width * detail;
  auto source = [&](int x, int y) -> uint8_t {
    return y < 0 || y >= frontGround ? 0 : pixels[y * width + (x + width) % width];
  };
  std::vector<Cell> grid(w * rows);
  for (int y = 0; y < rows; ++y) {
    for (int x = 0; x < w; ++x) {
      const int u = x / detail, v = y / detail;
      const int dx = x % detail - 1, dy = y % detail - 1;
      uint8_t index = source(u, v);
      if (dx && dy) {
        const auto side = source(u + dx, v);
        if (side == source(u, v + dy) && side != source(u - dx, v) && side != source(u, v - dy)) index = side;
      }
      if (index) grid[y * w + x] = {index, maxDepth};
    }
  }

  // Propagate distance from exposed edges, wrapping at the panorama seam.
  // Leave the bottom open under the fog rather than tapering the feet.
  std::vector<int> edge;
  for (int i = 0; i < int(grid.size()); ++i) {
    if (!grid[i].index) continue;
    const int x = i % w;
    if (i < w || !grid[i - w].index || (i + w < int(grid.size()) && !grid[i + w].index) ||
        !grid[i + (x ? -1 : w - 1)].index || !grid[i + (x == w - 1 ? 1 - w : 1)].index) {
      grid[i].depth = 1;
      edge.push_back(i);
    }
  }
  for (size_t j = 0; j < edge.size(); ++j) {
    const int i = edge[j], x = i % w;
    const int next = grid[i].depth + 1;
    if (next >= maxDepth) continue;
    for (const int n : {i - w, i + w, i + (x ? -1 : w - 1), i + (x == w - 1 ? 1 - w : 1)}) {
      if (n >= 0 && n < int(grid.size()) && grid[n].depth > next) {
        grid[n].depth = uint8_t(next);
        edge.push_back(n);
      }
    }
  }

  for (int i = 0; i < int(grid.size()); ++i) {
    auto& cell = grid[i];
    if (!cell.index) continue;
    const int x = i % w, y = i / w;
    // Carve the sockets and teeth into the bone. The lower jaw and brow
    // must project farther than the blue cavities, even on a broad plateau.
    if (front && venue == 4 && cell.index == 107) {
      cell.depth = uint8_t(std::max(1, cell.depth - 5));
    } else if (cell.depth > 2) {
      const bool facade = venue == 7 || (venue == 3 && front) || venue == 8;
      if (facade ? y % detail == 1 : (cell.index + y / 2 + x / 5) % 4 == 0) --cell.depth;
    }
  }
  return grid;
}

struct Surface {
  glm::vec3 color, emission{0};
  glm::vec2 pulse{0};
  float drift = 0;
};

Surface surface(int venue, bool front, int x, int y, int c, const Palette& palette) {
  // Seed the detail locally. Rebuilding the horizon must never advance the
  // random sequence used for track lighting, traffic and weather.
  const unsigned seed = (unsigned(x / detail) * 15731u ^ unsigned(y / detail) * 789221u);
  const float phase = float(seed % 113) * 0.0556f;
  Surface s{palette[c]};
  const int row = y / detail;
  const bool pane = y % detail == 1 && x % detail != 0;
  if (venue == 7 || (venue == 3 && front) || venue == 8) {  // Mute City, Port Town, White Land
    s.color *= y % detail == 0 ? 1.14f : x % detail == 0 ? 0.62f : 0.86f;
    if (pane && seed % 5 < 3) {
      const auto lamp = venue == 3   ? glm::vec3(1, 0.44f, 0.13f)
                        : venue == 8 ? glm::vec3(0.55f, 0.96f, 1)
                                     : glm::mix(palette[108], palette[124], 0.4f);
      s.color *= 0.45f;
      s.emission = lamp * (venue == 8 ? 1.8f : 1.35f);
      // A moving reflection on ice, sequential port signals, independent city windows.
      s.pulse = venue == 8   ? glm::vec2(1.7f, -0.035f * x + 0.09f * y)
                : venue == 3 ? glm::vec2(3.1f, 0.27f * y)
                             : glm::vec2(0.8f, phase);
    }
  } else if (venue == 1) {  // Silence: light travelling up the gold spires
    if (front && x % detail == 1 && c >= 104) {
      s.emission = {1.6f, 0.93f, 0.22f};
      s.pulse = {2.1f, 0.18f * y + x / 40};
    }
  } else if (venue == 6) {  // Fire Field: molten seams running down the columns
    if (c == 104 || c == 105 || (!front && c == 100)) {
      s.emission = {2.9f, 0.65f, 0.045f};
      s.pulse = {3.8f, -0.38f * y + x / 8};
    }
  } else if (venue == 0 && !front && row < 32) {
    s.drift = row < 25 ? 0.010f : 0.017f;  // two banks of clouds over Big Blue
  } else if (venue == 2 && !front && c < 104) {
    // Sand Ocean's dust devils and the dunes overlap on the last four
    // scanlines. The palette separates them all the way to the ground.
    s.drift = -0.008f;
    s.pulse = {3.6f, 0.2f * x + 0.7f * y};
    s.emission = {0.32f, 0.21f, 0.055f};
  } else {
    // Layered rock and eroded edges, with finer colour breaks than the source.
    s.color *= 0.87f + 0.085f * float((y + (x / 7) % 3) % 4);
    if (venue == 0 && front && c >= 104 && c <= 106) {
      s.emission = {0.27f, 0.68f, 1.2f};  // spray on the island faces
      s.pulse = {4.0f, -0.43f * y + x / 7};
    } else if (venue == 5 && front) {
      s.emission = {0.19f, 0.056f, 0.018f};  // drifting warm light across the strata
      s.pulse = {1.1f, -0.043f * x + 0.07f * y};
    } else if (venue == 4 && front && c == 107) {
      s.color *= 0.22f;
    }
  }
  return s;
}

void appendLayer(VoxelHorizon& out, const std::vector<Cell>& grid, float radius, const Palette& palette, int venue) {
  auto& mesh = out.geometry;
  const int w = int(grid.size()) / rows, width = w / detail;
  const bool front = width == RaceBackdrop::frontWidth;
  const bool skull = front && venue == 4 && grid[(eyeY * detail + 1) * w + eyeX * detail + 1].index == 107;
  auto at = [&](int x, int y) -> int {
    if (y < 0 || y >= rows) return 0;
    return grid[y * w + (x + w) % w].depth;
  };

  // $00:A60A gives the scroll of the left edge of the 256px screen.
  // Offset by half a screen so a heading of zero looks at source column 128.
  const float step = 2 * std::numbers::pi_v<float> / width;
  const float unit = step * radius / detail;
  std::vector<glm::vec3> directions(w);
  for (int x = 0; x < w; ++x) {
    const float u = float(x) / detail;
    // Enlarge the skull and its immediate foothills above the wind farms.
    // Taper the displacement on shared grid lines to keep the ridge watertight.
    const float dx = u - (eyeX + 0.5f);
    const float falloff = skull ? std::max(0.0f, 1.0f - dx * dx / (68 * 68)) : 0;
    const float scale = falloff * falloff;
    const float a = (u - 128 + dx * 0.72f * scale) * step;
    directions[x] = {std::sin(a), 1.22f * (1 + 0.54f * scale), -std::cos(a)};
  }
  auto point = [&](int x, int y, int d) {
    glm::vec3 p = directions[x % w];
    p.y *= (visibleBottom * detail - y) * unit;
    p.x *= radius - d * unit;
    p.z *= radius - d * unit;
    return p;
  };
  for (int y = 0; y < rows; ++y) {
    for (int x = 0; x < w; ++x) {
      const auto cell = grid[y * w + x];
      const int d = cell.depth;
      if (!d) continue;
      const int l = at(x - 1, y), r = at(x + 1, y), u = at(x, y - 1), b = at(x, y + 1);
      Surface s = surface(venue, front, x, y, cell.index, palette);
      const auto tl = point(x, y, d), tr = point(x + 1, y, d);
      const auto bl = point(x, y + 1, d), br = point(x + 1, y + 1, d);
      if (skull) {
        const int dx = x - (eyeX * detail + 1), dy = y - (eyeY * detail + 1);
        if (!dx && !dy) out.skullEye = (tl + br) * 0.5f;
        const int dist2 = dx * dx + dy * dy;
        if (dist2 < 64) {
          const float light = std::exp(-0.09f * dist2);
          s.color += glm::vec3(0.5f, 2.8f, 5.0f) * light;
          if (dist2 <= 3) s.color += glm::vec3(5, 6, 6);
        }
      }
      auto face = [&](glm::vec3 a, glm::vec3 b, glm::vec3 c, glm::vec3 e, float light) {
        const uint32_t i = uint32_t(mesh.positions.size());
        mesh.positions.insert(mesh.positions.end(), {a, b, c, e});
        mesh.colors.insert(mesh.colors.end(), 4, glm::vec4(s.color * light, s.drift));
        mesh.normals.insert(mesh.normals.end(), 4, s.emission * light);
        mesh.uvs.insert(mesh.uvs.end(), 4, s.pulse);
        mesh.indices.insert(mesh.indices.end(), {i, i + 1, i + 2, i, i + 2, i + 3});
      };
      // Only emit exposed steps. Bound the slope lighting where a socket
      // or a deep incision meets the lit rock.
      face(tl, bl, br, tr, std::clamp(1.0f + 0.09f * (r - l) + 0.14f * (b - u), 0.45f, 1.5f));
      if (l < d) face(bl, tl, point(x, y, l), point(x, y + 1, l), 0.78f);
      if (r < d) face(tr, br, point(x + 1, y + 1, r), point(x + 1, y, r), 0.55f);
      if (u < d) face(tl, tr, point(x + 1, y, u), point(x, y, u), 1.22f);
      if (b < d) face(br, bl, point(x, y + 1, b), point(x + 1, y + 1, b), 0.46f);
    }
  }
}

}  // namespace

VoxelHorizon buildVoxelHorizon(const DecodedTrack& track) {
  VoxelHorizon result;
  if (!track.backdrop) return result;
  Palette palette;
  for (size_t i = 0; i < palette.size(); ++i) {
    const RGB c = track.palette[i];
    palette[i] = gfx::srgbToLinear(glm::vec3(c.r, c.g, c.b) / 255.0f);
  }

  // Average only the sky pixels into the atmospheric gradient, leaving
  // gaps for the sun and shafts between the actual voxel silhouettes.
  auto back = track.backdrop->back;
  for (int y = 0; y < backGround; ++y) {
    for (int x = 0; x < RaceBackdrop::backWidth; ++x) {
      auto& index = back[y * RaceBackdrop::backWidth + x];
      if (!isSky(track.meta.venueId, y, index)) continue;
      result.sky[result.sky.size() - 1 - y / 5] += glm::vec4(palette[index], 1);
      index = 0;
    }
  }
  for (glm::vec4& band : result.sky)
    if (band.w > 0) band /= band.w;

  constexpr int width = RaceBackdrop::backWidth;
  const int venue = track.meta.venueId;
  if (venue == 1 && back[11 * width + 162] == 122) {
    // On Silence the lower half of the planet is dithered with the sky.
    // Complete the shaded disc inside the outline of its 24 x 24 tile
    // group. Keep the brighter crescent and the original rim intact.
    for (int y = 11; y < 34; ++y)
      for (int x = 152; x < 176; ++x) {
        const float dx = x - 163.5f, dy = y - 22.0f;
        auto& index = back[y * width + x];
        if (!index && dx * dx + dy * dy < 11.4f * 11.4f) index = y < 26 ? 114 : 115;
      }
  }

  // The more distant shoreline begins three rows higher. Extend just the
  // silhouettes into the mist, without building a solid strip of sea or road.
  for (int y = backGround; y < frontGround; ++y)
    std::copy_n(back.begin() + (backGround - 1) * width, width, back.begin() + y * width);

  // Give moving dust its own exposed walls where it meets the stationary
  // ground. A smaller radius keeps drifting voxels in front of the dunes.
  std::vector<Cell> dustGrid;
  if (venue == 2) {
    auto dust = back;
    for (size_t i = 0; i < back.size(); ++i) {
      if (back[i] < 104)
        back[i] = 0;
      else
        dust[i] = 0;
    }
    dustGrid = relief(dust, width, venue, false);
  }
  auto frontGrid = relief(track.backdrop->front, RaceBackdrop::frontWidth, venue, true);
  auto backGrid = relief(back, RaceBackdrop::backWidth, venue, false);
  const size_t quads = faceCount(frontGrid) + faceCount(backGrid) + faceCount(dustGrid);
  auto& mesh = result.geometry;
  mesh.positions.reserve(4 * quads);
  mesh.colors.reserve(4 * quads);
  mesh.normals.reserve(4 * quads);
  mesh.uvs.reserve(4 * quads);
  mesh.indices.reserve(6 * quads);
  appendLayer(result, frontGrid, 1560, palette, venue);
  if (!dustGrid.empty()) appendLayer(result, dustGrid, 1980, palette, venue);
  appendLayer(result, backGrid, 2090, palette, venue);
  return result;
}

}  // namespace fnero
