#include "render/voxel_environment.h"

#include <algorithm>
#include <cmath>

#include "gfx/math.h"
#include "render/voxel_mesher.h"

namespace fnero {
namespace {
using gfx::hexColor;
using Color = glm::vec3;

// The same boxes are shared across the whole venue. Only the cores use
// the window map. Cladding is lit solid material, lights are linear HDR.
struct Plot {
  VenueLayout& layout;
  const LandmarkPlacement& p;
  const int variant;
  const bool nearRoad;
  const Color wall, neon;
  InstanceData& trim = layout.trim;
  InstanceData& lights = layout.glowCaps;

  // Horizontal dimensions and offsets are fractions of the original plot.
  // Vertical dimensions are in world units, relative to its roof.
  void box(InstanceData& batch, Color color, double x, double z, double w, double d, double top, double height) {
    glm::mat4 m(1);
    m[0].x = float(w * p.sx);
    m[1].y = float(height);
    m[2].z = float(d * p.sz);
    m[3] = {p.x + x * p.sx, p.y + (p.sy - height) / 2 + top, p.z + z * p.sz, 1};
    batch.matrices.push_back(m);
    batch.colors.push_back(color);
    ++batch.count;
  }

  void core(double w, double d) { box(layout.props, wall, 0, 0, w, d, 0, p.sy); }

  void band(InstanceData& batch, Color color, double span, double top, double height) {
    box(batch, color, 0, 0, span, span, top, height);
  }

  // Observation decks and alternating dark reveals on Mute City's towers.
  void city() {
    const double shaft = variant == 0 ? 0.62 : 0.80;
    const Color frame = wall * 0.42f;
    core(shaft, shaft);
    for (int x : {-1, 1})
      for (int z : {-1, 1}) box(trim, frame, x * shaft * 0.48, z * shaft * 0.48, 0.09, 0.09, -1, p.sy - 1);
    const double spacing = 12 + variant * 3;
    for (double y = -2; y > -p.sy + 2; y -= spacing) {
      const double width = variant == 0 || y == -2 ? 1.0 : 0.89;
      band(trim, frame, width - 0.035, y, 2.4);
      band(trim, wall * 1.35f, width, y + 0.55, 1);
      if (p.hasGlowCap && (y == -2 || variant == 0)) band(lights, neon, width - 0.012, y - 0.75, 0.66);
    }
    band(trim, frame, 0.91, 0.2, 1);
    if (!nearRoad) return;
    if (variant == 2) {
      for (int side : {-1, 1}) {
        box(trim, frame, 0.18 * side, 0, 0.18, 0.90, -2, p.sy - 2);
        box(lights, neon, 0.18 * side, 0, 0.038, 0.91, -5, p.sy * 0.6);
        box(trim, frame, 0, 0.20 * side, 0.90, 0.12, -2, p.sy - 2);
        box(lights, neon * 0.6f, 0, 0.20 * side, 0.91, 0.028, -5, p.sy * 0.6);
      }
    }
    for (int i = 0; i < 3; ++i) box(trim, wall * 1.4f, -0.22 + 0.22 * i, 0.36, 0.14, 0.095, 0.95, 0.8);
  }

  // Dark fluted monoliths with gilded crowns echo Silence's distant needles.
  void silence() {
    core(0.64, 0.64);
    const auto brass = hexColor(0xe4ac46);
    for (int x : {-1, 1})
      for (int z : {-1, 1}) {
        const double crown = 3 + (x * z == 1 ? 2 * variant : 0);
        box(trim, wall * 0.5f, x * 0.32, z * 0.32, 0.18, 0.18, 1, p.sy + 1);
        box(trim, brass, x * 0.32, z * 0.32, 0.13, 0.13, crown, crown + 2);
        box(lights, {1.6f, 0.90f, 0.12f}, x * 0.32, z * 0.32, 0.08, 0.08, crown + 0.4, crown - 1);
        if (p.hasGlowCap) box(lights, neon, x * 0.405, z * 0.32, 0.028, 0.06, -2, 0.44 * p.sy);
      }
    band(trim, brass, 0.68, 0.3, 0.9);
    band(lights, neon * 0.7f, 0.67, -1.5, 0.55);
    if (nearRoad)
      for (int i = -1; i <= 1; ++i) {
        box(trim, wall * 0.32f, 0.14 * i, 0, 0.055, 0.70, -3, p.sy - 3);
        box(trim, wall * 0.32f, 0, 0.14 * i, 0.70, 0.055, -3, p.sy - 3);
      }
  }

