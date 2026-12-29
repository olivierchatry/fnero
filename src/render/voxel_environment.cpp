#include "render/voxel_environment.h"

#include <algorithm>
#include <cmath>
#include <glm/gtc/quaternion.hpp>
#include <numbers>

#include "gfx/device.h"
#include "gfx/math.h"
#include "render/voxel_mesher.h"  // WORLD_SCALE, TILE_WORLD_SIZE
#include "rom/js_math.h"
#include "shaders/horizon_frag.h"
#include "shaders/horizon_vert.h"

namespace fnero {

namespace {

constexpr double PI = std::numbers::pi;

/** Ground fog thickness per venue: sea mist, canyon dust, storm murk, lava smoke… */
float groundFogOf(VenueStyle s) {
  switch (s) {
    case VenueStyle::city: return 0.42f;
    case VenueStyle::silence: return 0.58f;
    case VenueStyle::ocean: return 0.48f;
    case VenueStyle::desert: return 0.38f;
    case VenueStyle::wind: return 0.68f;
    case VenueStyle::port: return 0.52f;
    case VenueStyle::canyon: return 0.38f;
    case VenueStyle::ice: return 0.54f;
    case VenueStyle::fire: return 0.54f;
  }
  return 0;
}

struct AtmosphereScalars {
  float fogDensity, heightFog, heightFalloff, sunElevation, sunIntensity, godRays, sunDisc, haze, bloom;
};

AtmosphereScalars atmosphereOf(VenueStyle s) {
  switch (s) {
    case VenueStyle::city: return {0.0012f, 0.016f, 0.06f, 0.3f, 0.6f, 0.35f, 3, 0, 1.0f};
    case VenueStyle::silence: return {0.0014f, 0.022f, 0.05f, 0.4f, 0.5f, 0.2f, 2, 0, 1.2f};
    case VenueStyle::ocean: return {0.0007f, 0.01f, 0.07f, 0.2f, 1.0f, 0.6f, 5, 0, 0.5f};
    case VenueStyle::desert: return {0.0009f, 0.014f, 0.06f, 0.17f, 1.1f, 0.7f, 6, 0.45f, 0.5f};
    case VenueStyle::wind: return {0.0011f, 0.012f, 0.045f, 0.26f, 0.8f, 0.5f, 2.5f, 0.12f, 0.55f};
    case VenueStyle::port: return {0.0011f, 0.016f, 0.06f, 0.1f, 1.0f, 0.6f, 4, 0, 0.9f};
    case VenueStyle::canyon: return {0.0009f, 0.014f, 0.06f, 0.13f, 1.1f, 0.75f, 6, 0.3f, 0.55f};
    case VenueStyle::ice: return {0.0007f, 0.01f, 0.06f, 0.22f, 1.0f, 0.5f, 5, 0, 0.6f};
    case VenueStyle::fire: return {0.0012f, 0.02f, 0.06f, 0.09f, 0.9f, 0.6f, 4, 1.0f, 1.1f};
  }
  return {};
}

bool nightStyle(VenueStyle s) {
  return s == VenueStyle::city || s == VenueStyle::silence || s == VenueStyle::port || s == VenueStyle::fire;
}
/** Venues whose circuits get lamp posts with volumetric cones & light pools along the ROM checkpoints. */
bool lampStyle(VenueStyle s) { return nightStyle(s) || s == VenueStyle::wind; }

class SeededRandom {
 public:
  explicit SeededRandom(double seed) : s_(uint32_t(toInt32(seed))) {}
  double operator()() {
    s_ = s_ * 1664525u + 1013904223u;  // (s * 1664525 + 1013904223) >>> 0, exact in doubles too
    return s_ / 4294967296.0;
  }

