#include "rom/sprite_hull.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <numbers>
#include <stdexcept>
#include <type_traits>

#include "rom/js_math.h"

namespace fnero {
namespace {

double sq(double x) { return x * x; }

struct Column;
void blueFalcon(const Column&);
void wildGoose(const Column&);
void goldenFox(const Column&);
void fireStingray(const Column&);
void blueThunder(const Column&);
void greenAmazone(const Column&);
void lunaBomber(const Column&);
void fireScorpion(const Column&);

struct OutlinePoint {
  double z, x;
};

// An engine: rear pixels from the centreline, sprite row, radius in voxels, distance from the tail.
struct Engine {
  double x, row;
  int radius;
  double inset;
};

struct Guide {
  double width, length, height;
  int paint;
  void (*build)(const Column&);
  std::vector<OutlinePoint> outline;
  std::vector<Engine> engines{};         // none: found in the rear sprite
  std::array<int, 3> rim{11, 12, 13};    // lit, middle and shaded metal
};

// The drawings on pp. 14-17 of the SNES manual give the missing top view.
// Use the dimension lines (mm) for aspect only. The game sets the race width.
// Each guide is [column in the side sprite, half breadth in rear pixels].
const Guide GUIDES[8] = {
    {2540, 3564, 1275, 5, blueFalcon,
     {{0, 2}, {3, 5.5}, {7, 7.5}, {10, 13.5}, {15, 16.5}, {18, 20}, {21, 22}, {46, 22}}},
    {2650, 3560, 1275, 5, wildGoose,
     {{0, 4}, {4, 7}, {5, 11}, {9, 17}, {14, 20}, {20, 21.8}, {26, 22},
      {31, 21.5}, {35, 20}, {40, 16}, {42, 12}, {43, 5}, {48, 5}}},
    {2630, 3261, 1402, 3, goldenFox,
     {{0, 8}, {5, 14}, {10, 17}, {16, 20}, {23, 21.6}, {27, 22}, {34, 21.6}, {44, 19}}},
    {2950, 3867, 1718, 4, fireStingray,
     {{0, 5}, {3, 12}, {6, 16}, {11, 20}, {17, 22.4}, {22, 23}, {26, 22.4},
      {30, 20}, {34, 16}, {37, 12}, {38, 8}, {39, 1}, {46, 1}}},
    // The Satellaview machines. Their sprites are the only drawings there are.
    {2600, 3650, 1480, 6, blueThunder,
     {{0, 13}, {3, 14.5}, {14, 14.5}, {24, 15}, {27, 23}, {48, 23}},
     {{-9.6, 22.4, 9, 0.02}, {9.6, 22.4, 9, 0.02}}, {2, 3, 8}},
    {2700, 3300, 1560, 3, greenAmazone,
     {{0, 5}, {2, 10}, {5, 14}, {10, 18}, {17, 21}, {25, 22}, {34, 22}, {41, 21}, {42, 5}, {48, 5}},
     {{0, 23, 8, 0}}, {2, 11, 12}},
    {2500, 3350, 1650, 4, lunaBomber,
     {{0, 9}, {2, 13}, {6, 16.5}, {12, 19}, {20, 20.5}, {48, 20.5}},
     {{-14, 14.6, 9, 0}, {14, 14.6, 9, 0}, {-14, 24.6, 9, 0.03}, {14, 24.6, 9, 0.03}}, {11, 12, 13}},
    {2650, 3500, 1500, 5, fireScorpion,
     {{0, 8}, {3, 13}, {8, 16}, {14, 18}, {22, 19.5}, {34, 20.5}, {48, 21.5}},
     {{-16, 20.4, 6, 0.04}, {16, 20.4, 6, 0.04}, {-8.8, 25, 6, 0.03}, {8.8, 25, 6, 0.03}}, {2, 12, 13}},
};

// The game gives more frames to shallow turns ($00:F268). Centre each
// drawing on its approximate heading, keeping the side elevation square on.
constexpr double YAW[13] = {0, 7.5, 15, 22.5, 30, 37.5, 49, 64, 90, 105, 127.5, 150, 180};

double maxBreadth(const Guide& guide) {
  double m = 0;
  for (const auto& p : guide.outline) m = std::max(m, p.x);
  return m;
}

using Profile = std::array<uint8_t, FRAME_WIDTH>;

struct View {
  Profile top, bottom;
  int left, right;
  double cos, sin, start, scale;
  const SpriteFrame* pixels;
  bool bevel = false;  // Task 12, finer grids: bevel the stair-steps between pixels