  // Port Town container yards. A raised crossbeam, counterweight and
  // suspended cargo leave real openings through the gantry.
  void port() {
    core(0.81, 0.82);
    const Color steel = hexColor(0x293152), rust = hexColor(0xd9633b);
    band(trim, steel, 1, 0.25, 2);
    for (int x : {-1, 1}) {
      box(trim, rust, x * 0.41, 0, 0.105, 0.90, -1.75, p.sy - 1.75);
      if (p.hasGlowCap) box(lights, neon, x * 0.41, 0, 0.108, 0.91, -3, 1.15);
    }
    if (variant == 0) {
      for (int x : {-1, 1}) box(trim, steel, 0.29 * x, 0.39, 0.09, 0.13, 13, 13);
      box(trim, rust, 0, 0.39, 1, 0.16, 14, 2.2);
      box(trim, wall, -0.35, 0.38, 0.22, 0.23, 16, 4);
      box(trim, steel, 0.085, 0.39, 0.025, 0.03, 12, 4);
      box(trim, hexColor(0x1bac98), 0.085, 0.39, 0.24, 0.18, 8, 3.4);
      box(lights, neon, 0.47, 0.39, 0.06, 0.17, 14.8, 1);
    } else {
      for (int i = 0; i < (nearRoad ? 3 : 1); ++i) {
        const double x = -0.32 + i * 0.32;
        box(trim, (i + variant) % 2 ? rust : hexColor(0x307b83), x, 0, 0.28, 0.56, 4.3, 4.1);
        box(trim, steel, x, 0, 0.29, 0.57, 4.6, 0.48);
      }
    }
    if (nearRoad)
      for (int i = -2; i <= 2; ++i) {
        box(trim, steel, 0.14 * i, 0, 0.035, 0.87, -2, p.sy - 2);
        box(trim, steel, 0, 0.14 * i, 0.84, 0.035, -2, p.sy - 2);
      }
  }

  // Stepped wind stations under the animated turbines. The hub's original
  // base remains at y=0, clear of the equipment on the outer parapet.
  void wind() {
    const auto steel = hexColor(0x344964), white = hexColor(0xb8cdda), orange = hexColor(0xf55c29);
    const double shaft = 0.44 + variant * 0.065;
    core(shaft, shaft);
    band(trim, steel, shaft + 0.18, -1.25, 4.5);
    band(trim, white, shaft + 0.26, 0, 1.6);
    band(trim, white * 0.65f, shaft + 0.22, -5.2, 1.5);
    band(lights, p.hasGlowCap ? neon : neon * 0.28f, shaft + 0.19, -2.35, 1.05);
    for (int side : {-1, 1}) {
      const double x = side * (shaft * 0.5 + 0.024);
      box(trim, white * 0.72f, x, 0, 0.09, shaft + 0.065, -6.5, p.sy - 6.5);
      box(trim, orange, x, 0, 0.10, shaft + 0.08, -8, 1.8);
      if (nearRoad) {
        box(trim, steel, 0, x, 0.22, 0.08, -6, p.sy - 6);
        // Recessed intake on each face, pale louvres and a pair of tall
        // conduits below the orange service deck, visible from either turn.
        box(trim, steel, x, 0, 0.132, 0.31, -10.5, 9.5);
        for (int j = 0; j < 5; ++j) {
          box(trim, white, 0, x, 0.23, 0.095, -8.0 - j * 1.4, 0.48);
          box(trim, white, x, 0, 0.15, 0.27, -11.8 - j * 1.4, 0.48);
        }
        for (int z : {-1, 1}) {
          box(trim, steel, x, z * 0.19, 0.14, 0.048, -6.4, p.sy - 6.4);
          box(trim, orange, x, z * 0.19, 0.15, 0.054, -10, 2);
        }
        box(lights, neon * 0.48f, x, 0, 0.15, 0.18, -19, 0.45);
      }
    }
    if (nearRoad && variant != 1) {
      box(trim, white, 0.26, -0.22, 0.055, 0.055, 6, 6.1);
      box(lights, {3.8f, 0.34f, 0.05f}, 0.26, -0.22, 0.07, 0.07, 6.9, 1);
    }
  }