 private:
  uint32_t s_;
};

// pixelTexture(): RGBA8 bytes of `pixel(x, y)` (0xRRGGBB, top row first like the DataTexture data).
template <class F>
std::vector<uint8_t> pixelTexture(int w, int h, F pixel) {
  std::vector<uint8_t> rgba(size_t(w) * h * 4);
  for (int i = 0; i < w * h; i++) {
    const uint32_t c = pixel(i % w, i / w);
    rgba[i * 4 + 0] = uint8_t(c >> 16);
    rgba[i * 4 + 1] = uint8_t(c >> 8);
    rgba[i * 4 + 2] = uint8_t(c);
    rgba[i * 4 + 3] = 255;
  }
  return rgba;
}

// CSS rgb() channel as a canvas fillStyle parses it: clamp, then round half up.
uint8_t cssChannel(double v) { return uint8_t(std::floor(std::clamp(v, 0.0, 255.0) + 0.5)); }

/** 64×64 pixel-art lava: dark basalt crust plates split by glowing magma cracks. */
void paintLava(std::vector<uint8_t>& crust, std::vector<uint8_t>& glow) {
  crust.assign(64 * 64 * 4, 255);
  glow.assign(64 * 64 * 4, 255);
  for (int y = 0; y < 64; y++) {
    for (int x = 0; x < 64; x++) {
      const double u = (x / 64.0) * PI * 2;
      const double v = (y / 64.0) * PI * 2;
      // Tileable warped sine field; cracks live near its zero crossings.
      const double n = std::sin(u * 3 + std::sin(v * 2) * 1.7) + std::sin(v * 4 + std::cos(u * 2) * 1.3) +
                       0.5 * std::sin((u + v) * 5);
      const double crack = std::max(0.0, 1 - std::abs(n) * 2.2);
      const double shade = 18 + ((x * 7 + y * 13) % 5) * 4;
      uint8_t* c = &crust[(y * 64 + x) * 4];
      c[0] = cssChannel(shade + 12);
      c[1] = cssChannel(shade * 0.55);
      c[2] = cssChannel(shade * 0.5);
      const double g = crack * crack;
      uint8_t* o = &glow[(y * 64 + x) * 4];
      o[0] = cssChannel(jsRound(255 * std::min(1.0, g * 1.6)));
      o[1] = cssChannel(jsRound(150 * g * g));
      o[2] = cssChannel(jsRound(30 * g * g * g));
    }
  }
}

glm::mat4 composeD(const glm::dvec3& p, const glm::dquat& q, const glm::dvec3& s) {
  glm::dmat4 m(glm::mat3_cast(q));
  m[0] *= s.x;
  m[1] *= s.y;
  m[2] *= s.z;
  m[3] = glm::dvec4(p, 1.0);
  return glm::mat4(m);
}

glm::dquat yawQuat(double yaw) { return glm::dquat(std::cos(yaw / 2), 0, std::sin(yaw / 2), 0); }

// Quaternion.setFromUnitVectors(vFrom, vTo) (vectors normalized).
glm::dquat setFromUnitVectors(const glm::dvec3& vFrom, const glm::dvec3& vTo) {
  double r = glm::dot(vFrom, vTo) + 1;
  double x, y, z, w;
  if (r < 2.220446049250313e-16) {
    r = 0;
    if (std::abs(vFrom.x) > std::abs(vFrom.z)) {
      x = -vFrom.y, y = vFrom.x, z = 0, w = r;
    } else {
      x = 0, y = -vFrom.z, z = vFrom.y, w = r;
    }
  } else {
    x = vFrom.y * vTo.z - vFrom.z * vTo.y;
    y = vFrom.z * vTo.x - vFrom.x * vTo.z;
    z = vFrom.x * vTo.y - vFrom.y * vTo.x;
    w = r;
  }
  const double l = std::sqrt(x * x + y * y + z * z + w * w);
  return glm::dquat(w / l, x / l, y / l, z / l);
}

glm::vec3 lerpColor(glm::vec3 a, glm::vec3 b, float t) { return a + (b - a) * t; }

}  // namespace

std::vector<LampPost> findLampPosts(const DecodedTrack& track, int every, int max, int offset) {
  auto onTrack = [&](double wx, double wz) {
    const double tx = std::floor(wx / TILE_WORLD_SIZE);
    const double ty = std::floor(wz / TILE_WORLD_SIZE);
    if (tx < 0 || tx >= 1024 || ty < 0 || ty >= 512) return false;
    return isTrackSurface(classifyTile(track.tiles[size_t(ty) * 1024 + size_t(tx)]));
  };
  const auto& cps = track.checkpoints;
  std::vector<LampPost> out;
  const int n = int(cps.size());
  for (int i = offset; i < n && int(out.size()) < max; i += every) {
    const Checkpoint& a = cps[i];
    const Checkpoint& b = cps[(i + 1) % n];
    const double len = jsHypot(double(b.x - a.x), double(b.y - a.y));
    if (!len) continue;
    const double side = std::fmod(double(i - offset) / every, 2.0) == 0 ? 1 : -1;
    const double px = (-(b.y - a.y) / len) * side;
    const double pz = ((b.x - a.x) / len) * side;
    const double cx = a.x * WORLD_SCALE;
    const double cz = a.y * WORLD_SCALE;
    if (!onTrack(cx, cz)) continue;
    double d = 0;
    while (d < 60 && onTrack(cx + px * d, cz + pz * d)) d += 0.5;
    d += 1.5;
    const double x = cx + px * d;
    const double z = cz + pz * d;
    if (d > 60 || onTrack(x, z)) continue;
    // Clear of the start gate's legs (start_gate.h).
    if (std::abs(x - track.startX * WORLD_SCALE - 6) < 14 && std::abs(z - track.startY * WORLD_SCALE) < 60) continue;
    out.push_back({x, z, -px, -pz, d});
  }
  return out;
}

VenueTheme getVenueTheme(int venueId, int variant) {
  switch (venueId) {
    case 0:  // Big Blue
      return {0x2688e8, 0xabeeff, 0xfff7e2, 0x62a8e8, 0x0b64b8, 0x1a8be0,
              {0x2a6680, 0x3b8098, 0x6c8ca0, 0xc8d8e6}, 0x66f0ff, VenueStyle::ocean};
    case 1:  // Silence
      if (variant == 3)  // Silence II (Satellaview): towers with lime windows in a violet haze
        return {0x1a0830, 0x5b2f78, 0xffb6d0, 0x583a86, 0x160a2c, 0x2c1658,
                {0x2a1c48, 0x3b2866, 0x1c1232, 0x4c3680}, 0xd6e24a, VenueStyle::silence};
      return {0x050714, 0x0c1028, 0x99b8ff, 0x2d3866, 0x080b18, 0x131932,
              {0x1b2038, 0x262e4d, 0x14182a, 0x353f64}, 0x00ffe5, VenueStyle::silence};
    case 2:  // Sand Ocean
      if (variant == 3)  // Sand Storm I (Satellaview): ochre dunes under an orange sky
        return {0xd86a18, 0xe8b45c, 0xffd890, 0xb87838, 0xa86c1a, 0xc08426,
                {0x9c6020, 0xc48830, 0x784814, 0xd8a044}, 0xffc848, VenueStyle::desert};
      if (variant == 4)  // Sand Storm II (Satellaview): red-brown dunes at dusk
        return {0x2c1606, 0x7c5230, 0xffb070, 0x74503a, 0x5a2c10, 0x743c16,
                {0x5c3018, 0x7a4622, 0x40200e, 0x8e5a30}, 0xffa844, VenueStyle::desert};
      return {0xee8a38, 0xffd180, 0xffe4aa, 0xc27b48, 0xc47b34, 0xd99345,
              {0xb5682a, 0xd48b3e, 0x8f4c1e, 0xe2a85c}, 0xffd066, VenueStyle::desert};
    case 3:  // Port Town
      return {0x1a263e, 0xaa697a, 0xffd8b0, 0x4b5f80, 0x182230, 0x263448,
              {0x3d4d63, 0xc24834, 0xd99e2e, 0x2f6a99}, 0xffaa22, VenueStyle::port};
    case 4:  // Death Wind
      return {0x2b5060, 0xa5bcc6, 0xcce8f0, 0x4c7484, 0x274048, 0x36545c,
              {0x3b4d52, 0x4f646b, 0x2a393d, 0x677e85}, 0x88ffee, VenueStyle::wind};
    case 5:  // Red Canyon
      return {0xd85838, 0xffb36e, 0xffdfad, 0xb85c40, 0x7c2d1e, 0x9c3d28,
              {0xa83e24, 0xc85430, 0x7d291a, 0xdf7242}, 0xffb84d, VenueStyle::canyon};
    case 6:  // Fire Field
      return {0x1e0708, 0xb63518, 0xff6e30, 0x6e2018, 0x2b0a07, 0xd9380b,
              {0x2a1414, 0x421c18, 0x1c0d0d, 0x5c241a}, 0xff5500, VenueStyle::fire};
    case 8:  // White Land
      return {0x6cb8f2, 0x9ed4fa, 0xffffff, 0x8bc0e8, 0xd6ecfa, 0xb6ddf5,
              {0xe6f4ff, 0xa8d8f8, 0x7ac2f2, 0xc8e8ff}, 0x70f5ff, VenueStyle::ice};
    case 7:  // Mute City I / II / III
    default:
      // Day, sunset and night.
      if (variant == 1) {
        return {0x421950, 0xb84d67, 0xffb8d8, 0x683882, 0x140d24, 0x24163c,
                {0x2b2048, 0x3b2c60, 0x1f1938, 0x4b3878}, 0xff44cc, VenueStyle::city};
      }
      if (variant == 2) {
        return {0x0b1c36, 0x3e4288, 0xaadfff, 0x2c507a, 0x081322, 0x10223a,
                {0x1a2c4a, 0x264066, 0x132036, 0x325280}, 0x00f5ff, VenueStyle::city};
      }
      return {0x1838a0, 0x6491c9, 0xfffaff, 0xb6d5ff, 0x202c59, 0x454674,
              {0x6868a5, 0x8387c0, 0x475786, 0xae91bc}, 0x58faff, VenueStyle::city};
  }
}

std::vector<NearFlood> nearestFloods(const std::vector<Floodlight>& floods, double x, double z) {
  constexpr size_t LIT = 4;       // pbr.frag MAX_SPOT_LIGHTS, less one for the start signals
  constexpr double RANGE = 450;  // a road pool is a few pixels tall beyond this
  // ponytail: O(n log n) over <= 16 floodlights per frame, fine as is.
  std::vector<std::pair<double, const Floodlight*>> near;
  for (const Floodlight& f : floods) near.push_back({std::hypot(f.target.x - x, f.target.z - z), &f});
  std::sort(near.begin(), near.end());
  const double cut = near.size() > LIT ? std::min(RANGE, near[LIT].first) : RANGE;
  std::vector<NearFlood> lit;
  for (size_t i = 0; i < near.size() && i < LIT; i++) lit.push_back({near[i].second, nearestFade(near[i].first, cut)});
  return lit;
}

VenueLayout buildVenueLayout(const DecodedTrack& track) {
  using gfx::hexColor;
  VenueLayout L;
  const VenueTheme theme = getVenueTheme(track.meta.venueId, track.meta.variant);
  L.theme = theme;
  L.style = theme.style;

  const auto [minTx, maxTx, minTy, maxTy] = track.bounds;
  const double centerX = ((minTx + maxTx) * 0.5) * TILE_WORLD_SIZE;
  const double centerZ = ((minTy + maxTy) * 0.5) * TILE_WORLD_SIZE;
  const double spanX = (maxTx - minTx + 1) * TILE_WORLD_SIZE;
  const double spanZ = (maxTy - minTy + 1) * TILE_WORLD_SIZE;
  const double floorY = -36;
  L.centerX = centerX, L.centerZ = centerZ, L.spanX = spanX, L.spanZ = spanZ, L.floorY = floorY;

  const bool urban = theme.style == VenueStyle::city || theme.style == VenueStyle::silence ||
                     theme.style == VenueStyle::port;
  const bool isNight = nightStyle(theme.style) && (theme.style != VenueStyle::city || track.meta.variant != 0);
  L.urban = urban, L.isNight = isNight;

  L.floorPixels = pixelTexture(8, 8, [&](int x, int y) -> uint32_t {
    if (urban && (x == 0 || y == 0)) return theme.glowColor;
    if (theme.style == VenueStyle::fire && (x + y) % 4 == 0) return theme.glowColor;
    return (x + y) % 2 ? theme.floor : theme.floorAccent;
  });
  L.floorRoughness = theme.style == VenueStyle::ocean ? 0.12f : theme.style == VenueStyle::ice ? 0.18f : 0.85f;
  L.floorMetalness = theme.style == VenueStyle::ocean ? 0.55f : 0.1f;

  // Fire Field: flowing magma floor whose cracks emit HDR light for bloom.
  if (theme.style == VenueStyle::fire) {
    paintLava(L.lavaCrustPixels, L.lavaGlowPixels);
    L.floorEmissiveIntensity = 3;
    L.floorRoughness = 0.6f;
  }

  // 2. Scatter 3D Voxel Landmarks / Skyscrapers / Mesas / Ice Crystals / Volcano Spires
  SeededRandom rand(track.meta.index * 9973.0 + 1337);
  L.propRoughness = urban ? 0.32f : 0.75f;
  L.propMetalness = urban ? 0.6f : 0.1f;
  if (urban) {
    SeededRandom windowRandom(57.0 + track.meta.index);
    std::vector<double> panes(10 * 32);
    for (double& p : panes) p = windowRandom();
    L.windowPixels = pixelTexture(40, 128, [&](int x, int y) -> uint32_t {
      if (x < 2 || x >= 38 || y > 121 || x % 4 == 3 || y % 4 >= 2) return 0;
      const double lit = panes[(y >> 2) * 10 + (x >> 2)];
      return lit < .54 ? 0 : lit < .7 ? 0xf6b464 : lit < .82 ? 0xf9fcff : theme.glowColor;
    });
    L.propEmissiveIntensity = isNight ? 0.78f : 0.6f;
  }
  L.glowMatColor = glm::vec3(1);  // Trim lights carry their individual HDR colours.

  std::vector<LandmarkPlacement>& placements = L.placements;
  auto isNearTrack = [&](double wx, double wz, int clearanceTiles) {
    const int cx = int(std::floor(wx / TILE_WORLD_SIZE));
    const int cz = int(std::floor(wz / TILE_WORLD_SIZE));
    for (int dy = -clearanceTiles; dy <= clearanceTiles; dy += 2) {
      const int ty = cz + dy;
      if (ty < 0 || ty >= 512) continue;
      for (int dx = -clearanceTiles; dx <= clearanceTiles; dx += 2) {
        const int tx = cx + dx;
        if (tx < 0 || tx >= 1024) continue;
        if (isTrackSurface(classifyTile(track.tiles[size_t(ty) * 1024 + tx]))) return true;
      }
    }
    return false;
  };
  auto propColor = [&] { return theme.propColors[size_t(std::floor(rand() * theme.propColors.size()))]; };

  // Interior & surrounding landmarks (up to 480 crisp voxel structures)
  const int targetCount = theme.style == VenueStyle::ocean ? 160 : 420;
  for (int attempt = 0; attempt < targetCount * 3 && int(placements.size()) < targetCount; attempt++) {
    const bool inRing = attempt >= targetCount * 1.4;
    double wx, wz;
    if (inRing) {
      const double ang = rand() * PI * 2;
      const double rFactor = 0.62 + rand() * 0.72;
      wx = centerX + std::cos(ang) * spanX * rFactor;
      wz = centerZ + std::sin(ang) * spanZ * rFactor;
    } else {
      wx = centerX + (rand() - 0.5) * spanX * 1.45;
      wz = centerZ + (rand() - 0.5) * spanZ * 1.45;
    }

    const bool mesa = theme.style == VenueStyle::canyon || theme.style == VenueStyle::desert;
    if (isNearTrack(wx, wz, mesa ? 17 : 12)) continue;

    const uint32_t color = propColor();
    double sx = 12 + rand() * 22;
    double sz = 12 + rand() * 22;
    double sy = 24 + rand() * 75;
    bool hasGlowCap = false;

    switch (theme.style) {
      case VenueStyle::city:
      case VenueStyle::silence:
        sx = 10 + std::floor(rand() * 5) * 4;
        sz = 10 + std::floor(rand() * 5) * 4;
        sy = 26 + std::floor(rand() * 14) * 7;
        hasGlowCap = rand() < 0.7;
        break;
      case VenueStyle::desert:
      case VenueStyle::canyon: {
        // Stepped voxel mesas & sandstone dunes
        sx = 22 + rand() * 36;
        sz = 22 + rand() * 36;
        sy = 16 + rand() * 44;
        // Add a smaller stepped terrace on top!
        const uint32_t terraceColor = propColor();
        placements.push_back({wx, floorY + sy + sy * 0.2, wz, sx * 0.62, sy * 0.4, sz * 0.62, terraceColor, false});
        break;
      }
      case VenueStyle::ice:
        sx = 10 + rand() * 16;
        sz = 10 + rand() * 16;
        sy = 22 + rand() * 64;
        hasGlowCap = rand() < 0.45;
        break;
      case VenueStyle::ocean:
        // Rocky sea-stacks & futuristic coastal spires
        sx = 14 + rand() * 24;
        sz = 14 + rand() * 24;
        sy = 18 + rand() * 52;
        hasGlowCap = rand() < 0.35;
        break;
      case VenueStyle::port:
        sx = 14 + std::floor(rand() * 4) * 5;
        sz = 8 + std::floor(rand() * 4) * 5;
        sy = 18 + std::floor(rand() * 8) * 6;
        hasGlowCap = rand() < 0.55;
        break;
      case VenueStyle::fire:
        // Basalt volcanic spires with glowing lava fissures
        sx = 12 + rand() * 20;
        sz = 12 + rand() * 20;
        sy = 28 + rand() * 68;
        hasGlowCap = rand() < 0.65;
        break;
      case VenueStyle::wind:
        // Death Wind plateaus & pylons
        sx = 14 + rand() * 22;
        sz = 14 + rand() * 22;
        sy = 22 + rand() * 48;
        hasGlowCap = rand() < 0.4;
        break;
    }
    placements.push_back({wx, floorY + sy * 0.5, wz, sx, sy, sz, color, hasGlowCap});
  }

  // Keep the seeded rooftop and mast sites for the searchlights.
  const std::vector<LandmarkPlacement> foundations = placements;
  for (const LandmarkPlacement& p : foundations) {
    const double roof = p.y + p.sy / 2;
    if (urban && roof > 3 && rand() < .72) {
      const double height = 4 + std::floor(rand() * 4) * 2;
      placements.push_back({p.x, roof + height / 2, p.z, p.sx * .66, height, p.sz * .66, p.color, false});
      if (p.hasGlowCap) placements.push_back({p.x, roof + height + 5, p.z, 1.1, 10, 1.1, p.color, true});
    }
  }
  for (const LandmarkPlacement& p : foundations) L.foundations.push_back({p.x, p.y, p.z, p.sx, p.sy, p.sz});

  const glm::dquat identity(1, 0, 0, 0);
  buildLandmarkInstances(L, track);
  std::vector<const LandmarkPlacement*> glowItems;
  for (const LandmarkPlacement& p : placements)
    if (p.hasGlowCap) glowItems.push_back(&p);

  auto panorama = buildVoxelHorizon(track);
  L.horizon = std::move(panorama.geometry);
  L.skullEye = panorama.skullEye;
  L.horizonAnchor = {track.startX * WORLD_SCALE, 0, track.startY * WORLD_SCALE};
  L.atmosphere.skyBands = panorama.sky;

  // Keep the original random sequence for lights and traffic, even when
  // the cartridge scenery replaces these generic clouds and stars.
  const int skyCount = 140;
  L.skyMatColor = hexColor(isNight ? 0xeef6ff : 0xffffff);
  L.skyMatOpacity = isNight ? 0.85f : 0.58f;
  L.sky = InstanceData(skyCount);
  for (int i = 0; i < skyCount; i++) {
    const double ang = rand() * PI * 2;
    const double dist = 420 + rand() * 950;
    const double sx = isNight ? 2.5 + rand() * 3 : 28 + rand() * 48;
    const double sy = isNight ? 2.5 + rand() * 3 : 6 + rand() * 10;
    const double sz = isNight ? 2.5 + rand() * 3 : 18 + rand() * 32;
    const double px = centerX + std::cos(ang) * dist;
    const double py = 110 + rand() * 220;
    const double pz = centerZ + std::sin(ang) * dist;
    L.sky.matrices[i] = composeD({px, py, pz}, identity, {sx, sy, sz});
  }

  // 4. Volumetric light: lamp cones + road light pools, sweeping searchlights, abyss pillars, lava shafts.
  const glm::vec3 glow = hexColor(theme.glowColor);
  const glm::dvec3 down(0, -1, 0);
  const glm::dquat flipUp(std::cos(PI / 2), std::sin(PI / 2), 0, 0);  // setFromAxisAngle((1, 0, 0), PI)

  if (lampStyle(theme.style)) {
    const std::vector<LampPost> lamps = findLampPosts(track);
    if (!lamps.empty()) {
      L.hasLamps = true;
      const double poleH = 10;
      const double reach = 3.4;
      const glm::vec3 lampCol = lerpColor(glow, glm::vec3(1.0f), 0.35f);
      L.lampHeadColor = lampCol * 4.0f;
      const size_t n = lamps.size();
      L.poles = InstanceData(n), L.arms = InstanceData(n), L.heads = InstanceData(n), L.pools = InstanceData(n);
      L.cones = InstanceData(n);
      const glm::vec3 coneCol = lampCol * (nightStyle(theme.style) ? 0.55f : 0.3f);
      const glm::vec3 poolCol = lampCol * (nightStyle(theme.style) ? 0.9f : 0.45f);
      for (size_t i = 0; i < n; i++) {
        const LampPost& l = lamps[i];
        const double yaw = std::atan2(l.dirX, l.dirZ);
        const double hx = l.x + l.dirX * reach;
        const double hz = l.z + l.dirZ * reach;
        const glm::dquat q = yawQuat(yaw);
        L.poles.matrices[i] = composeD({l.x, poleH / 2 - 4, l.z}, q, glm::dvec3(1));
        L.arms.matrices[i] = composeD({l.x + l.dirX * reach * 0.5, poleH, l.z + l.dirZ * reach * 0.5}, q, glm::dvec3(1));
        L.heads.matrices[i] = composeD({hx, poleH - 0.3, hz}, q, glm::dvec3(1));
        L.cones.matrices[i] = composeD({hx, poleH - 0.5, hz}, identity, {3.2, poleH - 0.5, 3.2});
        L.cones.colors[i] = coneCol;
        L.pools.matrices[i] = composeD({hx, 0.06, hz}, identity, {8, 1, 8});
        L.pools.colors[i] = poolCol;
      }
    }
  }

  // Stadium floodlights on every circuit: lattice masts rising from the ground below, lamp banks
  // aimed at the road, wide volumetric cones and big light pools. Odd checkpoints only, so they
  // never collide with the (even) lamp posts.
  const int floodEvery = 2 * std::max(3, int(jsRound(track.checkpoints.size() / 24.0)));
  const std::vector<LampPost> floods = findLampPosts(track, floodEvery, 16, 1);
  if (!floods.empty()) {
    L.hasFloods = true;
    const double mastH = 26;
    const glm::vec3 floodCol = lerpColor(hexColor(0xfff1dc), glow, 0.15f);
    L.bulbColor = floodCol * 6.0f;
    const size_t n = floods.size();
    L.masts = InstanceData(n), L.panels = InstanceData(n), L.bulbs = InstanceData(n * 8);
    L.fpools = InstanceData(n), L.fcones = InstanceData(n * 3);
    const glm::vec3 coneCol = floodCol * (isNight ? 0.42f : 0.2f);
    const glm::vec3 poolCol = floodCol * (isNight ? 0.75f : 0.25f);
    for (size_t i = 0; i < n; i++) {
      const LampPost& f = floods[i];
      const glm::dvec3 target(f.x + f.dirX * f.reach, 0, f.z + f.dirZ * f.reach);
      L.masts.matrices[i] = composeD({f.x, (mastH + floorY) / 2, f.z}, identity, glm::dvec3(1));
      // head.lookAt(target): +Z of the panel faces the road (Object3D.lookAt for non-cameras).
      const glm::dvec3 headPos(f.x, mastH + 1.6, f.z);
      glm::dvec3 zAxis = target - headPos;
      zAxis = glm::length(zAxis) == 0 ? glm::dvec3(0, 0, 1) : glm::normalize(zAxis);
      glm::dvec3 xAxis = glm::cross(glm::dvec3(0, 1, 0), zAxis);
      if (glm::length(xAxis) == 0) {
        zAxis.z += 0.0001;
        zAxis = glm::normalize(zAxis);
        xAxis = glm::cross(glm::dvec3(0, 1, 0), zAxis);
      }
      xAxis = glm::normalize(xAxis);
      const glm::dvec3 yAxis = glm::cross(zAxis, xAxis);
      glm::dmat4 head(1.0);
      head[0] = glm::dvec4(xAxis, 0);
      head[1] = glm::dvec4(yAxis, 0);
      head[2] = glm::dvec4(zAxis, 0);
      head[3] = glm::dvec4(headPos, 1);
      L.panels.matrices[i] = glm::mat4(head);
      for (int b = 0; b < 8; b++) {
        glm::dmat4 local(1.0);
        local[3] = glm::dvec4(((b % 4) - 1.5) * 1.45, b < 4 ? 0.7 : -0.7, 0.42, 1);
        L.bulbs.matrices[i * 8 + b] = glm::mat4(head * local);
      }
      const glm::dvec3 side = xAxis;  // (1, 0, 0) by head.quaternion
      for (int c = 0; c < 3; c++) {
        const glm::dvec3 apex = glm::dvec3(head * glm::dvec4((c - 1) * 2.0, 0, 0.6, 1));
        glm::dvec3 aim = target + side * double((c - 1) * 5) - apex;
        const double len = glm::length(aim);
        aim /= len;
        const glm::dquat q = setFromUnitVectors(down, aim);
        L.fcones.matrices[i * 3 + c] = composeD(apex, q, {7, len, 7});
        L.fcones.colors[i * 3 + c] = coneCol;
      }
      L.fpools.matrices[i] = composeD({target.x, 0.05, target.z}, identity, {30, 1, 30});
      L.fpools.colors[i] = poolCol;
      L.floodlights.push_back({glm::vec3(headPos), glm::vec3(target)});
    }
  }

  if ((theme.style == VenueStyle::city || theme.style == VenueStyle::port) && !glowItems.empty()) {
    L.hasSearchlights = true;
    const size_t n = std::min<size_t>(14, glowItems.size());
    for (size_t i = 0; i < n; i++) {
      const LandmarkPlacement& p = *glowItems[size_t(std::floor(rand() * glowItems.size()))];
      VenueLayout::Sweep s;
      s.x = p.x;
      s.y = p.y + p.sy * 0.5;
      s.z = p.z;
      s.phase = rand() * PI * 2;
      s.speed = 0.25 + rand() * 0.45;
      s.tilt = 0.25 + rand() * 0.35;
      L.sweeps.push_back(s);
    }
    L.searchlights = InstanceData(n);
    const glm::vec3 col = lerpColor(glow, glm::vec3(1.0f), 0.6f) * 0.28f;
    for (size_t i = 0; i < n; i++) L.searchlights.colors[i] = col;
  }

  if (theme.style == VenueStyle::silence || theme.style == VenueStyle::fire) {
    L.hasStaticBeams = true;
    const bool isFire = theme.style == VenueStyle::fire;
    const int n = isFire ? 34 : 14;
    L.staticBeams = InstanceData(n);
    const glm::vec3 col = isFire ? glm::vec3(1.0f, 0.32f, 0.06f) * 0.9f : glow * 0.35f;
    int placed = 0;
    for (int attempt = 0; attempt < n * 20 && placed < n; attempt++) {
      const double wx = centerX + (rand() - 0.5) * spanX * 1.6;
      const double wz = centerZ + (rand() - 0.5) * spanZ * 1.6;
      if (isNearTrack(wx, wz, 4)) continue;
      const double r = isFire ? 5 + rand() * 9 : 7 + rand() * 5;
      const double h = isFire ? 45 + rand() * 75 : 420;
      L.staticBeams.matrices[placed] = composeD({wx, floorY, wz}, flipUp, {r, h, r});
      L.staticBeams.colors[placed] = col;
      placed++;
    }
    L.staticBeams.count = uint32_t(placed);
  }

  L.motion.emplace(theme, L.foundations, [&rand] { return rand(); });

  const glm::vec3 skyColor = hexColor(theme.sky);
  const glm::vec3 fog = hexColor(theme.fog);
  const AtmosphereScalars s = atmosphereOf(theme.style);
  VenueAtmosphere& a = L.atmosphere;
  a.fogDensity = s.fogDensity, a.heightFog = s.heightFog, a.heightFalloff = s.heightFalloff;
  a.sunElevation = s.sunElevation, a.sunIntensity = s.sunIntensity, a.godRays = s.godRays;
  a.sunDisc = s.sunDisc, a.haze = s.haze, a.bloom = s.bloom;
  a.skyTop = skyColor * (isNight ? 0.45f : 0.6f);
  a.skyHorizon = isNight ? fog : fog * 1.15f;
  a.fogColor = fog;
  a.heightFogColor = theme.style == VenueStyle::fire ? hexColor(0xff5a1a) * 0.3f
                     : isNight                       ? lerpColor(fog, glow, 0.12f)
                                                     : fog;
  a.groundFog = groundFogOf(theme.style);
  a.groundFogColor = theme.style == VenueStyle::fire ? glm::vec3(0.28f, 0.08f, 0.03f)
                     : isNight ? lerpColor(hexColor(theme.ambient), fog, 0.25f) * 0.75f + glow * 0.11f
                     : theme.style == VenueStyle::wind ? hexColor(0x9ec8d8) * 0.74f
                                                       : lerpColor(fog, hexColor(theme.sun), 0.12f) * 0.72f;
  a.volumeHaze = isNight ? 0.024f : 0.009f;
  a.windyFog = theme.style == VenueStyle::wind;

  if (theme.style == VenueStyle::city && track.meta.variant == 0) {
    // Mute City I is in daylight. Reserve bloom for the lamps and jets.
    a.heightFog = 0.006f;
    a.bloom = 0.23f;
    a.sunIntensity = 0.22f;
    a.godRays = 0.18f;
  }

  L.skyColor = skyColor;
  L.fogColor = fog;
  L.sunColor = hexColor(theme.sun);
  L.ambientColor = hexColor(theme.ambient);
  L.groundColor = theme.style == VenueStyle::fire ? glow * 0.8f : hexColor(theme.floorAccent);
  L.glowColor = glow;
  L.floodIntensity = isNight ? 750 : 300;
  return L;
}

void VenueLayout::update(double timeSec, double x, double z) {
  horizonTime = float(timeSec);
  for (BeamMaterial* m : {&coneMat, &fconeMat, &searchMat, &staticMat}) m->uTime = float(timeSec);
  if (!isNight) skyOffsetX = 130 * std::sin(timeSec * 0.04);
  motion->update(timeSec, x, z);
  if (style == VenueStyle::ocean) {
    floorUvOffset.x = std::fmod(timeSec * 0.04, 1.0);
    floorUvOffset.y = std::sin(timeSec * 0.5) * 0.03;
  } else if (style == VenueStyle::fire) {
    floorUvOffset.x = std::fmod(timeSec * 0.012, 1.0);
    floorEmissiveIntensity = float(2.6 + std::sin(timeSec * 2.1) * 0.5 + std::sin(timeSec * 7.3) * 0.2);
    glowMatColor = glm::vec3(floorEmissiveIntensity / 2.6f);
    if (hasStaticBeams)
      staticMat.uIntensity = float(0.8 + std::sin(timeSec * 5.1) * 0.12 + std::sin(timeSec * 13.7) * 0.08);
  } else if (urban) {
    const double pulse = 0.78 + std::sin(timeSec * 2.5) * 0.22;
    glowMatColor = glm::vec3(float(pulse));
    if (hasStaticBeams) staticMat.uIntensity = float(0.7 + std::sin(timeSec * 0.9) * 0.3);
  }
  if (hasSearchlights) {
    const glm::dvec3 sweepScale(9, 420, 9);
    for (size_t i = 0; i < sweeps.size(); i++) {
      const Sweep& s = sweeps[i];
      const double a = s.phase + timeSec * s.speed;
      const double tilt = s.tilt + std::sin(timeSec * 0.31 + s.phase) * 0.12;
      const glm::dvec3 sweepDir(std::sin(tilt) * std::cos(a), std::cos(tilt), std::sin(tilt) * std::sin(a));
      const glm::dquat q = setFromUnitVectors(glm::dvec3(0, -1, 0), sweepDir);
      searchlights.matrices[i] = composeD({s.x, s.y, s.z}, q, sweepScale);
    }
  }
}

glm::vec3 VenueLayout::horizonCenter(const glm::vec3& camera) const {
  // Let a little camera travel through for parallax while staying inside the far plane.
  const glm::vec3 center = glm::mix(camera, horizonAnchor, 0.08f);
  return {center.x, 0, center.z};
}

HorizonBeam VenueLayout::skullBeam(const glm::vec3& camera) const {
  if (!skullEye) return {};
  const glm::vec3 inward = -glm::normalize(glm::vec3(skullEye->x, 0, skullEye->z));
  const glm::vec3 up(0, 1, 0);
  const glm::vec3 right = glm::cross(up, inward);
  const float sweep = 0.52f + 0.84f * std::sin(horizonTime * 0.43f);
  // Project from inside the socket, tilted forward to clear the overhanging brow.
  return {horizonCenter(camera) + *skullEye + 10.0f * inward,
          glm::normalize(up + 0.56f * inward + sweep * right)};
}

// --- GPU side ------------------------------------------------------------------------------------

namespace {
SDL_GPUSampler* pixelSampler(gfx::Device& dev, bool repeat) {
  // three: magFilter Nearest, minFilter LinearMipmapLinear (pixelTexture), mipmaps generated.
  SDL_GPUSamplerCreateInfo info{};
  info.mag_filter = SDL_GPU_FILTER_NEAREST;
  info.min_filter = SDL_GPU_FILTER_LINEAR;
  info.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_LINEAR;
  info.address_mode_u = info.address_mode_v = info.address_mode_w =
      repeat ? SDL_GPU_SAMPLERADDRESSMODE_REPEAT : SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
  info.min_lod = 0;
  info.max_lod = 1000;
  return SDL_CreateGPUSampler(dev.gpu, &info);
}

std::optional<gfx::InstancedMesh> makeInstanced(gfx::Device& dev, const gfx::Geometry& geo, const InstanceData& d) {
  std::optional<gfx::InstancedMesh> m;
  m.emplace(dev, geo, uint32_t(d.matrices.size()));
  for (size_t i = 0; i < d.matrices.size(); i++) {
    m->setMatrixAt(uint32_t(i), d.matrices[i]);
    m->setColorAt(uint32_t(i), d.colors[i]);
  }
  m->count = d.count;
  m->upload();
  return m;
}
}  // namespace

VenueEnvironment::VenueEnvironment(gfx::Device& dev, VenueLayout layout) : VenueLayout(std::move(layout)), dev_(&dev) {
  using namespace gfx;
  pixelRepeat_ = pixelSampler(dev, true);
  pixelClamp_ = pixelSampler(dev, false);
  beams_ = LightBeamRenderer(dev);

  floorTex_ = Texture::rgba8(dev, 8, 8, floorPixels.data(), true, false, true);
  floorMat_.map = &floorTex_;
  floorMat_.mapSampler = pixelRepeat_;
  floorMat_.roughness = floorRoughness;
  floorMat_.metalness = floorMetalness;
  if (style == VenueStyle::fire) {
    // CanvasTexture: flipY, Nearest min/mag filters.
    crustTex_ = Texture::rgba8(dev, 64, 64, lavaCrustPixels.data(), true, true, false);
    lavaGlowTex_ = Texture::rgba8(dev, 64, 64, lavaGlowPixels.data(), true, true, false);
    floorMat_.map = &crustTex_;
    floorMat_.emissiveMap = &lavaGlowTex_;
    floorMat_.emissive = glm::vec3(1.0f);
    floorMat_.emissiveIntensity = floorEmissiveIntensity;
    floorMat_.mapSampler = dev.sampler(Filter::nearest, Wrap::repeat);
  }
  floorGeo_ = planeGeometry(3600, 3600).rotateX(float(-PI / 2)).translate(float(centerX), float(floorY), float(centerZ));
  {
    Geometry g = floorGeo_;
    for (glm::vec2& uv : g.uvs) uv = uv * 90.0f;  // floorTex.repeat.set(90, 90)
    floor_ = Mesh(dev, g);
  }

  const Geometry boxGeo = boxGeometry(1, 1, 1);
  propMat_.roughness = propRoughness;
  propMat_.metalness = propMetalness;
  if (urban) {
    windowsTex_ = Texture::rgba8(dev, 40, 128, windowPixels.data(), true, false, true);
    propMat_.emissiveMap = &windowsTex_;
    propMat_.emissive = hexColor(0xffffff);
    propMat_.emissiveIntensity = propEmissiveIntensity;
    propMat_.mapSampler = pixelClamp_;
  }
  glowMat_.color = glowMatColor;
  props_ = makeInstanced(dev, boxGeo, props);
  trimMat_.roughness = urban ? 0.48f : 0.81f;
  trimMat_.metalness = urban || style == VenueStyle::wind ? 0.32f : 0.05f;
  // Pixel-sized changes of material on the broad faces. Mips keep distant
  // cladding and veins from shimmering at speed.
  const auto cladding = pixelTexture(32, 32, [&](int x, int y) {
    const unsigned grain = unsigned(x * 13 + y * 17 + (x ^ y) * 7) % 17;
    unsigned value;
    if (urban || style == VenueStyle::wind) {
      value = (x % 8 == 0 || y % 16 == 0) ? 161 : (x % 8 == 1 || y % 16 == 1) ? 255 : 220 + grain;
    } else if (style == VenueStyle::ice) {
      value = 205 + ((x + y / 6) / 3 * 23) % 35 + grain;
    } else {
      const int layer = y + int(1.7 * std::sin(x * 0.3 + y * 0.13));
      value = 185 + (layer * 17 + x / 7) % 53 + grain;
    }
    return value * 0x010101u;
  });
  claddingTex_ = Texture::rgba8(dev, 32, 32, cladding.data(), true, false, true);
  trimMat_.map = &claddingTex_;
  trimMat_.mapSampler = pixelClamp_;
  if (style == VenueStyle::fire) {
    trimMat_.emissiveMap = &lavaGlowTex_;
    trimMat_.emissive = hexColor(0xff6a22);
  }
  trim_ = makeInstanced(dev, boxGeo, trim);
  glowCaps_ = makeInstanced(dev, boxGeo, glowCaps);

  if (!horizon.positions.empty()) {
    horizon_.emplace(dev, horizon);
    horizon = {};  // the static mesh is never re-uploaded
  } else {
    skyMat_.color = skyMatColor;
    skyMat_.transparent = true;
    skyMat_.opacity = skyMatOpacity;
    skyMat_.depthWrite = false;
    sky_ = makeInstanced(dev, boxGeo, sky);
  }

  const Geometry beamGeo = createBeamGeometry();
  const Geometry poolGeo = planeGeometry(1, 1).rotateX(float(-PI / 2));
  if (hasLamps) {
    const double poleH = 10, reach = 3.4;
    poleMat_.color = hexColor(0x2b3140);
    poleMat_.roughness = 0.35f;
    poleMat_.metalness = 0.85f;
    headMat_.color = lampHeadColor;
    poles_ = makeInstanced(dev, boxGeometry(0.5f, float(poleH + 8), 0.5f), poles);
    arms_ = makeInstanced(dev, boxGeometry(0.4f, 0.4f, float(reach + 0.4)), arms);
    heads_ = makeInstanced(dev, boxGeometry(1.4f, 0.45f, 1.0f), heads);
    pools_ = makeInstanced(dev, poolGeo, pools);
    cones_ = makeInstanced(dev, beamGeo, cones);
  }
  if (hasFloods) {
    const double mastH = 26;
    mastMat_.color = hexColor(0x3a4152);
    mastMat_.roughness = 0.45f;
    mastMat_.metalness = 0.8f;
    bulbMat_.color = bulbColor;
    masts_ = makeInstanced(dev, boxGeometry(1.1f, float(mastH - floorY), 1.1f), masts);
    panels_ = makeInstanced(dev, boxGeometry(6.4f, 3.2f, 0.7f), panels);
    bulbs_ = makeInstanced(dev, boxGeometry(1.15f, 1.15f, 0.3f), bulbs);
    fpools_ = makeInstanced(dev, poolGeo, fpools);
    fcones_ = makeInstanced(dev, beamGeo, fcones);
  }
  if (hasSearchlights) searchlights_ = makeInstanced(dev, beamGeo, searchlights);
  if (hasStaticBeams) staticBeams_ = makeInstanced(dev, beamGeo, staticBeams);

  motion_.emplace(dev, boxGeo, uint32_t(motion->matrices.size()));
  motion_->count = 0;
}

VenueEnvironment::~VenueEnvironment() {
  if (pixelRepeat_) SDL_ReleaseGPUSampler(dev_->gpu, pixelRepeat_);
  if (pixelClamp_) SDL_ReleaseGPUSampler(dev_->gpu, pixelClamp_);
}

void VenueEnvironment::uploadFloorUvs() {
  // uv' = uv * repeat + offset (Texture.updateMatrix with rotation 0, center 0).
  gfx::Geometry g = floorGeo_;
  for (glm::vec2& uv : g.uvs) uv = glm::vec2(glm::dvec2(uv) * 90.0 + floorUvOffset);
  floor_.update(g);
  uploadedUvOffset_ = floorUvOffset;
}

void VenueEnvironment::update(double timeSec, double x, double z) {
  VenueLayout::update(timeSec, x, z);
  if (floorUvOffset != uploadedUvOffset_) uploadFloorUvs();
  floorMat_.emissiveIntensity = floorEmissiveIntensity;
  if (style == VenueStyle::fire) trimMat_.emissiveIntensity = 0.28f * floorEmissiveIntensity;
  glowMat_.color = glowMatColor;
  for (uint32_t i = 0; i < motion->count; i++) motion_->setMatrixAt(i, motion->matrices[i]);
  if (motion->colorsDirty)
    for (uint32_t i = 0; i < motion->count; i++) motion_->setColorAt(i, motion->colors[i]);
  motion_->count = motion->count;
  motion_->upload();
  if (searchlights_) {
    for (size_t i = 0; i < sweeps.size(); i++) searchlights_->setMatrixAt(uint32_t(i), searchlights.matrices[i]);
    searchlights_->upload();
  }
}

void VenueEnvironment::drawShadowCasters(gfx::Pass& pass, const gfx::RenderTarget& target,
                                         gfx::MeshRenderer& renderer) {
  for (auto* m : {&poles_, &arms_, &masts_, &panels_})
    if (*m) renderer.drawDepth(pass, target, **m, glm::mat4(1.0f));
}

void VenueEnvironment::drawOpaque(gfx::Pass& pass, const gfx::RenderTarget& target, gfx::MeshRenderer& renderer,
                                  const gfx::Camera& camera) {
  const glm::mat4 I(1.0f);
  renderer.draw(pass, target, floor_, I, floorMat_);
  renderer.draw(pass, target, *props_, I, propMat_);
  if (trim.count) renderer.draw(pass, target, *trim_, I, trimMat_);
  if (glowCaps.count > 0) renderer.draw(pass, target, *glowCaps_, I, glowMat_);
  if (poles_) {
    renderer.draw(pass, target, *poles_, I, poleMat_);
    renderer.draw(pass, target, *arms_, I, poleMat_);
    renderer.draw(pass, target, *heads_, I, headMat_);
  }
  if (masts_) {
    renderer.draw(pass, target, *masts_, I, mastMat_);
    renderer.draw(pass, target, *panels_, I, mastMat_);
    renderer.draw(pass, target, *bulbs_, I, bulbMat_);
  }
  renderer.draw(pass, target, *motion_, I, motionMat_);
  if (horizon_) {
    if (!horizonPipeline_) {
      gfx::PipelineDesc d;
      d.vert = FNERO_SHADER(horizon_vert);
      d.frag = FNERO_SHADER(horizon_frag);
      horizonPipeline_ = gfx::Pipeline(*dev_, d.target(target));
    }
    glm::mat4 model(1.0f);
    model[3] = glm::vec4(horizonCenter(camera.position), 1);
    pass.bind(horizonPipeline_);
    pass.vertexUniforms(2, glm::vec4(horizonTime, 0, 0, 0));
    pass.draw(*horizon_, model);
  }
}

void VenueEnvironment::drawTransparent(gfx::Pass& pass, const gfx::RenderTarget& target,
                                       gfx::MeshRenderer& renderer) {
  // three's transparent list: same depth for all of these, so creation order (sky first).
  if (sky_) {
    glm::mat4 skyModel(1.0f);
    skyModel[3].x = float(skyOffsetX);
    renderer.draw(pass, target, *sky_, skyModel, skyMat_);
  }
  if (pools_) {
    beams_.drawPools(pass, target, *pools_, poolMat);
    beams_.drawBeams(pass, target, *cones_, coneMat);
  }
  if (fpools_) {
    beams_.drawPools(pass, target, *fpools_, floodPoolMat);
    beams_.drawBeams(pass, target, *fcones_, fconeMat);
  }
  if (searchlights_) beams_.drawBeams(pass, target, *searchlights_, searchMat);
  if (staticBeams_) beams_.drawBeams(pass, target, *staticBeams_, staticMat);
}

std::unique_ptr<VenueEnvironment> buildVenueEnvironment(gfx::Device& dev, const DecodedTrack& track) {
  return std::make_unique<VenueEnvironment>(dev, buildVenueLayout(track));
}

}  // namespace fnero