  double project(double x, double z) const { return left + (x * cos + z * sin - start) * scale; }
  // Out-of-range reads are undefined in TS, and every use treats that like 0.
  int at(int x, int y) const {
    const int i = y * FRAME_WIDTH + x;
    return x >= 0 && x < FRAME_WIDTH && i >= 0 && i < FRAME_WIDTH * FRAME_HEIGHT ? (*pixels)[i] : 0;
  }
  int pixel(double x, double y) const {
    const int px = static_cast<int>(std::floor(x)), py = static_cast<int>(std::floor(y));
    const int i = py * FRAME_WIDTH + px;
    const int p = i >= 0 && i < FRAME_WIDTH * FRAME_HEIGHT ? (*pixels)[i] : 0;
    if (!bevel) return p;
    // Scale2x: the corner nearest (x, y) goes to its two edge neighbours when they agree and neither
    // continues past the pixel. Only the corner triangle, so a 45-degree edge comes out straight.
    const double fx = x - px, fy = y - py;
    const int sx = fx < 0.5 ? -1 : 1, sy = fy < 0.5 ? -1 : 1;
    const int h = at(px + sx, py), v = at(px, py + sy);
    const double cx = sx < 0 ? fx : 1 - fx, cy = sy < 0 ? fy : 1 - fy;
    // h != 0: never bevel transparent air into a convex corner (gemini final review, finding 14).
    if (h == v && h != 0 && h != p && h != at(px, py - sy) && v != at(px - sx, py) && cx + cy < 0.5) return h;
    return p;
  }
};

View silhouette(const SpriteFrame& pixels, double angle, const Guide& guide) {
  View view;
  view.pixels = &pixels;
  view.top.fill(FRAME_HEIGHT);
  view.bottom.fill(0);
  int left = FRAME_WIDTH, right = 0;
  for (int i = 0; i < static_cast<int>(pixels.size()); i++) {
    if (!pixels[i]) continue;
    const int x = i % FRAME_WIDTH, y = i / FRAME_WIDTH;
    left = std::min(left, x);
    right = std::max(right, x + 1);
    view.top[x] = static_cast<uint8_t>(std::min<int>(view.top[x], y));
    view.bottom[x] = static_cast<uint8_t>(y + 1);
  }
  // C++ only (ROM hardening): an empty view has no extent to register, and would leave the
  // [left, right) interval inverted. The cartridge's 52 views are all drawn.
  if (left >= right) throw std::runtime_error("F-Zero ROM machine sprite view is empty");
  // The artist squeezed each angle into 48 pixels independently. Register
  // its occupied columns against the projected extents of the plan view.
  const double cos = jsCos(angle),
               sin = jsSin(angle) * guide.length / guide.width *
                     (2 * maxBreadth(guide) / guide.outline.back().z);
  double start = INFINITY, end = -INFINITY;
  for (const auto& [z, x] : guide.outline) {
    start = std::min(start, z * sin - x * std::abs(cos));
    end = std::max(end, z * sin + x * std::abs(cos));
  }
  view.left = left;
  view.right = right;
  view.cos = cos;
  view.sin = sin;
  view.start = start;
  view.scale = (right - left) / (end - start);
  return view;
}

double sample(const Profile& profile, double x) {
  const double a = std::floor(x);
  // C++ only (ROM hardening): clamp to the profile. Every lookup of the cartridge's own sprites
  // lands inside it already; a malformed sprite must not read past the 48 columns.
  const auto clampIndex = [](double v) { return static_cast<int>(std::clamp(v, 0.0, FRAME_WIDTH - 1.0)); };
  const int i = clampIndex(a);
  return profile[i] + (profile[clampIndex(std::ceil(x))] - profile[i]) * (x - a);
}

// Orthographic space carving. A vertical column only survives between
// the highest floor and lowest roof across both sides of the turn.
struct Carved {
  double roof, floor;
};
Carved carve(const std::vector<View>& views, double x, double z) {
  double roof = 0, floor = FRAME_HEIGHT;
  for (const View& view : views) {
    for (int sign = -1; sign <= 1; sign += 2) {
      const double col = std::max<double>(view.left, std::min(view.right - 1.0, view.project(sign * x, z) - 0.5));
      roof = std::max(roof, sample(view.top, col));
      floor = std::min(floor, sample(view.bottom, col));
    }
  }
  return {roof, floor};
}

struct JetCenter {
  double x, y;
  int radius;
};

// Palette 7 lights the turbine centres. Only the round spots have a
// symmetric cross through the middle (the Falcon also has amber scoops).
std::vector<JetCenter> jetCenters(const SpriteFrame& pixels) {
  std::vector<JetCenter> result;
  const auto at = [&](int i) { return i < static_cast<int>(pixels.size()) ? pixels[i] : 0; };
  for (int y = 1; y < FRAME_HEIGHT - 1; y++) {
    for (int x = 1; x < FRAME_WIDTH - 1; x++) {
      const int i = y * FRAME_WIDTH + x;
      if (pixels[i] != 7 || pixels[i - 1] == 7 || pixels[i - FRAME_WIDTH] == 7) continue;
      const bool wide = pixels[i + 1] == 7;
      const int mid = i + FRAME_WIDTH;
      if (at(mid - 1) == 7 && at(mid + (wide ? 2 : 1)) == 7 && at(i + (wide ? 3 : 2) * FRAME_WIDTH) == 7) {
        result.push_back({x + (wide ? 1 : 0.5), y + (wide ? 2 : 1.5), wide ? 9 : 6});
      }
    }
  }
  return result;
}

// Engine discs on the resolution-1 grid: voxels from the centreline, layer, slice and radius.
struct Seat {
  int x, y, z, radius;
};
std::vector<Seat> engineSeats(const SpriteFrame& rear, int machine, int height, int depth) {
  std::vector<Seat> seats;
  const auto add = [&](double px, double row, int radius, double inset) {
    seats.push_back({static_cast<int>(px * 2),
                     std::max(radius, static_cast<int>(jsRound(height * (1 - row / FRAME_HEIGHT)))),
                     depth - 2 - static_cast<int>(jsRound(inset * depth)), radius});
  };
  for (const Engine& e : GUIDES[machine].engines) add(e.x, e.row, e.radius, e.inset);
  if (!seats.empty()) return seats;
  for (const JetCenter& p : jetCenters(rear)) {
    // The Goose's top turbine and the Stingray's rudder project beyond
    // the lower exhausts. Leave room for the metal lip behind each disc.
    const bool upperPod = machine == 1 && p.y < 20;
    const double inset = machine == 1 && !upperPod ? 0.10 : machine == 3 ? 0.17 : 0;
    // The rear drawing looks down onto the overhanging centre pod. Align
    // its face with the side elevation before seating the disc.
    add(p.x - FRAME_WIDTH / 2, upperPod ? p.y - 2.5 : p.y, machine == 0 ? 5 : upperPod ? 7 : p.radius, inset);
  }
  return seats;
}

// Task 12: the engine discs of a hull sculpted `res` times finer. Every landmark is computed on the
// resolution-1 grid (so the jets match it exactly) and the disc is drawn round at the fine grid.
void addEnginesFine(Hull& hull, const SpriteFrame& rear, int machine, const std::array<uint32_t, 16>& colors,
                    int res) {
  const int width = hull.grid.width, height = hull.grid.height, depth = hull.grid.depth;
  const int width0 = width / res, height0 = height / res, depth0 = depth / res;
  auto& cells = hull.cells;
  const auto put = [&](int x, int y, int z, uint32_t color) {
    if (x >= 0 && x < width && y >= 0 && y < height && z >= 0 && z < depth)
      cells[(static_cast<size_t>(y) * depth + z) * width + x] = color;
  };
  const auto [lit, middle, shade] = GUIDES[machine].rim;
  for (const auto& [x, y, z, radius] : engineSeats(rear, machine, height0, depth0)) {
    hull.jets.push_back({static_cast<double>(x) * res, static_cast<double>(y) * res,
                         (z + 0.5 - depth0 / 2.0) * res, static_cast<double>(radius) * res});
    // The Falcon's exhausts project past the recessed deck. Build a stepped
    // sleeve around each actual disc, stopping short of the adjoining rims.
    const int extent = machine == 0 ? radius + 3 : radius;
    const int base = machine == 0 ? z - 14 : z - radius;
    const double cx = width0 / 2.0 + x, cy = y + 0.5;
    for (int fy = (y - extent) * res; fy < (y + extent + 1) * res; fy++) {
      for (int fx = static_cast<int>((cx - extent) * res); fx < static_cast<int>((cx + extent) * res); fx++) {
        const double dx = (fx + 0.5) / res - cx, dy = (fy + 0.5) / res - cy;
        const double d = jsHypot(dx, dy);
        if (d > extent || fy >= height) continue;
        if (d > radius) {
          const double band = d - radius;
          const int end = z - (band < 1 ? 0 : band < 2 ? 2 : 4);
          const int metal = dy > 2 ? lit : dy < -2 ? shade : middle;
          for (int k = base * res; k < end * res; k++) {
            const int trim = k < (end - 1) * res ? 6 : 4;
            put(fx, fy, k, colors[band < 1 ? 1 : band < 2 ? metal : trim]);
          }
          continue;
        }
        for (int k = base * res; k < z * res; k++) put(fx, fy, k, colors[shade]);
        const bool rim = d > radius - 1.45;
        for (int k = z * res; k < (z + 1) * res; k++) put(fx, fy, k, rim ? colors[middle] : colors[1]);
        for (int k = (z + 1) * res; k < (z + 2) * res; k++)
          put(fx, fy, k, rim ? colors[dy > 1.5 ? lit : dy < -1.5 ? shade : middle] : 0);
        for (int k = (z + 2) * res; k < depth; k++) put(fx, fy, k, 0);
      }
    }
  }
}

void addEngines(Hull& hull, const SpriteFrame& rear, int machine, const std::array<uint32_t, 16>& colors) {
  const int width = hull.grid.width, height = hull.grid.height, depth = hull.grid.depth;
  auto& cells = hull.cells;
  // TS typed arrays ignore out-of-range writes.
  const auto put = [&](int index, uint32_t color) {
    if (index >= 0 && index < static_cast<int>(cells.size())) cells[index] = color;
  };
  const auto [lit, middle, shade] = GUIDES[machine].rim;
  for (const auto& [x, y, z, radius] : engineSeats(rear, machine, height, depth)) {
    hull.jets.push_back({static_cast<double>(x), static_cast<double>(y), z + 0.5 - depth / 2.0,
                         static_cast<double>(radius)});
    for (int j = -radius; j <= radius; j++) {
      for (double i = -radius + 0.5; i < radius; i++) {
        const double d = jsHypot(i, j);
        if (d > radius || y + j >= height) continue;
        const int index = static_cast<int>(((y + j) * depth + z) * width + width / 2.0 + x + i - 0.5);
        for (int k = -radius; k < 0; k++) put(index + k * width, colors[shade]);
        const bool rim = d > radius - 1.45;
        put(index, rim ? colors[middle] : colors[1]);
        put(index + width, rim ? colors[j > 1 ? lit : j < -1 ? shade : middle] : 0);
        for (int k = z + 2; k < depth; k++) put(index + (k - z) * width, 0);
      }
    }
  }
}

// Coordinates below are in sprite pixels. X starts at the centreline,
// Z at the nose. The masks constrain the main volume, while these landmarks
// separate overlapping parts and pick the right source for each painted panel.
//
// A paint is either a palette index or a function of the sprite row.
struct Column {
  double x, z, roof, floor, edge, profile, keel;
  bool last, fine;
  const View &rear, &front, &side;
  double u;
  int rows, rowStart, rowEnd, height, width, depth, j, i;
  Hull& hull;
  const std::array<uint32_t, 16>& colors;
  double round;  // sprite rows as tall as one rear pixel is wide: what keeps a cylinder round

  int rearPixel(double y) const { return rear.pixel(FRAME_WIDTH / 2 + x, y); }
  int nosePixel(double y) const { return front.pixel(FRAME_WIDTH / 2 + x, y); }
  int flank(double y) const { return side.pixel(u, y); }

  double level(double row) const {
    return jsRound((rowEnd - row) * height / rows);
  }