  // Sandstone shelves, worn into narrow vertical fins in Red Canyon and
  // broad sand-covered terraces around the ruins in Sand Ocean.
  void mesa(bool canyon) {
    const auto cap = hexColor(canyon ? 0xf59659 : 0xffdf8a);
    const auto seam = hexColor(canyon ? 0x7b3934 : 0xa4552a);
    core(0.65, 0.65);
    const int steps = nearRoad ? 8 : 4;
    const double h = p.sy / steps;
    for (int i = 0; i < steps; ++i) {
      const double width = 0.73 + 0.19 * i / steps + 0.025 * ((i + variant) % 3);
      const double shift = 0.016 * ((i * 7 + variant) % 3 - 1);
      const auto stone = i == 0 ? cap : glm::mix(wall, seam, i % 3 == 2 ? 0.6f : 0.1f);
      box(trim, stone, shift, -shift, width, width, -i * h, h + 0.05);
    }
    if (!nearRoad) return;
    if (canyon) {
      for (int j = 0; j < 10; ++j) {
        const double u = 0.15 * ((j % 5) - 2), v = j % 2 ? 0.37 : -0.37;
        const double x = j < 5 ? u : v, z = j < 5 ? v : u;
        const double height = p.sy * (0.53 + ((j * 7 + variant) % 6) * 0.11);
        const double w = (j < 5 ? 0.15 : 0.25), d = (j < 5 ? 0.25 : 0.15);
        box(trim, (j % 2 ? wall : seam) * 1.15f, x, z, w, d, height - p.sy, height);
        box(trim, cap, x, z, w + 0.01, d + 0.01, height - p.sy + 0.4, 1.2);
      }
    } else if (p.y - p.sy * 0.5 > layout.floorY + 1) {
      // Only the upper terrace carries ruins.
      for (int x : {-1, 1})
        for (int z : {-1, 1}) {
          const double height = x == z ? 4 + 3 * variant : 3;
          box(trim, wall, x * 0.24, z * 0.24, 0.13, 0.13, height, height);
          box(trim, cap, x * 0.24, z * 0.24, 0.17, 0.17, height + 1, 1.7);
        }
      band(trim, seam, 0.79, -0.9, 0.67);
    }
  }

  void island() {
    core(0.62, 0.62);
    const auto moss = hexColor(variant == 2 ? 0x86b43d : 0x519947);
    for (int i = 0; i < 4; ++i) {
      const double span = 0.89 - 0.16 * i;
      const double x = (variant - 1) * 0.055 * i;
      box(trim, wall * (0.82f + i * 0.14f), x, 0, span, span, i * 3, i ? 3.2 : p.sy * 0.8);
      box(trim, moss, x, 0, span + 0.035, span + 0.035, i * 3 + 1.6, 2.4);
    }
    if (p.hasGlowCap) {
      const double x = (variant - 1) * 0.165;
      box(trim, hexColor(0xecebdd), x, 0, 0.13, 0.13, 18, 8.5);
      box(trim, hexColor(0xd44235), x, 0, 0.14, 0.14, 15, 2.0);
      box(lights, {3.8f, 3.6f, 1.4f}, x, 0, 0.17, 0.17, 20, 2.2);
      box(trim, hexColor(0xb53142), x, 0, 0.20, 0.20, 21, 1.3);
    }
    if (nearRoad)
      for (int side : {-1, 1}) {
        box(trim, wall * 0.66f, 0.24 * side, 0, 0.25, 0.98, -3, p.sy - 3);
        box(trim, moss, 0.24 * side, 0, 0.28, 1, -2, 1.3);
        for (int i = 0; i < 3; ++i)
          box(lights, {0.09f, 0.53f + 0.12f * i, 0.83f}, (0.019 + i * 0.031) * side, 0.455 * side, 0.031, 0.04, 1.5,
              p.sy + 1);
      }
  }

