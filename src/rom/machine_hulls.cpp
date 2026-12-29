#include "rom/machine_hulls.h"

#include <algorithm>
#include <cstdlib>
#include <stdexcept>
#include <unordered_map>

#include "rom/js_math.h"

#include "rom/machine_sprites.h"

namespace fnero {
namespace {

Hull trafficHull(const std::array<RGB, 16>& palette, bool explosive) {
  const int width = 25, depth = 31, height = 12;
  Hull hull;
  hull.grid = {width, height, depth, 0.155};
  auto& cells = hull.cells;
  cells.assign(width * depth * height, 0);
  std::array<uint32_t, 16> colors;
  for (int i = 0; i < 16; i++) {
    colors[i] = static_cast<uint32_t>(palette[i].r << 16 | palette[i].g << 8 | palette[i].b);
  }
  const uint32_t highlight = colors[3], mid = colors[5], deep = colors[6];
  const uint32_t black = 0x080d19;
  const uint32_t alloy = 0x424e65;

  // Mirror the right half of the machine. The nose is at negative Z.
  const auto put = [&](int x, int y, int z, uint32_t color) {
    const int center = (y * depth + z + (depth >> 1)) * width + (width >> 1);
    cells[center + x] = cells[center - x] = color;
  };

  const auto box = [&](int x0, int x1, int y0, int y1, int z0, int z1, uint32_t color) {
    for (int z = z0; z <= z1; z++)
      for (int y = y0; y <= y1; y++)
        for (int x = x0; x <= x1; x++) put(x, y, z, color);
  };

  // A lipped metal shroud surrounds each plasma disc. The disc sits just
  // inside the rim and shares the same grid coordinates as the exhaust.
  const auto nozzle = [&](int x, int y, int z, int radius, uint32_t casing) {
    for (int u = -radius; u <= radius; u++) {
      for (int v = -radius; v <= radius; v++) {
        const double d = jsHypot(u, v);
        if (d > radius + 0.35) continue;
        box(x + u, x + u, y + v, y + v, z - radius, z - 1, casing);
        const bool rim = d > radius - 1.2;
        put(x + u, y + v, z, rim ? alloy : black);
        if (rim) put(x + u, y + v, z + 1, v < -1 ? alloy : v > radius * 0.6 ? 0xabb9cb : 0x697993);
      }
    }
    for (int sign = x ? -1 : 1; sign <= 1; sign += 2) {
      hull.jets.push_back({double(x * sign), double(y), double(z), double(radius)});
    }
  };

  const uint32_t body = explosive ? 0xf72845 : mid;
  for (int z = -15; z <= 13; z++) {
    const int w = std::min(12, 19 - std::abs(z));
    for (int x = 0; x <= w; x++) {
      const int top = 9 - static_cast<int>(std::floor(z * z / 48.0 + x * x / 43.0 + 0.5));
      put(x, 0, z, 0x363643);
      put(x, 1, z, deep);
      box(x, x, 2, top - 1, z, z, mid);
      put(x, top, z, x >= w - 1 ? highlight : body);
      if (x < 7 && z >= -9 && z <= 3) box(x, x, top, top + 2, z, z, z == -6 ? 0x76ecff : 0x10385e);
    }
  }
  box(0, 9, 7, 8, 10, 12, explosive ? 0xffdd11 : highlight);
  nozzle(5, 3, 14, 3, 0x363643);
  hull.paint = body;
  return hull;
}

// --- Fine render hulls ------------------------------------------------------------------------

// trafficHull() evaluated on a grid `res` times finer, from the continuous shape its integer loops
// sample: the elliptic deck, the swept-in nose and tail, the canopy, the rear bar and the nozzles.
Hull trafficHullFine(const std::array<RGB, 16>& palette, bool explosive, const Hull& coarse, int res) {
  const int width = 25 * res, depth = 31 * res, height = 12 * res;
  Hull hull;
  hull.grid = {width, height, depth, 0.155 / res};
  hull.cells.assign(static_cast<size_t>(width) * depth * height, 0);
  std::array<uint32_t, 16> colors;
  for (int i = 0; i < 16; i++) {
    colors[i] = static_cast<uint32_t>(palette[i].r << 16 | palette[i].g << 8 | palette[i].b);
  }
  const uint32_t highlight = colors[3], mid = colors[5], deep = colors[6];
  const uint32_t black = 0x080d19;
  const uint32_t alloy = 0x424e65;
  const uint32_t body = explosive ? 0xf72845 : mid;
  for (int fz = 0; fz < depth; fz++) {
    // Resolution-1 coordinates: cell (x, z) of trafficHull() is centred on X = x, Z = z.
    const double Z = (fz + 0.5) / res - 15.5;
    for (int fx = 0; fx < width; fx++) {
      const double X = std::abs((fx + 0.5) / res - 12.5);
      const double w = std::min(12.0, 19 - std::abs(Z));
      const bool deck = Z >= -15.5 && Z <= 13.5 && X <= w + 0.5;
      // Column height in fine layers: trafficHull() rounds 10 - q to whole layers.
      const int top = static_cast<int>(jsRound(res * (10 - (Z * Z / 48 + X * X / 43))));
      const double dx = X - 5;
      for (int fy = 0; fy < height; fy++) {
        const double Y = (fy + 0.5) / res;
        uint32_t c = 0;
        if (deck && fy < top) {
          if (fy >= top - res) c = X >= w - 1.5 ? highlight : body;
          else c = fy < res ? 0x363643 : fy < 2 * res ? deep : mid;
        }
        if (deck && X < 6.5 && Z >= -9.5 && Z <= 3.5 && fy >= top - res && fy < top + 2 * res) {
          c = Z >= -6.5 && Z < -5.5 ? 0x76ecff : 0x10385e;
        }
        if (X <= 9.5 && Y >= 7 && Y < 9 && Z >= 9.5 && Z <= 12.5) c = explosive ? 0xffdd11 : highlight;
        const double dy = Y - 3.5, d = jsHypot(dx, dy);
        if (d <= 3.35) {
          const bool rim = d > 3 - 1.2;
          if (Z >= 10.5 && Z <= 13.5) c = 0x363643;
          else if (Z > 13.5 && Z <= 14.5) c = rim ? alloy : black;
          else if (Z > 14.5 && Z <= 15.5 && rim) c = dy < -1.5 ? alloy : dy > 1.5 ? 0xabb9cb : 0x697993;
        }
        if (c) hull.cells[(static_cast<size_t>(fy) * depth + fz) * width + fx] = c;
      }
    }
  }
  for (const Jet& j : coarse.jets) hull.jets.push_back({j.x * res, j.y * res, j.z * res, j.radius * res});
  hull.paint = body;
  return hull;
}

struct P3 {
  int64_t x, y, z;
};
P3 operator-(const P3& a, const P3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
P3 cross(const P3& a, const P3& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
int64_t dot(const P3& a, const P3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

struct Plane {
  P3 n;
  int64_t d;  // inside: n . p <= d
};

// Incremental 3D convex hull on integer points (exact). Returns the outward face planes and marks the
// points that are hull vertices. Empty when the points do not span a volume.
std::vector<Plane> convexHull(const std::vector<P3>& pts, std::vector<bool>& isVertex) {
  struct Face {
    int a, b, c;
    Plane plane;
    bool alive;
  };
  const int n = static_cast<int>(pts.size());
  isVertex.assign(pts.size(), false);
  if (n < 4) return {};
  int i0 = 0, i1 = 0, i2 = 0, i3 = 0;
  int64_t best = 0;
  for (int i = 1; i < n; i++) {
    const P3 d = pts[i] - pts[i0];
    if (dot(d, d) > best) best = dot(d, d), i1 = i;
  }
  best = 0;
  for (int i = 0; i < n; i++) {
    const P3 c = cross(pts[i1] - pts[i0], pts[i] - pts[i0]);
    if (dot(c, c) > best) best = dot(c, c), i2 = i;
  }
  if (!best) return {};
  const P3 base = cross(pts[i1] - pts[i0], pts[i2] - pts[i0]);
  best = 0;
  for (int i = 0; i < n; i++) {
    const int64_t v = std::abs(dot(base, pts[i] - pts[i0]));
    if (v > best) best = v, i3 = i;
  }
  if (!best) return {};

  std::vector<Face> faces;
  std::unordered_map<uint64_t, int> edges;  // directed edge -> face
  const auto key = [](int u, int v) { return uint64_t(uint32_t(u)) << 32 | uint32_t(v); };
  const auto addFace = [&](int a, int b, int c) {
    const P3 normal = cross(pts[b] - pts[a], pts[c] - pts[a]);
    faces.push_back({a, b, c, {normal, dot(normal, pts[a])}, true});
    const int f = static_cast<int>(faces.size()) - 1;
    edges[key(a, b)] = f;
    edges[key(b, c)] = f;
    edges[key(c, a)] = f;
  };
  // Wind the tetrahedron so that each face has the opposite vertex behind it.
  if (dot(base, pts[i3] - pts[i0]) > 0) std::swap(i1, i2);
  addFace(i0, i1, i2);
  addFace(i0, i3, i1);
  addFace(i1, i3, i2);
  addFace(i2, i3, i0);

  std::vector<int> visible;
  std::vector<std::pair<int, int>> horizon;
  for (int p = 0; p < n; p++) {
    if (p == i0 || p == i1 || p == i2 || p == i3) continue;
    visible.clear();
    for (int f = 0; f < static_cast<int>(faces.size()); f++) {
      if (faces[f].alive && dot(faces[f].plane.n, pts[p]) > faces[f].plane.d) visible.push_back(f);
    }
    if (visible.empty()) continue;
    for (const int f : visible) faces[f].alive = false;
    horizon.clear();
    for (const int f : visible) {
      const int vs[3] = {faces[f].a, faces[f].b, faces[f].c};
      for (int e = 0; e < 3; e++) {
        const int u = vs[e], v = vs[(e + 1) % 3];
        const auto other = edges.find(key(v, u));
        if (other != edges.end() && faces[other->second].alive) horizon.push_back({u, v});
      }
    }
    for (const int f : visible) {
      edges.erase(key(faces[f].a, faces[f].b));
      edges.erase(key(faces[f].b, faces[f].c));
      edges.erase(key(faces[f].c, faces[f].a));
    }
    for (const auto& [u, v] : horizon) addFace(u, v, p);
  }
  std::vector<Plane> planes;
  for (const Face& f : faces) {
    if (!f.alive) continue;
    planes.push_back(f.plane);
    isVertex[f.a] = isVertex[f.b] = isVertex[f.c] = true;
  }
  return planes;
}

// Fit every part of `fine` (a `res` times finer copy of `coarse`) to the convex hull of the matching
// part of `coarse`: clear the fine voxels that reach outside it, and seat a fine voxel in each of its
// corners. The fine mesh then has exactly the coarse mesh's extreme vertices in every direction.
void fitToCoarseHull(Hull& fine, const Hull& coarse, int res) {
  const auto [width, height, depth, unit] = coarse.grid;
  const int fw = fine.grid.width, fd = fine.grid.depth;
  const auto partOf = [&](int x, int y, int z) {
    for (size_t r = 0; r < coarse.rudders.size(); r++) {
      const Rudder& b = coarse.rudders[r];
      if (x >= b.left && x < b.right && y >= b.base && y < b.top && z >= b.hinge) return static_cast<int>(r) + 1;
    }
    return 0;
  };
  const auto coarseAt = [&](int x, int y, int z) { return coarse.cells[(static_cast<size_t>(y) * depth + z) * width + x]; };
  std::vector<int> part(coarse.cells.size());
  for (int y = 0; y < height; y++)
    for (int z = 0; z < depth; z++)
      for (int x = 0; x < width; x++) part[(static_cast<size_t>(y) * depth + z) * width + x] = partOf(x, y, z);

  for (int p = 0; p <= static_cast<int>(coarse.rudders.size()); p++) {
    // Candidate corners: the 2D outline of each layer, at the layer's floor and ceiling. Every vertex
    // of the 3D hull is among them (as in hull_contact's outerCorners).
    struct Owner {
      int x, y, z, sx, sy, sz;
    };
    std::vector<P3> pts;
    std::vector<Owner> owners;
    for (int y = 0; y < height; y++) {
      std::vector<std::pair<P3, Owner>> layer;  // (x, z) in P3.x / P3.z
      for (int z = 0; z < depth; z++) {
        int left = -1, right = -1;
        for (int x = 0; x < width; x++) {
          const size_t i = (static_cast<size_t>(y) * depth + z) * width + x;
          if (!coarse.cells[i] || part[i] != p) continue;
          if (left < 0) left = x;
          right = x;
        }
        if (left < 0) continue;
        for (const int sz : {0, 1}) {
          layer.push_back({{left, 0, z + sz}, {left, y, z, 0, 0, sz}});
          layer.push_back({{right + 1, 0, z + sz}, {right, y, z, 1, 0, sz}});
        }
      }
      if (layer.empty()) continue;
      std::stable_sort(layer.begin(), layer.end(), [](const auto& a, const auto& b) {
        return a.first.x != b.first.x ? a.first.x < b.first.x : a.first.z < b.first.z;
      });
      std::vector<std::pair<P3, Owner>> chain;
      for (const int pass : {0, 1}) {
        const size_t start = chain.size();
        for (size_t k = 0; k < layer.size(); k++) {
          const auto& q = layer[pass == 0 ? k : layer.size() - 1 - k];
          while (chain.size() >= start + 2) {
            const P3& a = chain[chain.size() - 2].first;
            const P3& b = chain[chain.size() - 1].first;
            if ((b.x - a.x) * (q.first.z - a.z) - (b.z - a.z) * (q.first.x - a.x) > 0) break;
            chain.pop_back();
          }
          chain.push_back(q);
        }
        chain.pop_back();
      }
      for (const auto& [q, o] : chain) {
        for (const int sy : {0, 1}) {
          pts.push_back({q.x, y + sy, q.z});
          owners.push_back({o.x, o.y, o.z, o.sx, sy, o.sz});
        }
      }
    }
    std::vector<bool> isVertex;
    const std::vector<Plane> planes = convexHull(pts, isVertex);
    if (planes.empty()) continue;

    // Clear fine voxels outside the hull. A fine voxel inside a filled coarse voxel is inside already.
    for (int fy = 0; fy < fine.grid.height; fy++) {
      for (int fz = 0; fz < fd; fz++) {
        int64_t low = 0, high = -1;  // of the row inside every plane
        bool clipped = false;
        for (int fx = 0; fx < fw; fx++) {
          uint32_t& cell = fine.cells[(static_cast<size_t>(fy) * fd + fz) * fw + fx];
          if (!cell) continue;
          const size_t parent = (static_cast<size_t>(fy / res) * depth + fz / res) * width + fx / res;
          if (part[parent] != p || coarse.cells[parent]) continue;
          if (!clipped) {
            clipped = true, high = fw - 1;
            for (const Plane& plane : planes) {
              const P3& nm = plane.n;
              const int64_t room = plane.d * res - dot(nm, {0, fy, fz}) - std::max<int64_t>(0, nm.x) -
                                   std::max<int64_t>(0, nm.y) - std::max<int64_t>(0, nm.z);  // for nm.x * fx
              if (nm.x < 0) {
                if (room < 0) low = std::max(low, (room + nm.x + 1) / nm.x);  // rounded up
              } else if (room < 0) {
                high = -1;
              } else if (nm.x > 0) {
                high = std::min(high, room / nm.x);
              }
            }
          }
          if (fx < low || fx > high) cell = 0;
        }
      }
    }
    // Seat the hull's corners.
    for (size_t k = 0; k < pts.size(); k++) {
      if (!isVertex[k]) continue;
      const Owner& o = owners[k];
      const int fx = o.x * res + o.sx * (res - 1), fy = o.y * res + o.sy * (res - 1), fz = o.z * res + o.sz * (res - 1);
      uint32_t& cell = fine.cells[(static_cast<size_t>(fy) * fd + fz) * fw + fx];
      if (!cell) cell = coarseAt(o.x, o.y, o.z);
    }
  }
}

}  // namespace

Hull machineHullFine(const FZeroRomData& rom, int paletteIndex, bool explosive) {
  const Hull& coarse = machineHull(rom, paletteIndex, explosive);
  const int res = FINE_HULL_RESOLUTION;
  Hull fine = paletteIndex < 4
                  ? trafficHullFine(rom.spritePalettes.at(paletteIndex), explosive, coarse, res)
                  : sculptHull(paletteIndex - 4 + (rom.satellaview ? 4 : 0), rom.spritePalettes.at(paletteIndex),
                               decodeMachineSprites(rom.rawRom, paletteIndex - 4), res);
  fitToCoarseHull(fine, coarse, res);
  return fine;
}

const Hull& machineHull(const FZeroRomData& rom, int paletteIndex, bool explosive) {
  const auto& palette = rom.spritePalettes.at(paletteIndex);
  auto& model = rom.hullCache.at(paletteIndex < 4 && explosive ? paletteIndex + 8 : paletteIndex);
  if (!model) {
    if (paletteIndex < 4) {
      model = std::make_shared<const Hull>(trafficHull(palette, explosive));
    } else {
      const int machine = paletteIndex - 4;
      model = std::make_shared<const Hull>(
          sculptHull(machine + (rom.satellaview ? 4 : 0), palette, decodeMachineSprites(rom.rawRom, machine)));
    }
  }
  return *model;
}

namespace {
// Cut the rudders out of `fixed` (the hull's voxels) into their own parts; part 0 keeps the rest.
std::vector<HullPart> splitParts(const VoxelGrid& hull, const std::vector<Rudder>& rudders, std::vector<uint32_t> fixed) {
  const VoxelSize& grid = hull.grid;
  std::vector<HullPart> result(1);
  for (const auto& [left, right, base, top, hinge] : rudders) {
    // Never copy outside the grid, whatever the sprites produced.
    if (left < 0 || right > grid.width || left >= right || base < 0 || top > grid.height || base >= top ||
        hinge < 0 || hinge >= grid.depth || fixed.size() != size_t(grid.width) * grid.height * grid.depth)
      throw std::runtime_error("F-Zero ROM machine rudder outside hull");
    const int width = right - left, height = top - base, depth = grid.depth - hinge;
    HullPart part;
    part.grid = {width, height, depth, grid.unit};
    part.cells.assign(static_cast<size_t>(width) * height * depth, 0);
    for (int y = 0; y < height; y++) {
      for (int z = 0; z < depth; z++) {
        const int index = ((y + base) * grid.depth + z + hinge) * grid.width + left;
        std::copy_n(fixed.begin() + index, width, part.cells.begin() + (y * depth + z) * width);
        std::fill_n(fixed.begin() + index, width, 0u);
      }
    }
    part.pivot = HullPivot{(left + right - grid.width) / 2.0, double(base), hinge - grid.depth / 2.0};
    result.push_back(std::move(part));
  }
  result[0].grid = grid;
  result[0].cells = std::move(fixed);
  return result;
}
}  // namespace

const std::vector<HullPart>& hullParts(const Hull& hull) {
  if (hull.parts) return *hull.parts;
  hull.parts = std::make_shared<std::vector<HullPart>>(splitParts(hull, hull.rudders, hull.cells));
  return *hull.parts;
}

std::vector<HullPart> hullParts(Hull&& hull) {
  std::vector<uint32_t> cells = std::move(hull.cells);
  return splitParts(hull, hull.rudders, std::move(cells));
}

}  // namespace fnero