  // Draw in sprite coordinates (row 0 is up), mirroring each column.
  template <class Paint>
  void fill(double from, double to, Paint paint) const {
    const int low = static_cast<int>(std::max(0.0, level(to)));
    const int high = static_cast<int>(std::min<double>(height, level(from)));
    for (int y = low; y < high; y++) {
      const int index = (y * depth + j) * width + width / 2;
      int p;
      if constexpr (std::is_arithmetic_v<Paint>) p = paint;
      else p = paint(rowEnd - (y + 0.5) * rows / height);
      if (!p) continue;  // outside the painted section, e.g. behind a curved panel
      hull.cells[index + i] = hull.cells[index - 1 - i] = colors[p];
    }
  }
};

// On the fine model the hatch rolls down into the grille, well ahead of
// the four nozzle lips. The tall outer fairings run back alongside them.
void falconTail(const Column& c, double roof, double floor) {
  const double x = c.x, z = c.z;
  const double hatch = sq(x / 3.9) + sq((z - 34.3) / 4.6);
  const double deck = 12.6 + 3.8 * sq(x / 6.5) + 2.5 * sq((z - 34) / 7) - 1.15 * std::max(0.0, 1 - hatch);
  const double pod = 10.2 + 3.2 * sq((x - 11.5) / 4.8) + 1.9 * sq(std::max(0.0, x - 16)) +
                     0.7 * sq(std::max(0.0, z - 44.5)) * std::clamp((15 - x) / 2, 0.0, 1.0);
  const double blend = std::clamp((z - 27) / 4.5, 0.0, 1.0);
  roof = std::lerp(roof, std::min(deck, pod), blend);
  const double stripe = sq((x - 11.5) / 1.1) + sq((z - 26) / 10);
  // Three transverse cooling slots follow the arch of each nacelle.
  const double slot = z - 36.5 - 0.14 * sq(x - 11.5);
  const bool vent = std::abs(x - 11.5) < 2.2 && slot > 0 && slot < 4.5 && std::fmod(slot, 1.65) < 0.75;
  if (vent) roof += 0.7;
  c.fill(roof, floor, [&](double y) -> int {
    // Scoop the middle out between the engine pods. The two cyan blades
    // sit forward of the lower lip but stand proud of their dark backing.
    if (x < 6.5) {
      const double lip = 41.9 + 0.6 * sq(x / 6.5);
      const double end = lip - 0.48 * std::max(0.0, 19 - y) - 0.65 * std::max(0.0, y - 27.5);
      if (z > end) return 0;
      if (y >= 19.6 && y < 26.4 && x < 5.7 - 0.42 * std::abs(y - 23)) {
        const bool blade = std::abs(y - 21.7) < 0.41 || std::abs(y - 24.2) < 0.41;
        if (z > lip - (blade ? 0.65 : 1.8)) return 0;
        if (blade && z > lip - 1) return x < 4 ? 9 : 4;
        return 1;
      }
      if (hatch < 1.2 && y < roof + 1.3)
        return hatch < 0.18 ? 2 : hatch < 0.60 ? 3 : hatch < 1 ? 4 : 6;
      if (y > 27.5) return y < 28.5 && z > end - 1.2 ? 12 : 6;
      return x > 5.4 || y > 18.5 ? 6 : 5;
    }

    // Split the overhanging blue cowl from the lower skid, with a hooded
    // amber scoop on each shoulder. Leave room for the metal sleeves.
    const double flank = std::clamp((x - 12) / 3.0, 0.0, 1.0);
    const double inlet = sq((x - 14.8) / 2.3) + sq((y - 23) / 4.4);
    const double end = 41.5 + 4.5 * flank + std::max(0.0, 17 - y) * 0.8 - 2.4 * std::clamp(1 - inlet, 0.0, 0.6);
    if (z > end) return 0;
    const double scoop = sq((x - 14.5) / 1.55) + sq((y - 15.2) / 2.1);
    if (scoop < 1 && z > 43) {
      if (z > 45.5 && scoop < 0.7) return 0;
      return scoop < 0.56 ? 7 : 1;
    }
    if (inlet < 0.55 && z > 42) return 1;
    if (y > floor - 2.4) return y > floor - 1 ? 13 : 11;
    if (vent && y < roof + 1) return 6;
    if (stripe < 1 && y < roof + 1) return 4;
    if (x < 7.7 || y > 18.5 || x > 16.2) return 6;
    return 5;
  });
}

void blueFalcon(const Column& c) {
  const double x = c.x, z = c.z, edge = c.edge, profile = c.profile, keel = c.keel;
  double roof = c.roof, floor = c.floor;
  const auto orElse = [](int p, int q) { return p ? p : q; };
  // Blue Falcon. Sculpt the pointed cockpit fuselage, twin rounded engine
  // nacelles with hooded amber shoulder pods, and full-height striped end plates.
  // Keep a vertical slot beside the hinged trailing rudder (z >= 39) so the
  // entire striped blade pivots cleanly without clipping the wing root.
  if (x <= 20 && !(x > 17.5 && z >= 39)) {
    if (z > 15) {
      const double ramp = std::min(1.0, (z - 15) / 4);
      const double rearFloor = std::min(30.0, 25 + (z - 15) / 2) - std::max(0.0, x - 16) * 0.6;
      floor = std::max(floor, floor + (rearFloor - floor) * ramp);
      const double nacelle = 10.5 + std::min(6.5, std::abs(x - 11.5)) * 0.72;
      roof = std::max(roof, nacelle);
      if (x > 16) roof = std::max(roof, 20.5 - std::abs(18 - x) * 0.7);
    } else if (x >= 7) {
      // Twin forward intake nacelles step smoothly behind the pointed nose.
      const double lead = std::max(0.0, 15 - z);
      roof = std::max(roof, 11 + std::abs(x - 11.5) * 0.65 + lead * 0.85);
    }
    if (x < 7 && z < 32) {
      roof = profile + 5.2 * sq(x / 7) + std::max(0.0, z - 25) * 0.9;
      if (z > 25) roof = std::min(roof, 10.5 + (7 - x) * 0.68);
    }
    if (x < 7 && z >= 32) {
      roof = std::max(roof, 11.5 + sq(x / 7) * 3.5);
    }
    if (c.fine && z >= 27 && x <= 17.5) return falconTail(c, roof, floor);
    const double dorsalOval = sq(x / 3.8) + sq((z - 37.5) / 4.8);
    const double canopyArch = sq(x / 5.5) + sq((z - 13) / 12.2);
    const bool onCanopy = z > 1 && z < 25.2 && (canopyArch < 1 || (z < 12 && x < 2.8 + z * 0.22));
    const bool nacelleHighlight = sq((x - 11.5) / 1.1) + sq((z - 29) / 13) < 1;
    c.fill(roof, floor, [&](double y) -> int {
      if (c.last) return orElse(c.rearPixel(y), 6);
      // Metallic hover cushion sits under the side wing pods (z >= 16), not the nose.
      if (z >= 16 && z <= 39.5 && x >= 8 && y > floor - 2.4) return y > floor - 1 ? 13 : 11;
      if (z < 16 && y > floor - 1.2) return 6;
      // Forward nose side intake scoop (metallic grey vent on flank at z = 9..16).
      if (edge < 2.0 && z >= 8.5 && z < 16 && y >= 17 && y <= 25) {
        const int p = c.flank(y);
        if (p == 1 || p == 11 || p == 12 || p == 13) return p;
      }
      // Twin forward cyan air-intake mouths on the front face of the shoulder pods.
      if (x >= 8 && x <= 14.5 && z >= 8 && z <= 13.5 && y >= 14 && y <= 21) {
        const int p = c.nosePixel(y);
        if (p == 3 || p == 4 || p == 1) return p;
      }
      // Curved light-blue brow ridge above each forward intake.
      if (x >= 8 && x <= 14 && z >= 8.5 && z <= 12 && y < roof + 1.3) return 4;
      // Cockpit canopy: charcoal nose cowl, dark glass visor, rounded green arch, side window.
      if (onCanopy && y < roof + 3.2) {
        if (z < 11 && x < 2.5) return x < 1.4 ? 12 : 13;
        if (z >= 11 && z < 20.5 && x < 3.2) {
          if (z < 12.5 || (z > 19 && x < 2.1)) return 12;
          return 1;
        }
        if (z >= 20.5 && z < 23 && x < 2.2) return 13;
        if (z >= 15.5 && z <= 22.5 && x > 3.6 && y > roof + 1.3) {
          return y > roof + 2.3 ? 12 : 1;
        }
        const bool rim = canopyArch > 0.62 && z > 4 && z < 20.5 && y < roof + 1.1;
        return rim ? 2 : 14;
      }
      // Side cockpit glass below green arch (visible in side elevation).
      if (z >= 15.5 && z <= 23.5 && x >= 4.2 && x < 6.8 && y >= roof + 1.5 && y < roof + 4.6) {
        const int p = c.flank(y);
        if (p == 1 || p == 12 || p == 13) return p;
      }
      // Rear canopy cyan/grey vent louver tucked behind the rounded green dome.
      if (z >= 24.8 && z <= 27.2 && x < 3.6 && y < roof + 2.0) {
        return x < 1.8 ? 12 : 9;
      }
      // Dorsal ice-blue/white oval reactor hatch behind the cockpit.
      if (dorsalOval < 1 && y < roof + 1.4) {
        return dorsalOval < 0.24 ? 2 : dorsalOval < 0.66 ? 3 : 4;
      }
      // Compact rear-facing amber shoulder pods (blue hooded on top & outer side, yellow at rear).
      if (x >= 13.8 && x <= 16.5 && z >= 43.5 && y >= roof + 1.0 && y < roof + 4.2) {
        if (x < 14.3 || x > 16.1 || y < roof + 1.5 || y > roof + 3.6) return 12;
        return 7;
      }
      // Concave gullies in deep blue; subtle tapered cyan highlight on nacelle crowns.
      if ((x > 6.5 && x < 8.0 && z > 15) || (x > 16 && z > 17)) return 6;
      if (nacelleHighlight && y < roof + 1) return 4;
      return 5;
    });
  }
  // Twin vertical end plates: sleek swept top without the far-fin perspective hump,
  // unwarped forward chevron panel + hover skirt, and full-height striped trailing rudder.
  if (x > 20 && z > 19) {
    const double crown = z > 43 ? 5.5 + (z - 43) * 1.0 : 5.5;
    const double sweep = 26.0 - (z - 19) * 1.42;
    const double lip = std::max(crown, sweep);
    const double bot = z >= 39 ? std::min(keel, 30.8 - std::max(0.0, z - 43.5) * 0.6) : keel;
    c.fill(lip, bot, [&](double y) -> int {
      const double tFull = (y - lip) / std::max(1.0, bot - lip);
      if (c.last) return orElse(c.rearPixel(8.5 + tFull * 22), 5);
      // Movable full-height rudder blade (z >= 39): pink/white stripes outside,
      // blue/cyan stripes inside (matching oblique rear sprites 1..6).
      if (z >= 39) {
        const int p = c.flank(11 + tFull * 19.5);
        if (x < 21.1) {
          if (y < lip + 1.4) return 4;
          if (y > bot - 1.8) return 6;
          return p == 10 ? 4 : p == 8 ? 5 : 6;
        }
        return orElse(p, 5);
      }
      // Fixed forward end plate (z < 39): dark recessed inner wall with cyan rim,
      // outer arrow/chevron decal uniformly scaled so lines stay crisp and horizontal.
      if (x < 21.1) {
        if (y > 27.5) return orElse(c.flank(y), 12);
        return y < lip + 1.3 ? 4 : 6;
      }
      if (y > 27.5) return orElse(c.flank(y), 12);
      const double mapped = 10.0 + (y - 5.5) * 17.5 / (27.5 - 5.5);
      const int p = c.flank(mapped);
      if (y < lip + 1.3 && (p == 0 || p == 5 || p == 6)) return 3;
      return orElse(p, 5);
    });
  }
}

void wildGoose(const Column& c) {
  const double x = c.x, z = c.z, roof = c.roof, edge = c.edge, profile = c.profile, keel = c.keel;
  double floor = c.floor;
  const auto orElse = [](int p, int q) { return p ? p : q; };
  // Wild Goose. The front grille and side lettering wrap around a common
  // green bumper, beneath the yellow louvered dome and tall dorsal fin.
  if (z < 43) {
    const double deck = std::max(roof, 15 + std::max(0.0, 4 - edge) * 0.8);
    floor = std::max(floor, std::min(keel, 30.5) - std::max(0.0, 2 - edge) * 0.55);
    // The side drawing exposes more of the vertical band than the
    // oblique views. Fit its whole decal between the two bevels.
    const double band = std::max(deck + 1, 18.0);
    c.fill(deck, floor, [&](double y) -> int {
      if (z < 7.5 && y > 20.5) return orElse(c.nosePixel(y + 1), 5);
      if (z > 38 && y > 20) return orElse(c.rearPixel(y), 6);
      if (edge < 3 && y >= band) return orElse(c.flank(20 + (y - band) * 11 / (floor - band)), 5);
      if (y > floor - 1) return 6;
      if (y < deck + 1) return edge < 2.2 ? 3 : edge < 4 ? 4 : 5;
      return y < band ? 6 : 5;
    });
    const double hood = 14 * std::sqrt(std::max(0.0, 1 - sq((z - 19) / 16)));
    if (x < hood) {
      const double top = std::max(roof, 8.5 + sq(x / hood) * 4 + std::max(0.0, z - 25) * 0.7);
      c.fill(top, deck + 1, [&](double y) -> int {
        // Project the vivid magenta & white side window eyes onto the flanks of the yellow shell.
        if (z >= 14.5 && z <= 25.5 && x > hood * 0.56) {
          const int p = c.flank(13.8 + 3.6 * (y - top) / std::max(1.0, deck + 1 - top));
          if (p == 15 || p == 2 || (p == 1 && y > top + 1.8)) return p;
        }
        if (y > deck - 1) return 6;
        // Bold black rear cooling louvers wrapping across the back slope of the yellow dome.
        if (z > 23.5 && z < 34.5 && x < hood - 1.2 && (std::fmod(z - 23.5, 2.5) < 0.9)) return 1;
        return x > hood - 1.5 ? 9 : 8;
      });
    }
  }
  if (z < 19 && x < 4 + std::min({3.0, z * 0.35, (19 - z) * 0.5})) {
    const double pane = profile + std::max(0.0, x - 4) * 0.65;
    c.fill(pane, std::min(21.0, floor), [&](double y) -> int {
      if (x > 5 && z < 14 && (c.flank(y) == 14 || c.flank(y) == 1)) return c.flank(y);
      if (x > 4) return y < pane + 2 ? 8 : 9;
      if (y > pane + 3) return 6;
      return z < 14 ? orElse(c.nosePixel(21 - z), 14) : 8;
    });
  }
  // Upper cylindrical turbine pod and tall vertical dorsal fin (full-height rudder behind z=39).
  if (z >= 34 && x < 5.2) {
    const double bevel = 4.2 * sq(x / 5.2);
    const double podTop = 6.8 + bevel;
    const double podBot = 19.5 - bevel;
    c.fill(podTop, podBot, [&](double y) -> int {
      if (x >= 2.8 && y >= 7.5 && y <= 14.5) {
        const int p = c.flank(y);
        if (p == 2 || p == 11 || p == 12 || p == 1) return p;
      }
      return y < podTop + 1.2 ? 4 : y > podBot - 1.5 ? 6 : 5;
    });
    // Sturdy pylon joining the upper pod cleanly to the rear green deck.
    if (x < 2.6 && z >= 35.5 && z < 43.5) c.fill(16, 23, 6);
    // Tall dorsal tail fin rising cleanly above the upper turbine pod (rows 0..7).
    if (x < 1 && z >= 36.5) {
      const double finTop = z < 38 ? 1.2 : 0.2;
      c.fill(finTop, 7.5, [&](double y) -> int {
        if (c.last || z > 46.2) return orElse(c.rearPixel(std::max(1.0, y + 1)), 10);
        if (y < finTop + 1.1) return z < 39.5 ? 8 : 9;
        if (z < 38.6) return 10;
        return orElse(c.flank(y), 6);
      });
    }
  }
}

void goldenFox(const Column& c) {
  const double x = c.x, z = c.z, edge = c.edge, profile = c.profile;
  double roof = c.roof, floor = c.floor;
  const auto orElse = [](int p, int q) { return p ? p : q; };
  // Golden Fox. Sculpt twin rounded golden sponsons around the tall dark-blue
  // cockpit greenhouse, expose the low rear deck & red light bar, and keep the
  // full-height blue-and-white spoiler uprights swinging cleanly below the wing.
  if (x > 5.8 && x < 7.6 && z < 7.5) return;
  if (x < 6.5) {
    roof = z < 27
               ? profile + std::max(0.0, x - 4.8) * 1.1
               : std::max(roof, 10.5 + (z - 27) * 0.52);
  } else {
    // Rounded twin golden pontoons: lower than the cockpit so the greenhouse
    // and full-height blue spoiler uprights stand out cleanly.
    const double arch = sq((x - 13.5) / 8.5) * 4.2;
    const double foreAft = z < 16 ? sq((16 - z) / 16) * 4.5 : z > 28 ? ((z - 28) / 16) * 2.2 : 0;
    const double innerGully = x < 9.5 ? (9.5 - x) * 0.85 : 0;
    roof = std::max(roof, 15.2 + arch + foreAft + innerGully);
  }
  floor = std::max(floor, std::min(31.0, 24 + z / 3) - std::max(0.0, x - 17) * 0.55);
  c.fill(roof, floor, [&](double y) -> int {
    if (c.last) return orElse(c.rearPixel(y), 6);
    if (y > floor - 1.1) return 6;
    // Lower periwinkle-blue bumper trim wrapping around the entire hull.
    if (y > floor - 2.8 && (x >= 6.5 || z < 5)) return 10;
    // Tall angular cockpit canopy: dark-blue roof, silver/dark side windows, sloped nose cone.
    if (x < 6.5 && z < 27) {
      if (z >= 9.5 && z <= 24.5 && x >= 4.2 && y >= roof + 1.4 && y < 17) {
        const int p = c.flank(y);
        if (p == 1 || p == 12 || p == 13 || p == 14) return p;
      }
      if (y < roof + 3.2) {
        if ((z > 12 && z < 13.5) || (x > 4.8 && y < roof + 1.5)) return 4;
        return orElse(c.nosePixel(27 - z * 0.7), 14);
      }
    }
    // Deep recessed channel between cockpit and twin sponsons.
    if (x >= 6.5 && x < 7.8 && z < 28) return 6;
    // Glowing crimson/pink rear light bar & blue rear vent recessed into the tail deck.
    if (z >= 41.2 && x < 9.8 && y >= 16.5 && y <= 22) {
      const int p = c.rearPixel(y);
      if (p == 8 || p == 9 || p == 10 || p == 1) return p;
    }
    // Purple side markings and shading on the outer flanks of the pontoons.
    if (edge < 2.2 && y > 20) return orElse(c.flank(y), 4);
    // Rounded golden shading: bright yellow crown -> warm gold -> deep gold.
    if (y < roof + 1.1 && x > 11.2 && x < 16.2 && z > 8 && z < 35) return 3;
    return y < roof + 3.5 ? 4 : 5;
  });
  // Full-height twin vertical spoiler uprights (fixed front post supports the
  // wing; trailing blue-and-white blade z >= 37 pivots cleanly from wing to deck).
  if (x >= 11 && x < 13.5 && z >= 27) {
    const double finTop = std::max(z > 41.2 ? 3.8 : profile, 18.5 - (z - 27) * 2.5);
    c.fill(finTop, 18.5, [&](double y) -> int {
      if (c.last) return orElse(c.rearPixel(y), 5);
      return orElse(c.flank(y), 5);
    });
  }
  // Horizontal rear spoiler wing anchored solidly onto the fixed forward uprights (z = 34..41).
  if (x < 11 && z >= 34 && z <= 41.2) {
    c.fill(1, 4, [&](double y) { return y < 2 ? 3 : orElse(c.nosePixel(y), 4); });
  }
}

// Wrap the two views of the flame decal around the shoulders.
int stingrayFlame(const Column& c, double y) {
  if (c.z <= 19) return 0;
  const int p = c.flank(y);
  if (c.edge < 5 && p >= 8 && p <= 10) return p;
  const int wrap = c.rearPixel(y + (c.z - 32) * 0.65);
  return c.x > 2 && c.edge > 2 && wrap >= 8 && wrap <= 10 ? wrap : 0;
}

// The fine shell rolls from the cockpit down to a continuous lavender rim.
// The upper and lower halves share the same elliptical cross sections.
void stingrayBody(const Column& c) {
  const double x = c.x, z = c.z;
  const double section = std::sqrt(std::max(0.0, 1 - sq(x / 23.25) - sq((z - 19.8) / 21.3)));
  const double shoulder = sq((x - 14.8) / 5.7) + sq((z - 21.8) / 8.3);
  const double tail = 4.8 * sq(std::max(0.0, (z - 29) / 9)) * (1 - sq(x / 23));
  const double shell = 23.5 - 16.8 * section - 3.75 * sq(std::max(0.0, 1 - shoulder)) + tail;
  const double floor = std::max(c.floor, 24.5 + 7.6 * section);

  // Blend the steeper front glass into the crown with no vertical seam
  // where the side sprite's flat roof used to meet the deck.
  const double arch = sq(x / 10) + sq((z - 19.5) / 14);
  const double crown = shell - 3.8 * sq(std::max(0.0, 1 - arch));
  const double glass = sq(x / 10) + sq((z - 14.5) / 18.5);
  const double canopy = glass < 1 ? 14.05 - 11.6 * std::sqrt(1 - glass) : shell;
  const double roof = std::lerp(std::min(shell, canopy), crown, std::clamp((z - 12.5) / 5, 0.0, 1.0));
  const double visor = sq(x / (4.7 + 0.2 * z)) + sq((z - 7) / 6.6);
  const double rim = 23.4 + 0.9 * sq((z - 20) / 20);
  c.fill(roof, floor, [&](double y) -> int {
    if (z < 5 && x > 5 && x < 11 && y >= 19 && y < 26) {
      const int p = c.nosePixel(y + 2);
      if (p) return p;
    }
    if (visor < 1 && y < 19) {
      const int p = c.nosePixel(std::clamp(23 - z * 1.3, 8.0, 21.5));
      if (visor > 0.88) return 1;
      return p == 2 || (p >= 11 && p <= 14) ? p : 1;
    }
    if (z > 34) {
      const double collar = sq((x - 6) / 5.7) + sq((y - 25.4) / 6.1);
      if (collar < 1) return collar < 0.78 ? 1 : 6;
    }
    if (y > rim + 0.9) return 6;
    if (y > rim - 0.65) return 3;
    if (arch < 0.24 && y < shell) return 3;
    if (shoulder < 0.55 && y < roof + 2.5) {
      if (z > 23 && shoulder > 0.35) return 6;
      if (shoulder < 0.13) return 3;
    }
    if (const int flame = stingrayFlame(c, y)) return flame;
    return y > rim - 3.4 ? 5 : 4;
  });
}

void fireStingray(const Column& c) {
  const double x = c.x, z = c.z, floor = c.floor, profile = c.profile, keel = c.keel;
  double roof = c.roof;
  const auto orElse = [](int p, int q) { return p ? p : q; };
  // Fire Stingray. Project the flames around the rounded shoulders, join the
  // full-height striped tail rudder with its silver mounting strut, and keep
  // the lavender rim & front lamps crisp.
  if (z < 38 && c.fine) {
    stingrayBody(c);
  } else if (z < 38) {
    if (x < 6 && z < 30) roof = profile + std::max(0.0, x - 4.5) * 0.8;
    const double bubble = sq((x - 15) / 4.5) + sq((z - 21) / 6);
    if (bubble < 1) roof -= 2.6 * std::sqrt(1 - bubble);
    if (x > 6 && x < 7) roof += 1;
    if (z > 29) roof += sq(z - 29) * 0.09;
    c.fill(roof, floor, [&](double y) -> int {
      if (y > floor - 1.1) return 6;
      if (y > floor - 2.9) return 3;
      if (z < 6 && y >= 19) return orElse(c.nosePixel(y + 2), 5);
      if (z < 12 && x < 6 && y < roof + 3) return orElse(c.nosePixel(23 - z * 1.3), 14);
      if (bubble < 1 && y < roof + 3) {
        if (bubble > 0.78 && z > 22) return 6;
        if (bubble < 0.25 && y < roof + 1) return 3;
        return orElse(c.flank(15 + (x - 15) * 0.6), 4);
      }
      if (x < 6 && z < 29) return y < roof + 1 ? 3 : 5;
      if (const int flame = stingrayFlame(c, y)) return flame;
      return y > floor - 6 ? 5 : 4;
    });
    // Include the complete pair of lamps on the curved nose. The grille
    // is a few rows higher here than in the head-on projection.
    if (z < 5 && x > 5 && x < 11) {
      c.fill(19, 26, [&](double y) { return orElse(c.nosePixel(y + 2), 5); });
    }
  }
  // Dorsal fin sweep, metallic silver horizontal hinge strut (rows 10..15),
  // and full-height yellow/black-barred tail rudder (z >= 40).
  if (x < 1 && z >= 30) {
    const double finTop = c.fine ? std::max(profile, 11 - (z - 30) * 1.2) : profile;
    c.fill(finTop, z < 40 ? 15.2 : keel, [&](double y) -> int {
      if (z < 40 && y >= 10) return orElse(c.flank(y), 11);
      return orElse(c.flank(y), 6);
    });
    if (z < 40) c.fill(24, keel, 6);
  }
}

// --- BS F-Zero Grand Prix 2 -------------------------------------------------------------------
// These sprites look down on the machine by some 20 degrees, so a mask spreads each part over more rows
// than it is tall. The volumes below are placed on the centreline instead and painted from the drawings.

double along(double at, std::initializer_list<OutlinePoint> line) {
  const OutlinePoint* a = line.begin();
  if (at <= a->z) return a->x;
  for (const OutlinePoint* b = a + 1; b != line.end(); a = b++)
    if (at < b->z) return std::lerp(a->x, b->x, (at - a->z) / (b->z - a->z));
  return a->x;
}

// A long needle nose under a dark canopy, two big turbines, and four blades swept back from each side.
void blueThunder(const Column& c) {
  const double x = c.x, z = c.z;
  const double deck = along(z, {{0, 25.2}, {5, 23}, {14, 19.3}, {28, 14.6}, {36, 12.3}, {46, 12.6}});
  const double half = along(z, {{0, 11.5}, {1.5, 13.4}, {14, 13}, {21, 11.6}, {27, 13.8}, {42, 14.6}});
  const double belly = along(z, {{0, 28.6}, {7, 28}, {14, 26.2}, {24, 25.6}, {30, 24}});
  const double stripe = along(z, {{0, 1.4}, {3, 2}, {14, 6.1}, {27, 9.4}, {37, 10.4}, {44, 9.6}});
  if (x < half && z < 42.5) {
    // Two round shoulders with a groove along the canopy.
    const double roof = deck + 3.4 * sq(std::max(0.0, x - stripe) / std::max(1.0, half - stripe)) +
                        0.9 * std::max(0.0, 1 - sq((x - stripe + 3.4) / 1.6));
    const double skin = std::abs(x - stripe);
    c.fill(roof, belly, [&](double y) -> int {
      if (z < 2.6 && x > 3.6 && x < 11.6 && y > 25.8 && y < 27.8) return z < 1.4 ? 0 : 1;  // the intakes
      if (y > belly - 0.9) return 10;
      if (z > 41 && y > 13.8 && y < 18) return std::fmod(y - 13.8, 1.9) < 0.95 ? 1 : 8;   // rear louvres
      if (y < roof + 1.7) {
        if (skin < 0.95) return 15;
        if (skin < 1.75) return x > stripe ? 2 : 9;
        if (x < stripe) return 6;
        return x > half - 1.5 ? 3 : z > 29 && skin > 2.9 && skin < 3.7 ? 8 : 5;
      }
      if (z > 12.5 && z < 23.5 && x > half - 2.5) {  // the chrome scoop under the shoulder
        const double lip = y - (24.2 - (z - 12.5) * 0.25);
        if (std::abs(lip) < 1.9) return std::abs(lip) < 0.7 ? 1 : lip < 0 ? 2 : 3;
      }
      return y < roof + 4 ? 6 : 9;
    });
  }
  // The canopy runs from the nose to behind the shoulders, with a white spine.
  const double wide = 6.4 * std::sqrt(std::max(0.0, 1 - sq((z - 21.5) / (z < 21.5 ? 18.5 : 13.5))));
  if (x < wide) {
    const double crown = along(z, {{3, 22.4}, {8, 16.6}, {13, 11.4}, {18, 7.6}, {23, 5.6}, {28, 6.2}, {35, 10.4}});
    const double t = x / wide, top = crown + (deck + 1.2 - crown) * t * t;
    c.fill(top, deck + 2.4, [&](double) -> int {
      if (t > 0.88) return z < 12 ? 3 : 4;
      if (x < 0.8 && z < 31) return z < 13 ? 3 : 2;
      if (x < 1.5 && z < 31) return 8;
      if (std::abs(z - 13.5 + x * 0.5) < 0.6 || std::abs(z - 28 - x * 0.4) < 0.7) return 12;
      if (z > 28.5) return x < 3 ? 9 : 6;
      return std::abs(t - 0.45 - (z - 20) * 0.02) < 0.09 ? 8 : z < 13.5 ? 11 : 13;
    });
  }
  // Turbines, shrouded in lavender and white.
  const double front = std::clamp((z - 21) / 7, 0.0, 1.0);
  const double shroud = (z > 41.5 ? 5.9 : 5.6) * std::sqrt(front);
  if (z > 21 && z < 45.5 && std::abs(x - 9.6) < shroud) {
    const double rise = std::sqrt(sq(shroud) - sq(x - 9.6)) * c.round;
    c.fill(22.4 - rise, std::min(31.0, 22.4 + rise), [&](double y) -> int {
      if (z > 43.6) return y < 21 ? 2 : y < 26 ? 3 : 8;
      if (z > 41.5) return 6;
      if (z > 36.5 && z < 38) return 3;
      return y < 18.5 ? 5 : y < 25.5 ? 6 : 9;
    });
  }
  if (x < 7 && z > 30 && z < 42.5) c.fill(18, 25 - 0.12 * sq(x), x < 1.6 ? 10 : 9);
  // Struts and fins. Each fin is one blade bent back above and below the strut.
  if (x >= 13 && x < 20.5 && z > 30 && z < 37.6) {
    const double wing = sq((z - 33.8) / 3.9);
    c.fill(13.3 + wing, 15.4 - 0.6 * wing, [&](double y) { return y < 14 + wing ? (z > 36 ? 2 : 3) : 8; });
  }
  if (x > 18.8) {
    c.fill(0.2, 31.8, [&](double y) -> int {
      if (std::abs(x - along(y, {{0, 22.3}, {9, 21}, {14, 19.8}, {20, 20.2}, {32, 21.8}})) > 0.8) return 0;
      const double lead = along(y, {{0, 36.5}, {9, 30.5}, {14, 27}, {18, 27.6}, {32, 33.5}});
      const double trail = along(y, {{0, 44.5}, {6, 45}, {13, 40.5}, {18, 41}, {31, 47.6}, {32, 46}});
      if (z < lead || z > trail) return 0;
      if (z < lead + 1) return 5;
      if (z < lead + 3.2) return 6;
      return z < lead + 4 || std::abs(y - 14.6) < 1.6 ? 9 : z > trail - 1.2 || y < 14 ? 15 : 14;
    });
  }
  // Small blades beside the nose.
  if (x > 12.6 && x < 14.4) {
    c.fill(17, 28.8, [&](double y) -> int {
      const double lead = along(y, {{17, 6.5}, {20, 3.2}, {28.8, 6}}), trail = along(y, {{17, 9.5}, {28.8, 13}});
      if (z < lead || z > trail) return 0;
      return z < lead + 1.2 ? 5 : z < lead + 2.2 ? 6 : y < 19.5 ? 15 : 14;
    });
  }
}

// A beetle: one long glass bubble on a mottled shell with a ribbed skirt, and a single engine between two
// caged wing pods.
void greenAmazone(const Column& c) {
  const double x = c.x, z = c.z;
  const double half = along(z, {{0, 3.5}, {2, 9}, {5, 13.5}, {10, 17.6}, {17, 20.6}, {25, 21.8}, {34, 21.8}, {41, 20.6}});
  const double edge = half - x;
  if (z < 41 && edge > 0 && !(z > 32 && x < 5.4)) {
    const double ridge = along(z, {{0, 18.5}, {6, 16.4}, {16, 13.6}, {28, 11.4}, {36, 9.6}, {41, 9}});
    const double roof = ridge + 8.6 * sq(x / 22) + 3.2 * sq(std::max(0.0, 1 - edge / 4.5));
    const double skirt = along(z, {{0, 21.5}, {5, 23}, {14, 24.6}, {41, 24.2}});
    const double hem = along(z, {{0, 23.5}, {4, 26.4}, {12, 29.6}, {20, 31}, {36, 31}, {41, 29.6}}) - 1.3 * std::max(0.0, 2 - edge);
    c.fill(roof, hem, [&](double y) -> int {
      if (z > 39) {  // the cage: white bars in a red frame
        const double top = 14.2 + (x - 7) * 0.36;
        if (x > 6.6 && x < 20.6 && y > top && y < 29.8) {
          if (x < 8.2 || x > 19 || y < top + 2 || y > 28.3) return z < 40 ? 10 : 8;
          if (x < 9.2 || x > 18 || y < top + 3.2 || y > 27.1) return z < 40 ? 12 : 11;
          const bool bar = std::fmod(x - 9.2, 2.2) < 0.95;
          return bar ? 2 : z > 39.8 ? 0 : 1;
        }
        if (x <= 6.6) return 13;
      }
      if (z < 9.5 && x > 4.5 && edge < 3.2 && y > skirt - 2.4 && y < skirt + 2) {  // the jaws
        const double d = std::abs(y - skirt + 0.2);
        return d < 1.1 && z > 1.4 ? 1 : y < skirt ? 11 : 12;
      }
      const double rib = std::fmod(z + 0.22 * y, 4.4);
      if (y > skirt) return rib < 1.7 ? 5 : rib < 2.4 ? 6 : y > hem - 1 ? 10 : rib < 3.2 ? 8 : 10;
      // Pink tiger stripes fade in towards the skirt.
      const double tiger = std::fmod(z + 0.5 * x + 1.1 * std::sin(x * 0.9), 4.4);
      const bool low = x > 9.5 && edge < 11 && z > 9;
      if (low && tiger < 0.9 + 0.1 * (x - 9.5)) return tiger < 0.5 ? 15 : 9;
      if (y < roof + 1.4 && x < 8.4 && z > 24) return x < 6.6 ? 15 : 3;
      return low && tiger > 2.8 && tiger < 3.4 ? 4 : 3;
    });
  }
  // The inner edges of the shell rise into two horns.
  if (x > 5.2 && x < 7.8 && z > 30 && z < 45) {
    const double tip = along(z, {{30, 11}, {38, 6.2}, {43, 1.6}, {45, 0.6}});
    const double foot = along(z, {{30, 14}, {41, 13}, {45, 5}});
    c.fill(tip + 0.8 * std::abs(x - 6.5), foot, [&](double y) { return x < 6 ? 5 : y < tip + 1.8 ? 3 : 4; });
  }
  // Glass in front, green lacquer behind, on a black seam.
  const double oval = sq((z - 20) / 15.4), wide = 6.9 * std::sqrt(std::max(0.0, 1 - oval));
  if (x < wide + 0.9 && oval < 1.08) {
    const double base = along(z, {{4, 16.6}, {14, 14.2}, {26, 11.8}, {36, 9.4}});
    if (x < wide) {
      const double crown = along(z, {{4.6, 15.6}, {8, 9.8}, {12, 5.6}, {17, 2.6}, {22, 1.6}, {28, 3.2}, {33, 6.6}, {35.4, 9}});
      const double t = x / wide, top = crown + (base - crown) * (1 - std::sqrt(std::max(0.0, 1 - t * t)));
      const double glass = 21.5 + 3.5 * (1 - t);
      c.fill(top, base + 1.6, [&](double y) -> int {
        if (y > base - 0.2) return 5;
        if (z < glass) {
          if (t < 0.2) return 2;
          if (t > 0.86) return 12;
          return t < 0.42 || (t > 0.62 && t < 0.74) ? 11 : 14;
        }
        if (x < 0.9) return 2;
        if (z < glass + 0.9) return 12;
        return std::fmod(z + 1.3 * x, 5) < 1.1 ? 9 : t > 0.8 ? 15 : t > 0.6 ? 4 : 3;
      });
    } else {
      c.fill(base - 0.6, base + 2, 1);
    }
  }
  // The engine hangs on a white yoke behind the bubble.
  if (z > 31 && z < 42 && x < 5.4) {
    c.fill(11.4 + 0.05 * sq(x) + (z - 31) * 0.12, 17.5, [&](double y) -> int {
      if (y > 16) return 13;
      return x > 3.6 ? 8 : x < 1.2 ? 2 : 11;
    });
    c.fill(17.5, 28.5 - 0.1 * sq(x), x > 4.2 ? 1 : 13);
  }
  if (z > 36 && x < 4.9) {
    const double rise = std::sqrt(sq(4.9) - sq(x)) * c.round;
    c.fill(23 - rise, 23 + rise, [&](double y) -> int {
      if (z < 39) return y < 20 ? 12 : 13;
      return z > 45 ? (y < 23 ? 2 : 11) : z > 43 ? 1 : y < 19 ? 2 : y < 25 ? 11 : 12;
    });
  }
}

// Four stacked rockets around a blue bubble, and a ladder of vents down the middle of the tail.
void lunaBomber(const Column& c) {
  const double x = c.x, z = c.z;
  const auto chrome = [](double t, double z0) -> int {  // painted reflections, from the crown to the keel
    if (z0 > 40) return t < -0.45 ? 11 : t < 0.1 ? 12 : t < 0.6 ? 13 : 6;
    const double shine = std::clamp((z0 - 14) / 18, 0.0, 1.0);
    if (t < -0.72 + 0.1 * shine) return 4;
    if (t < -0.35 - 0.25 * shine) return 3;
    if (t < -0.3 + 0.35 * shine) return z0 > 30 ? 11 : 2;
    if (t < 0.55) return 4;
    return t < 0.8 ? 10 : 6;
  };
  const auto rocket = [&](double row, double nose, double tail, double radius, double drop) {
    if (z < nose || z > tail) return;
    const double taper = std::sqrt(std::max(0.0, 1 - sq(std::max(0.0, 1 - (z - nose) / 11))));
    const double r = radius * taper, axis = 14 - 1.6 * (1 - taper);
    if (std::abs(x - axis) >= r) return;
    const double middle = row + drop * std::max(0.0, 1 - (z - nose) / 26);
    const double rise = std::sqrt(sq(r) - sq(x - axis)) * c.round;
    c.fill(middle - rise, std::min(31.6, middle + rise), [&](double y) -> int {
      if (z > tail - 1.4) return y < middle ? 12 : 13;
      if (std::abs(z - tail + 5.6) < 0.7) return 5;
      if (std::abs(z - nose - 13) < 0.45) return 10;
      return chrome((y - middle) / (r * c.round), z);
    });
  };
  // The body: a broad yellow jaw with a red nose.
  const double half = along(z, {{0, 7.5}, {2, 12}, {6, 15.4}, {12, 16}, {20, 13}, {30, 9}, {43, 8.4}});
  if (x < half && z < 43.5) {
    const double roof = along(z, {{0, 22}, {3, 18.4}, {8, 15.4}, {16, 13.4}, {30, 11.6}, {40, 11.4}, {43.5, 12.6}}) +
                        3.4 * sq(x / half) + 2 * sq(std::max(0.0, x - half + 2.5) / 2.5);
    const double belly = along(z, {{0, 27.4}, {4, 29.6}, {12, 30.4}, {43, 30.6}}) - 1.4 * sq(x / half);
    c.fill(roof, belly, [&](double y) -> int {
      if (z > 41) {  // the ladder
        if (x < 4.6 && y > 15.4 && y < 30) return std::fmod(y - 15.4, 2.2) < 1.15 ? 11 : z > 42.6 ? 0 : 1;
        if (x < 5.6 && y > 14.4) return 10;
        if (x < 7 && y > 13) return 5;
        return y < 14.4 ? 3 : 6;
      }
      const double grin = y - 24.6 - 0.04 * sq(x);  // teeth in a dark mouth
      if (z < 3.4 && x < 9.5 && std::abs(grin) < 1.2) return std::fmod(x + 0.8, 2.6) < 1.3 ? 14 : z < 1.2 ? 0 : 6;
      if (z < 5 && y > 25.6) return x < 10 ? 9 : 4;
      const double snout = sq(x / 5.4) + sq((z - 4) / 6.5);
      if (snout < 1 && y < roof + 3) return snout < 0.32 ? 2 : snout < 0.5 ? 11 : snout < 0.82 ? 9 : 5;
      if (z < 9 && y > roof + 3 && x > half - 2) return y < 23 ? 4 : 9;
      if (std::abs(x - 9.4 + (z - 8) * 0.12) < 0.4 && y < roof + 1 && z > 7) return 12;
      return y < 26.5 ? 4 : 10;
    });
  }
  rocket(24.4, 3, 46.4, 6.2, 0.6);
  rocket(14.4, 14, 47.4, 6.3, 3.6);
  // Air scoops sunk into the shoulders.
  const double scoop = sq((x - 13) / 3) + sq((z - 21) / 2.2);
  if (scoop < 1) {
    const double r = 6.3 * std::sqrt(std::max(0.0, 1 - sq(std::max(0.0, 1 - (z - 14) / 11))));
    const double top = 14.4 + 3.6 * std::max(0.0, 1 - (z - 14) / 26) - std::sqrt(std::max(0.0, sq(r) - sq(x - 13.8))) * c.round;
    c.fill(top - 1, top + 1.6, scoop > 0.62 && z > 21 ? 2 : 1);
  }
  // A clear bubble on top, white where the sky catches it.
  const double oval = sq((z - 21) / 17), wide = 7 * std::sqrt(std::max(0.0, 1 - oval));
  if (x < wide) {
    const double crown = along(z, {{4, 17.6}, {8, 11}, {13, 6}, {19, 2.6}, {25, 1.4}, {31, 3.4}, {36, 8}, {38, 11.5}});
    const double t = x / wide;
    const double top = crown + (14.6 - (z - 4) * 0.08 - crown) * (1 - std::sqrt(std::max(0.0, 1 - t * t)));
    c.fill(top, 15.4, [&](double y) -> int {
      if (t > 0.93 || y > 13.8) return 13;
      const double gleam = sq((t - 0.34) / 0.2) + sq((z - 20) / 7);
      if (gleam < 1) return gleam < 0.4 ? 2 : 11;
      if (z < 11 && t < 0.5) return z < 8.4 ? 12 : 14;
      return std::abs(z - 30 - 2 * t) < 0.6 ? 13 : 15;
    });
  }
}

// A low wedge with a glass-spined cockpit, under a wing as wide as the machine.
void fireScorpion(const Column& c) {
  const double x = c.x, z = c.z;
  const double half = along(z, {{0, 6}, {2, 11}, {8, 15.4}, {14, 17.4}, {22, 19}, {34, 20}, {45, 21}});
  const double edge = half - x;
  const auto emblem = [z](double y) -> int {  // the golden scorpion on each flank
    const double claw = sq((z - 38) / 4.8) + sq((y - 14.4) / 2.9), cut = sq((z - 35.4) / 2.5) + sq((y - 16) / 1.5);
    const double foot = sq((z - 38.4) / 3.1) + sq((y - 19.4) / 0.9);
    return (claw < 1 && cut > 1) || foot < 1 ? 14 : 9;
  };
  if (edge > 0 && z < 45) {
    const double deck = along(z, {{0, 22}, {4, 20.4}, {12, 17.6}, {22, 15.6}, {30, 14}, {38, 12.4}, {45, 12}});
    // Swollen front wings, then slab sides with the emblem.
    const double wing = sq((x - 12.4) / 4.6) + sq((z - 21) / 9);
    // The tail closes in a wall as high as the wing.
    const double roof = z > 43.2 ? along(x, {{17.4, 5}, {20.8, 13.5}})
                                 : deck + 1.4 * sq(x / half) + 2.6 * sq(std::max(0.0, 1 - edge / 2)) - 3.6 * std::max(0.0, 1 - wing);
    const double belly = along(z, {{0, 25.4}, {5, 28}, {16, 30}, {45, 31}});
    const double sill = along(z, {{0, 23.4}, {6, 24.4}, {45, 25}});
    c.fill(roof, belly, [&](double y) -> int {
      if (z > 43.2) {  // the tail panel
        if (y > 28) return x < 18.6 ? 3 : 8;
        if (z < 44 && y < deck + 1) return 6;  // seen through the tunnel
        const double plate = 23.6 - 0.02 * sq(x);
        if (y > plate) return x < 3.4 && y < 27.4 ? (x < 1.4 ? 14 : 12) : 1;
        if (x > 11.2 && x < 15 && y > 9 && y < 15.6)  // tail lamps in black frames
          return x < 11.9 || x > 14.3 || y < 9.7 || y > 14.9 ? 1 : x > 13.2 ? 15 : y < 10.8 || y > 13.8 ? 14 : 2;
        const double vee = 3.9 - (y - 8.6) * 0.27;
        if (y > 8.6 && y < 19 && x < vee) return z > 44.2 ? 0 : x > vee - 0.8 ? 1 : 6;
        if (y > plate - 1.2 || y < roof + 1.2) return 3;
        return x > 17.6 ? 8 : x < 9 ? 4 : 5;
      }
      if (y > sill && y < sill + 1.3) return 1;
      if (y >= sill + 1.3) return y < sill + 2.6 ? (y < sill + 1.9 ? 3 : 8) : y < belly - 1.4 ? 6 : 10;
      if (wing < 1) {  // light over the wheel arches, with a black slit in front
        if (wing > 0.42 && wing < 0.78 && z < 23 && x > 11.4) return 1;
        return y < roof + 1.6 ? (wing < 0.3 ? 3 : 4) : 5;
      }
      if (edge < 2.4 && z > 30) return emblem(y);
      if (z < 13 && x < 11.5 && y < roof + 1.6) {  // embossed bonnet
        if (x < 0.8) return 4;
        const double scale = std::fmod(z + 2.2 * std::sin(x * 1.5), 2.6);
        return scale < 0.8 ? 10 : scale < 1.5 ? 11 : 9;
      }
      if (z < 13 && std::abs(x - 12) < 0.7 && y < roof + 1.3) return 3;
      return y < roof + 1.2 ? 8 : 9;
    });
  }
  // The cockpit: a white blade of glass between two black panes, then a magenta hump.
  const double oval = sq((z - 21) / 11.5), wide = 5 * std::sqrt(std::max(0.0, 1 - oval));
  if (x < wide) {
    const double crown = along(z, {{9.5, 18}, {13, 13.2}, {17, 8.8}, {21, 6.4}, {25, 6}, {29, 8.4}, {32.5, 13}});
    const double t = x / wide, top = crown + (17 - crown) * t * t;
    c.fill(top, 18, [&](double) -> int {
      if (z < 21) return x < 1.7 ? 2 : x < 2.5 ? 12 : t > 0.88 ? 13 : 10;
      if (z < 22.2) return 13;
      if (std::abs(z - 25.4) < 0.6 && x > 1) return 1;
      return x < 1 ? 3 : t < 0.7 ? 4 : 8;
    });
  }
  // The wing roofs a tunnel that is open to the front between two solid flanks.
  if (z > 32.5 && z < 44 && x > 15.5) {
    c.fill(5, 15.4, [&](double y) -> int {
      const double skin = along(y, {{5, 17.8}, {13.5, 20.6}});
      if (x > skin || x < skin - 1.5 || z < along(y, {{5, 35}, {14, 32.6}})) return 0;
      return x < skin - 1 ? 8 : y < 6.4 ? 11 : emblem(y);
    });
  }
  if (z > 33.6 && z < 46.4 && x < 18.4) {
    const double top = 3.6 + 0.004 * sq(x) + 0.7 * sq((z - 40) / 6.4);
    c.fill(top, top + 1.9, [&](double y) -> int {
      if (z < 34.8 || z > 45.3 || x > 17.4) return 3;
      return y < top + 0.8 ? 5 : 9;
    });
  }
  if (z > 35 && z < 40 && x > 10.4 && x < 12) c.fill(5, 14.4, z < 36.2 ? 8 : 6);
}

}  // namespace

Hull sculptHull(int machine, const std::array<RGB, 16>& palette, const std::vector<SpriteFrame>& sprites,
                int resolution) {
  const int res = std::max(1, resolution);
  if (machine < 0 || machine > 7 || sprites.size() != FRONT + 1)
    throw std::runtime_error("sculptHull: invalid machine or sprite set");
  const Guide& guide = GUIDES[machine];
  std::vector<View> views;
  for (size_t i = 0; i < sprites.size(); i++) {
    views.push_back(silhouette(sprites[i], YAW[i] * std::numbers::pi / 180, guide));
  }
  if (res > 1)
    for (View& view : views) view.bevel = true;
  const View &rear = views[REAR], &side = views[SIDE], &front = views[FRONT];
  // Two voxels per rear pixel. Keep model coordinates independent of
  // padding in the frame and of the 3D scene's world scale.
  const double length = guide.outline.back().z;
  const int width0 = static_cast<int>(4 * maxBreadth(guide));
  const int depth0 = static_cast<int>(jsRound(width0 * guide.length / guide.width));
  const int height0 = static_cast<int>(jsRound(width0 * guide.height / guide.width));
  const int width = width0 * res, depth = depth0 * res, height = height0 * res;
  Hull hull;
  hull.grid = {width, height, depth, 6.0 / width0 / res};
  hull.cells.assign(static_cast<size_t>(width) * depth * height, 0);
  std::array<uint32_t, 16> colors;
  for (int i = 0; i < 16; i++) {
    colors[i] = static_cast<uint32_t>(palette[i].r << 16 | palette[i].g << 8 | palette[i].b);
  }
  // Reserve packed zero for air. Opaque SNES black reads as dark glass/ink.
  colors[1] = 0x091025;
  hull.paint = colors[guide.paint];
  const int rowStart = *std::min_element(side.top.begin(), side.top.end());
  const int rowEnd = *std::max_element(side.bottom.begin(), side.bottom.end());
  const int rows = rowEnd - rowStart;
  if (rows <= 0) throw std::runtime_error("F-Zero ROM machine side sprite is empty");
  // Rudder bounds come from the resolution-1 grid, scaled: the hinges stay where they are.
  const auto level = [&](double row) { return static_cast<int>(jsRound((rowEnd - row) * height0 / rows)); };

  // Use the same sprite coordinates as the sculpt below. Only cut out
  // trailing blades, leaving the deck, engine bells and spoiler fixed.
  const auto rudder = [&](double inner, double outer, double start, double from, double to) {
    const int hinge = static_cast<int>(jsRound(start * depth0 / length)) * res;
    const int base = level(to) * res, top = level(from) * res;
    const int center = width0 / 2;
    const int left = static_cast<int>(center + inner * 2) * res, right = static_cast<int>(center + outer * 2) * res;
    // C++ only (ROM hardening): the levels come from the side sprite's occupied rows. A sprite
    // drawn differently from the cartridge's can put a rudder outside the grid; reject it here,
    // before hullParts() cuts it out of the voxels (which checks again).
    if (base < 0 || top > height || base >= top) throw std::runtime_error("F-Zero ROM machine rudder outside hull");
    hull.rudders.push_back({left, right, base, top, hinge});
    if (inner > 0) hull.rudders.push_back({width - right, width - left, base, top, hinge});
  };
  switch (machine) {
    case 0: rudder(20, 22, 39, rowStart, rowEnd); break;    // Falcon end plates
    case 1: rudder(-1, 1, 39, rowStart, 7); break;          // Goose dorsal tail fin
    case 2: rudder(11, 13.5, 37, 4, 17.5); break;           // Fox spoiler uprights
    case 3: rudder(-1, 1, 40, rowStart, rowEnd); break;     // Stingray tail
    case 4: rudder(19, 23, 38, rowStart, rowEnd); break;    // Blue Thunder's swept fins
    case 5: rudder(5, 8, 39, rowStart, 9); break;           // Green Amazone's tail horns
  }

  for (int j = 0; j < depth; j++) {
    const double z = (j + 0.5) * length / depth;
    size_t next = 0;
    while (guide.outline[next].z < z) next++;
    const auto [a, b] = guide.outline[next - 1];
    const auto [c, d] = guide.outline[next];
    const double span = b + (d - b) * (z - a) / (c - a);
    const double u = side.project(0, z);
    const double profile = sample(side.top, std::min(side.right - 1.0, std::max(0.0, u - 0.5)));
    const double keel = sample(side.bottom, std::min(side.right - 1.0, u));
    for (int i = 0; i < width / 2; i++) {
      // Two voxels per rear pixel at resolution 1; finer grids sample between the pixels.
      const double x = (i + 0.5) / (2 * res);
      if (x > span) continue;
      const auto [roof, floor] = carve(views, x, z);
      // The rear paint covers the last slice of the resolution-1 grid.
      guide.build(Column{x, z, roof, floor, span - x, profile, keel, j >= depth - res, res > 1, rear, front, side, u,
                         rows, rowStart, rowEnd, height, width, depth, j, i, hull, colors, 2.0 * res * rows / height});
    }
  }
  if (res == 1) addEngines(hull, sprites[REAR], machine, colors);
  else addEnginesFine(hull, sprites[REAR], machine, colors, res);
  return hull;
}

}  // namespace fnero