  // Irregular clusters of tapered ice and basalt columns. The offsets and
  // terraces differ for each plot. Keep the highest shard near its centre.
  void spires(bool ice) {
    core(0.50, 0.50);
    const Color crest = ice ? hexColor(0xe4ffff) : hexColor(0x33182b);
    const Color crack = ice ? Color(0.38f, 1.15f, 1.7f) : Color(4.0f, 0.56f, 0.035f);
    const int count = nearRoad ? 7 : 4;
    for (int j = 0; j < count; ++j) {
      const double a = j * 2.4 + variant;
      const double x = j ? std::cos(a) * 0.30 : 0, z = j ? std::sin(a) * 0.30 : 0;
      const double top = j ? (0.09 - 0.12 * ((j + variant) % 5)) * p.sy : 7 + variant * 2;
      const double w = (j ? 0.26 + 0.04 * (j % 3) : 0.56);
      const auto rock = glm::mix(wall, crest, 0.16f * ((j + variant) % 4)) * (j % 2 ? 0.66f : 1.0f);
      box(trim, rock, x, z, w, w, top, p.sy + top);
      box(trim, crest, x, z, w + 0.025, w + 0.025, top + 0.8, 1.1);
      if (ice) {
        for (int k = 1; k <= 4; ++k)
          box(trim, glm::mix(rock, crest, 0.21f * k), x + 0.018 * k, z, w * (1 - 0.21 * k), w * (1 - 0.20 * k),
              top + 3.2 * k, 3.25);
        if (p.hasGlowCap || j == 0)
          box(lights, crack, x - 0.18 * w, z, 0.035, w + 0.018, top - 0.5, (p.sy + top) * 0.68);
      } else {
        box(lights, crack, x, z, w + 0.01, w + 0.01, top - 0.45, 1.3);
        if (j == 0 || (nearRoad && p.hasGlowCap)) {
          // Lava takes a stepped path down opposing faces.
          const double fall = (p.sy + top) * 0.15;
          for (int k = 0; k < 5; ++k) {
            const double shift = w * 0.10 * (((j + 3 * k) % 5) - 2);
            box(lights, crack * (1.0f - 0.13f * k), x + shift, z, w * 0.14, w + 0.018, top - k * fall, fall);
          }
        }
      }
    }
  }

  void build(bool rooftop) {
    if (rooftop) {
      core(0.9, 0.9);
      band(trim, wall * 0.52f, 1, 0.15, 0.85);
      if (p.hasGlowCap) band(lights, neon * 2.0f, 1, 1, 1.3);
      return;
    }
    switch (layout.style) {
      case VenueStyle::city:
        city();
        break;
      case VenueStyle::silence:
        silence();
        break;
      case VenueStyle::port:
        port();
        break;
      case VenueStyle::wind:
        wind();
        break;
      case VenueStyle::desert:
        mesa(false);
        break;
      case VenueStyle::canyon:
        mesa(true);
        break;
      case VenueStyle::ocean:
        island();
        break;
      case VenueStyle::ice:
        spires(true);
        break;
      case VenueStyle::fire:
        spires(false);
        break;
    }
  }
};
}  // namespace

void buildLandmarkInstances(VenueLayout& layout, const DecodedTrack& track) {
  // Select fine detail once at load time. Buildings never change shape as
  // the camera approaches, and the outer ring needs fewer instances.
  for (size_t i = 0; i < layout.placements.size(); ++i) {
    const auto& p = layout.placements[i];
    const bool nearRoad = std::any_of(track.checkpoints.begin(), track.checkpoints.end(), [&](const Checkpoint& cp) {
      const double dx = cp.x * WORLD_SCALE - p.x, dz = cp.y * WORLD_SCALE - p.z;
      return dx * dx + dz * dz < 260 * 260;
    });
    Plot plot{layout, p, int(i % 3), nearRoad, hexColor(p.color), hexColor(layout.theme.glowColor) * 2.4f};
    plot.build(i >= layout.foundations.size());
  }
}

}  // namespace fnero
