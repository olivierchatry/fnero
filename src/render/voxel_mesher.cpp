#include "render/voxel_mesher.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <glm/gtc/packing.hpp>
#include <map>
#include <stdexcept>
#include <unordered_set>

#include "engine/fzero_physics.h"
#include "gfx/device.h"
#include "gfx/math.h"
#include "rom/js_math.h"

namespace fnero {

namespace {

constexpr double PI = 3.141592653589793;

struct MeshAccumulator {
  std::vector<float> positions;
  std::vector<float> normals;
  std::vector<float> colors;
  std::vector<float> uvs;  // Task 12: deck texture coordinates
  std::vector<uint32_t> indices;
};

// Corner i of the quad samples the deck texture at uv[i] (Task 12).
using QuadUvs = std::array<std::array<double, 2>, 4>;

void pushQuad(MeshAccumulator& acc, double x0, double y0, double z0, double x1, double y1, double z1, double x2,
              double y2, double z2, double x3, double y3, double z3, double nx, double ny, double nz, double r,
              double g, double b, const QuadUvs& uv) {
  const uint32_t base = uint32_t(acc.positions.size() / 3);
  acc.positions.insert(acc.positions.end(), {float(x0), float(y0), float(z0), float(x1), float(y1), float(z1),
                                             float(x2), float(y2), float(z2), float(x3), float(y3), float(z3)});
  for (int i = 0; i < 4; i++) acc.normals.insert(acc.normals.end(), {float(nx), float(ny), float(nz)});
  for (int i = 0; i < 4; i++) acc.colors.insert(acc.colors.end(), {float(r), float(g), float(b)});
  for (int i = 0; i < 4; i++) acc.uvs.insert(acc.uvs.end(), {float(uv[i][0]), float(uv[i][1])});
  acc.indices.insert(acc.indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
}

std::shared_ptr<const gfx::Geometry> buildBufferGeometry(const MeshAccumulator& acc) {
  auto geo = std::make_shared<gfx::Geometry>();
  const size_t n = acc.positions.size() / 3;
  geo->positions.resize(n);
  geo->normals.resize(n);
  geo->colors.resize(n);
  geo->uvs.resize(n);
  for (size_t i = 0; i < n; i++) {
    geo->positions[i] = {acc.positions[i * 3], acc.positions[i * 3 + 1], acc.positions[i * 3 + 2]};
    geo->normals[i] = {acc.normals[i * 3], acc.normals[i * 3 + 1], acc.normals[i * 3 + 2]};
    geo->colors[i] = {acc.colors[i * 3], acc.colors[i * 3 + 1], acc.colors[i * 3 + 2], 1.0f};
    geo->uvs[i] = {acc.uvs[i * 2], acc.uvs[i * 2 + 1]};
  }
  geo->indices = acc.indices;
  return geo;
}

/** Deterministic spatial hash for bumpy rough/dirt voxel height variation. */
double hash2d(double x, double y) {
  int32_t n = toInt32(x * 374761393 + y * 668265263);
  n = toInt32(double(n ^ (n >> 13)) * 1274126177);
  return double(uint32_t(n ^ (n >> 16))) / 4294967295;
}

// Uint8Array element store (ToUint8).
uint8_t toUint8(double v) { return uint8_t(toInt32(v) & 255); }

glm::mat4 translation(double x, double y, double z) {
  glm::dmat4 m(1.0);
  m[3] = {x, y, z, 1};
  return glm::mat4(m);
}

std::shared_ptr<gfx::StandardMaterial> standard(uint32_t color, float roughness, float metalness) {
  auto m = std::make_shared<gfx::StandardMaterial>();
  m->color = gfx::hexColor(color);
  m->roughness = roughness;
  m->metalness = metalness;
  return m;
}

std::shared_ptr<const gfx::Geometry> box(float w, float h, float d) {
  return std::make_shared<const gfx::Geometry>(gfx::boxGeometry(w, h, d));
}

void addMesh(BuiltVoxelTrack& built, std::shared_ptr<const gfx::Geometry> geo,
             std::shared_ptr<gfx::StandardMaterial> mat, const glm::mat4& matrixWorld, bool castShadow = false,
             int32_t mine = -1) {
  TrackMesh mesh;
  mesh.geometry = std::move(geo);
  mesh.material = std::move(mat);
  mesh.matrixWorld = matrixWorld;
  mesh.castShadow = castShadow;
  mesh.mine = mine;
  built.meshes.push_back(std::move(mesh));
}

struct MineParts {
  std::shared_ptr<const gfx::Geometry> bodyGeo, coreGeo, spikeGeo;
  std::shared_ptr<gfx::StandardMaterial> bodyMat, coreMat, spikeMat;
};

// createVoxelMineProp(): a group at (wx, 0.05, wz). The TS builds fresh geometries and materials per
// mine; they are identical and never animated, so the props share one set here.
void createVoxelMineProp(BuiltVoxelTrack& built, const MineParts& parts, double wx, double wz, int32_t mine) {
  const double gy = 0.05;
  addMesh(built, parts.bodyGeo, parts.bodyMat, translation(wx, gy + 0.28, wz), false, mine);
  addMesh(built, parts.coreGeo, parts.coreMat, translation(wx, gy + 0.72, wz), false, mine);
  for (const auto& [sx, sz] : std::array<std::array<double, 2>, 4>{{{-0.65, -0.65}, {0.65, -0.65}, {-0.65, 0.65}, {0.65, 0.65}}})
    addMesh(built, parts.spikeGeo, parts.spikeMat, translation(wx + sx, gy + 0.55, wz + sz), false, mine);
}

void addSupportPylons(const DecodedTrack& track, BuiltVoxelTrack& built) {
  const std::vector<Checkpoint>& cps = track.checkpoints;
  std::vector<std::array<double, 2>> positions;
  for (size_t i = 0; i < cps.size(); i += 2) positions.push_back({cps[i].x * WORLD_SCALE, cps[i].y * WORLD_SCALE});
  if (positions.empty()) return;

  auto pylonGeo = box(6.0f, 56.0f, 6.0f);
  auto pylonMat = standard(0x262c3a, 0.6f, 0.7f);
  auto capGeo = box(10.0f, 2.5f, 10.0f);
  auto capMat = standard(0x3b4459, 0.7f, 0.4f);

  TrackMesh instPylons, instCaps;
  instPylons.geometry = pylonGeo;
  instPylons.material = pylonMat;
  instCaps.geometry = capGeo;
  instCaps.material = capMat;
  for (const auto& [wx, wz] : positions) {
    instPylons.instances.push_back(translation(wx, -30.2, wz));
    instCaps.instances.push_back(translation(wx, -3.4, wz));
  }
  built.meshes.push_back(std::move(instPylons));
  built.meshes.push_back(std::move(instCaps));
}

std::vector<std::shared_ptr<gfx::StandardMaterial>> addStartFinishGantry(const DecodedTrack& track,
                                                                         BuiltVoxelTrack& built) {
  // Measure actual road width vertically (along Y / Z) at startX so the gantry hugs both guardrails!
  const int32_t startTx = (track.startX >> 3) & 1023;
  const int32_t startTy = (track.startY >> 3) & 511;

  int32_t topTy = startTy;
  int32_t botTy = startTy;
  while (topTy > 0 && isTrackSurface(classifyTile(track.tiles[(topTy - 1) * 1024 + startTx]))) topTy--;
  while (botTy < 511 && isTrackSurface(classifyTile(track.tiles[(botTy + 1) * 1024 + startTx]))) botTy++;

  const double wx = track.startX * WORLD_SCALE;
  const double zNorth = (topTy + 0.5) * TILE_WORLD_SIZE;
  const double zSouth = (botTy + 0.5) * TILE_WORLD_SIZE;
  const double zCenter = (zNorth + zSouth) * 0.5;
  const double span = std::max(24.0, zSouth - zNorth + 2);
  const double gantryH = 18;
  // The gantry group sits at (wx, 0, zCenter); children are placed relative to it.
  auto at = [&](double x, double y, double z) { return translation(wx + x, y, zCenter + z); };

  auto steelMat = standard(0xd8e0ec, 0.4f, 0.55f);
  auto darkMat = standard(0x1c2230, 0.65f, 0.45f);
  auto accentMat = standard(0x00d8ff, 1, 0);
  accentMat->emissive = gfx::hexColor(0x00aaff);
  accentMat->emissiveIntensity = 0.85f;

  // Twin voxel towers on north & south sides
  auto towerGeo = box(3.2f, float(gantryH), 3.2f);
  auto stripGeo = box(3.5f, float(gantryH - 3), 0.8f);
  for (const int side : {-1, 1}) {
    addMesh(built, towerGeo, steelMat, at(0, gantryH / 2, side * (span / 2)), true);
    addMesh(built, stripGeo, accentMat, at(0, gantryH / 2, side * (span / 2)));
  }

  // Overhead truss beam
  addMesh(built, box(4.2f, 4.0f, float(span + 4)), darkMat, at(0, gantryH - 1.5, 0), true);

  // Checkered voxel banner blocks along top beam facing oncoming racers (-X side)
  // Task 12: the banner is voxel-built, so its checks shrink with the voxels: each 2.0 x 1.4 block of
  // the TS becomes 2 x 2 checks over the same banner, drawn as two instanced meshes.
  auto chkGeo = box(0.6f, 0.7f, 1.0f);
  auto whiteMat = standard(0xf4f7ff, 0.35f, 0);
  auto blackMat = standard(0x111520, 0.6f, 0);
  TrackMesh whites, blacks;
  whites.geometry = blacks.geometry = chkGeo;
  whites.material = whiteMat;
  blacks.material = blackMat;
  const int numChecks = int(std::floor(span / 2.2));
  for (int i = 0; i < numChecks; i++) {
    const double zPos = -span / 2 + 1.5 + i * 2.2;
    for (int row = 0; row < 2; row++) {
      for (int a = 0; a < 2; a++) {
        for (int b = 0; b < 2; b++) {
          TrackMesh& checks = (2 * i + a + 2 * row + b) % 2 == 0 ? whites : blacks;
          checks.instances.push_back(at(-2.2, gantryH - 2.3 + row * 1.45 + (b - 0.5) * 0.725, zPos + (a - 0.5) * 1.1));
        }
      }
    }
  }
  for (TrackMesh* checks : {&whites, &blacks})
    if (!checks->instances.empty()) built.meshes.push_back(std::move(*checks));

  // 4 Countdown Voxel Signal Lights mounted beneath the gantry facing players (-X)
  auto lightGeo = box(1.1f, 1.8f, 1.8f);
  std::vector<std::shared_ptr<gfx::StandardMaterial>> countdownLights;
  for (int i = 0; i < 4; i++) {
    auto lMat = standard(0x333844, 0.25f, 0);
    lMat->emissive = gfx::hexColor(0x000000);
    lMat->emissiveIntensity = 0;
    countdownLights.push_back(lMat);
    addMesh(built, lightGeo, lMat, at(-2.2, gantryH - 4.6, (i - 1.5) * 3.6));
  }
  return countdownLights;
}

}  // namespace

BuiltVoxelTrack buildVoxelTrack(const DecodedTrack& track) {
  BuiltVoxelTrack built;

  // Task 12: one voxel per SNES pixel. The fine grid covers the bounds at N x N voxels per tile but
  // only stores the track tiles (a slot of N * N cells each); every other tile is empty.
  constexpr int32_t N = TRACK_VOXELS_PER_TILE;
  constexpr int32_t NN = N * N;
  const auto [minTx, maxTx, minTy, maxTy] = track.bounds;
  const int32_t tilesW = maxTx - minTx + 1, tilesH = maxTy - minTy + 1;
  const int32_t gridW = tilesW * N, gridH = tilesH * N;
  std::vector<int32_t> slotOf(size_t(tilesW) * tilesH, -1);
  std::vector<int32_t> slotTile;  // (ty * 1024 + tx) per slot
  for (int32_t ty = minTy; ty <= maxTy; ty++)
    for (int32_t tx = minTx; tx <= maxTx; tx++)
      if (isTrackSurface(classifyTile(track.tiles[ty * 1024 + tx]))) {
        slotOf[size_t(ty - minTy) * tilesW + (tx - minTx)] = int32_t(slotTile.size());
        slotTile.push_back(ty * 1024 + tx);
      }
  const size_t totalCells = slotTile.size() * NN;
  // Cell index of fine voxel (fx, fz), or -1 outside the track.
  const auto cellAt = [&](int32_t fx, int32_t fz) -> int64_t {
    if (fx < 0 || fx >= gridW || fz < 0 || fz >= gridH) return -1;
    const int32_t slot = slotOf[size_t(fz / N) * tilesW + fx / N];
    return slot < 0 ? -1 : int64_t(slot) * NN + (fz % N) * N + fx % N;
  };

  // Per fine voxel: top and bottom heights, material bucket (0 = empty, 1 = matte track, 2 = glossy
  // ice, 3 = dash glow, 4 = pit glow, 5 = rail glow) and the shape masks below.
  std::vector<float> topY(totalCells), botY(totalCells);
  std::vector<uint8_t> solid(totalCells);
  std::vector<uint8_t> dome(totalCells);  // raised rail-light pixel: distance to its outline
  std::vector<float> rampFrac(totalCells);

  // Track which mine clusters we've already spawned a 3D mine prop for
  std::unordered_set<int32_t> mineClusterSeen;
  const MineParts mineParts{
      box(1.5f, 0.55f, 1.5f), box(0.75f, 0.45f, 0.75f), box(0.32f, 0.35f, 0.32f),
      standard(0x3b404d, 0.5f, 0.65f),
      [] {
        auto m = standard(0xff2233, 0.25f, 0);
        m->emissive = gfx::hexColor(0xff1122);
        m->emissiveIntensity = 1.4f;
        return m;
      }(),
      standard(0xccd3e0, 0.3f, 0.7f)};

  auto tileAt = [&](int32_t i) { return classifyTile(track.tiles[size_t(i)]); };
  // TS reads undefined past the tileset: palette[NaN] is falsy, the quadrant falls back.
  const auto palIndex = [&](int32_t tileId, int32_t px, int32_t py) -> int32_t {
    const size_t pixel = size_t(tileId) * 64 + size_t(py) * 8 + size_t(px);
    return pixel < track.tilesetPixels.size() ? track.tilesetPixels[pixel] & 0x7f : -1;
  };
  // The plain tiles' main colour: the road, the inner and the outer rail backgrounds. Every other
  // colour on a rail or rail-side road tile belongs to the guardrail lights drawn over them.
  const auto mainColor = [&](int32_t tileId) {
    std::array<int32_t, 128> count{};
    for (int i = 0; i < 64; i++) {
      const int32_t p = palIndex(tileId, i % 8, i / 8);
      if (p >= 0) count[size_t(p)]++;
    }
    return int32_t(std::max_element(count.begin(), count.end()) - count.begin());
  };
  const std::array<int32_t, 3> background{mainColor(0x9a), mainColor(0x9e), mainColor(0x69)};
  const auto lightTile = [](int32_t tileId) { return tileId < 0x69 || (tileId > 0x69 && tileId < 0x99); };

  // 1. Populate the fine voxel field from the ROM tilemap: the TS profile per tile, refined per pixel.
  for (size_t slot = 0; slot < slotTile.size(); slot++) {
    const int32_t tx = slotTile[slot] & 1023, ty = slotTile[slot] >> 10;
    const int32_t rowOff = ty * 1024;
    const int32_t tileId = track.tiles[rowOff + tx];
    const SurfaceType surface = classifyTile(tileId);

    // Compute jump ramp directional slope if this is a jump plate
    double rampDirX = 0;
    double rampDirY = 0;
    if (surface == SurfaceType::jump) {
      const NearestCheckpoint cp = findNearestCheckpoint(track.checkpoints, tx * 8 + 4, ty * 8 + 4, 0);
      // Task 12: snapped to the 8 directions. Per voxel, a slightly oblique ramp would slide its step
      // edges across each tile and restart them at the next (bricks); the TS's 2x2 cells hid that.
      // The voxel centres put the ramp's levels exactly on rounding ties: drop the float noise of
      // sin/cos (cos(3 pi / 2) = -1.8e-16) so every row of the ramp rounds alike.
      const double rad = jsRound((cp.tangentAngle / double(0xc000)) * 8) * PI / 4;
      const auto exact = [](double v) { return std::abs(v) < 1e-9 ? 0.0 : v; };
      rampDirX = exact(std::sin(rad));
      rampDirY = exact(-std::cos(rad));
    }

    // Check if neighbor is road (for glowing inner energy rail strip!)
    const bool touchesRoad = surface == SurfaceType::rail_inner &&
                             (tileAt(rowOff + ((tx + 1) & 1023)) == SurfaceType::road ||
                              tileAt(rowOff + ((tx - 1) & 1023)) == SurfaceType::road ||
                              tileAt(((ty + 1) & 511) * 1024 + tx) == SurfaceType::road ||
                              tileAt(((ty - 1) & 511) * 1024 + tx) == SurfaceType::road);
    const double roughH = surface == SurfaceType::rough ? hash2d(tx, ty) : 0;
    const int32_t roughMain = surface == SurfaceType::rough ? mainColor(tileId) : -1;

    for (int32_t sy = 0; sy < N; sy++) {
      for (int32_t sx = 0; sx < N; sx++) {
        const size_t idx = slot * NN + size_t(sy) * N + sx;
        const int32_t pal = palIndex(tileId, sx * 8 / N, sy * 8 / N);
        double yTop = 0.0;
        double yBot = -2.2;
        uint8_t matKind = 1;
        double ramp = 0;

        switch (surface) {
          case SurfaceType::magnet_left:
          case SurfaceType::magnet_right: yTop = -0.04; break;
          case SurfaceType::rail_inner: {
            // The cartridge runs the hull over both contact bands.
            // Keep their stepped profile below the 0.44-unit hover height.
            yTop = 0.18;
            yBot = -2.4;
            // At race speed alternating tiles can appear to travel backwards.
            // Use larger pairs of lights separated by six dark rail sections.
            if (touchesRoad && ((tx + ty) & 7) < 2) matKind = 5;
            break;
          }
          case SurfaceType::rail_outer: {
            yTop = 0.35;
            yBot = -3.0;
            break;
          }
          case SurfaceType::rough: {
            // The TS's tile-aligned 3-level gravel, with the tile art's clods raised one step on it:
            // each 2x2 voxel group mostly (3 of 4) off the tile's main colour. Single pixels are the
            // art's dither, not clods.
            yTop = roughH > 0.68 ? 0.35 : roughH > 0.32 ? 0.12 : -0.05;
            {
              int off = 0;
              for (int32_t q = 0; q < 4; q++) {
                const int32_t p = palIndex(tileId, ((sx & ~1) + (q & 1)) * 8 / N, ((sy & ~1) + (q >> 1)) * 8 / N);
                off += p >= 0 && p != roughMain;
              }
              if (off >= 3) yTop += 0.1;
            }
            break;
          }
          case SurfaceType::slip: {
            yTop = -0.08;
            matKind = 2;  // glossy crystalline ice
            break;
          }
          case SurfaceType::pit: {
            yTop = -0.22;
            matKind = 4;  // glowing neon energy pit lane
            break;
          }
          case SurfaceType::dash: {
            yTop = 0.25;
            matKind = 3;  // glowing chevron boost pad
            break;
          }
          case SurfaceType::jump: {
            // Stepped 3D voxel ramp rising along local track direction: the TS ramp through the
            // centres of its 2x2 cells, stepped per voxel in 4x as many, 4x lower steps.
            const double stepProj = (2.0 * (sx + 0.5) / N - 1) * rampDirX + (2.0 * (sy + 0.5) / N - 1) * rampDirY;
            ramp = std::max(0.0, std::min(1.0, 0.5 + stepProj));
            yTop = 0.35 + jsRound(ramp * 12) * 0.095;
            matKind = 3;  // vivid glowing yellow/orange ramp
            break;
          }
          default:
            break;
        }
        solid[idx] = matKind;
        topY[idx] = float(yTop);
        botY[idx] = float(yBot);
        rampFrac[idx] = float(ramp);
        dome[idx] = lightTile(tileId) && pal >= 0 && std::find(background.begin(), background.end(), pal) == background.end();
      }
    }

    // Spawn 3D Voxel Land Mine prop (deduplicated per 2x2 mine tile cluster)
    if (surface == SurfaceType::mine) {
      const int32_t clusterKey = ((ty >> 1) << 10) | (tx >> 1);
      if (mineClusterSeen.insert(clusterKey).second) {
        const int32_t mine = int32_t(built.mineVisible.size());
        built.mineVisible.push_back(true);
        const double wx = (tx + 0.5) * TILE_WORLD_SIZE;
        const double wz = (ty + 0.5) * TILE_WORLD_SIZE;
        createVoxelMineProp(built, mineParts, wx, wz, mine);
        // Register all tiles in the 2x2 neighborhood so detonation removes this prop cleanly
        for (int32_t dy = -1; dy <= 1; dy++)
          for (int32_t dx = -1; dx <= 1; dx++) built.mineObjects[((ty + dy) & 511) * 1024 + ((tx + dx) & 1023)] = mine;
      }
    }
  }

  // Chessboard distance (capped) of each marked voxel to the nearest unmarked one, in place: marked
  // voxels start at `cap`, the rest at 0. Two raster passes over the track tiles.
  const auto distance = [&](std::vector<uint8_t>& d, uint8_t cap) {
    for (size_t i = 0; i < totalCells; i++) d[i] = d[i] ? cap : 0;
    const auto get = [&](int32_t fx, int32_t fz) -> int32_t {
      const int64_t i = cellAt(fx, fz);
      return i < 0 ? 0 : d[size_t(i)];
    };
    for (const int pass : {0, 1}) {
      const int32_t s = pass ? -1 : 1;
      for (int32_t r = 0; r < gridH; r++) {
        const int32_t fz = pass ? gridH - 1 - r : r;
        for (int32_t c = 0; c < gridW; c++) {
          const int32_t fx = pass ? gridW - 1 - c : c;
          const int64_t i = cellAt(fx, fz);
          if (i < 0) {
            // Skip the rest of an empty tile.
            const int32_t skip = pass ? fx % N : N - 1 - fx % N;
            c += skip;
            continue;
          }
          int32_t v = d[size_t(i)];
          if (!v) continue;
          v = std::min({v, get(fx - s, fz) + 1, get(fx - s, fz - s) + 1, get(fx, fz - s) + 1, get(fx + s, fz - s) + 1});
          d[size_t(i)] = uint8_t(v);
        }
      }
    }
  };

  // Rail lights: the tile art draws each one as a disc of concentric colour rings, the discs often
  // touching. Each becomes a smooth glossy dome (built in 3B). Its centre is where the ring colours
  // read the same in all four directions; its bands are those rings, outward until a colour repeats
  // (the next disc), down to the dark ring and the outline at its foot.
  struct RailLight {
    double x, z;                 // centre, in fine voxels from the bounds' corner
    float foot;                  // deck height under the centre
    bool even;                   // centred on a voxel corner (an even disc) or on a voxel
    std::vector<int32_t> rings;  // palette index of each band, centre first
  };
  std::vector<RailLight> railLights;
  {
    const auto palAt = [&](double x, double z) -> int32_t {
      const int64_t i = cellAt(int32_t(std::floor(x)), int32_t(std::floor(z)));
      if (i < 0 || !dome[size_t(i)]) return -1;
      return palIndex(track.tiles[size_t(slotTile[size_t(i / NN)])], int32_t(i % N) * 8 / N, int32_t(i % NN / N) * 8 / N);
    };
    for (size_t i = 0; i < totalCells; i++) {
      if (!dome[i]) continue;
      const int32_t fx = (slotTile[i / NN] & 1023) * N - minTx * N + int32_t(i % N);
      const int32_t fz = (slotTile[i / NN] >> 10) * N - minTy * N + int32_t(i % NN / N);
      for (const bool even : {true, false}) {
        // Even: the corner at this voxel's top-left; odd: this voxel's centre.
        RailLight light{fx + (even ? 0.0 : 0.5), fz + (even ? 0.0 : 0.5), 0, even, {}};
        for (int32_t k = 0; k < 12; k++) {
          const double o = k + (even ? 0.5 : 0);
          const int32_t c = palAt(light.x + o, light.z);
          if (c < 0 || palAt(light.x - o, light.z) != c || palAt(light.x, light.z + o) != c ||
              palAt(light.x, light.z - o) != c || std::find(light.rings.begin(), light.rings.end(), c) != light.rings.end())
            break;
          light.rings.push_back(c);
        }
        // Round lights only: a few distinct rings, not a symmetric spot in a plain block or a stripe.
        if (light.rings.size() < 5) continue;
        light.foot = topY[i];
        railLights.push_back(std::move(light));
      }
    }
  }

  // Energy lip: the inner rail's voxels touching the driving surface (8-neighbourhood, so the line
  // stays unbroken round the tile staircase) rise into one continuous glowing strip, a clean neon
  // edge that blooms instead of scattered pads. Below the hover height like the light domes.
  std::vector<uint8_t> lip(totalCells);
  for (size_t slot = 0; slot < slotTile.size(); slot++) {
    if (classifyTile(track.tiles[size_t(slotTile[slot])]) != SurfaceType::rail_inner) continue;
    const int32_t tx = slotTile[slot] & 1023, ty = slotTile[slot] >> 10;
    for (int32_t sy = 0; sy < N; sy++)
      for (int32_t sx = 0; sx < N; sx++) {
        const int32_t fx = (tx - minTx) * N + sx, fz = (ty - minTy) * N + sy;
        bool edge = false;
        for (int32_t dz = -1; dz <= 1 && !edge; dz++)
          for (int32_t dx = -1; dx <= 1 && !edge; dx++) {
            const int64_t n = cellAt(fx + dx, fz + dz);
            if (n < 0) continue;
            const SurfaceType ns = classifyTile(track.tiles[size_t(slotTile[size_t(n / NN)])]);
            edge = ns != SurfaceType::rail_inner && ns != SurfaceType::rail_outer;
          }
        if (!edge) continue;
        const size_t idx = slot * NN + size_t(sy) * N + sx;
        lip[idx] = 1;
        solid[idx] = 6;
        topY[idx] = std::max(topY[idx], 0.3f);
      }
  }
  // Behind the lip, a band in the rail colour: the hot core fades out into a coloured glow.
  for (size_t slot = 0; slot < slotTile.size(); slot++) {
    if (classifyTile(track.tiles[size_t(slotTile[slot])]) != SurfaceType::rail_inner) continue;
    const int32_t tx = slotTile[slot] & 1023, ty = slotTile[slot] >> 10;
    for (int32_t sy = 0; sy < N; sy++)
      for (int32_t sx = 0; sx < N; sx++) {
        const size_t idx = slot * NN + size_t(sy) * N + sx;
        if (lip[idx]) continue;
        const int32_t fx = (tx - minTx) * N + sx, fz = (ty - minTy) * N + sy;
        for (int32_t d = 0; d < 9; d++) {
          const int64_t n = cellAt(fx + d % 3 - 1, fz + d / 3 - 1);
          if (n >= 0 && lip[size_t(n)] == 1) {
            solid[idx] = 5;
            break;
          }
        }
      }
  }

  // Deck edges: the outermost two voxels along the void step down, a bevelled rim.
  std::vector<uint8_t> rim(solid);
  distance(rim, 3);
  for (size_t i = 0; i < totalCells; i++)
    if (rim[i] && rim[i] < 3) topY[i] -= float(0.08 * (3 - rim[i]));
  rim = {};

  // 1B. The deck colours: each track tile's 8x8 voxels (the tile's own pixels, tinted per surface as
  // the TS tints its 2x2 quadrant averages; rails and hazard plates keep their designed colours and
  // patterns) become one block of a shared atlas. The deck shader finds a voxel's colour through a
  // per-tile index (BuiltVoxelTrack::deck).
  const auto pack = [](double r, double g, double b) {
    return uint32_t(toUint8(r)) | uint32_t(toUint8(g)) << 8 | uint32_t(toUint8(b)) << 16 | 0xff000000u;
  };
  using Block = std::array<uint32_t, NN>;
  std::vector<Block> blocks;
  std::map<Block, uint16_t> blockIds;
  const auto blockId = [&](const Block& block) {
    const auto [it, added] = blockIds.emplace(block, uint16_t(blocks.size()));
    if (added) blocks.push_back(block);
    return it->second;
  };
  Block voidBlock;
  voidBlock.fill(pack(41, 48, 66));  // the deck-edge colour, for distant edges
  blockId(voidBlock);
  std::vector<uint16_t> tileBlock(size_t(tilesW) * tilesH, 0);

  for (size_t slot = 0; slot < slotTile.size(); slot++) {
    const int32_t tx = slotTile[slot] & 1023, ty = slotTile[slot] >> 10;
    const int32_t tileId = track.tiles[ty * 1024 + tx];
    const SurfaceType surface = classifyTile(tileId);
    // The start/finish tile 0x9B keeps its crisp black & white, on its own checker pixels.
    int32_t startLight = 0;
    if (tileId == 0x9b) {
      int32_t brightest = -1;
      for (int i = 0; i < 64; i++) {
        const int32_t p = palIndex(tileId, i % 8, i / 8);
        if (p < 0) break;
        const RGB& c = track.palette[size_t(p)];
        const int32_t lum = c.r * 2 + c.g * 5 + c.b;
        if (lum > brightest) brightest = lum, startLight = p;
      }
    }
    const double roughH = surface == SurfaceType::rough ? hash2d(tx, ty) : 0;
    Block block;
    for (int32_t sy = 0; sy < N; sy++) {
      for (int32_t sx = 0; sx < N; sx++) {
        const size_t idx = slot * NN + size_t(sy) * N + sx;
        const int32_t fx = (tx - minTx) * N + sx, fz = (ty - minTy) * N + sy;
        const int32_t vx = fx * 2 / N, vz = fz * 2 / N;  // the TS's 2x2 cell
        const int32_t palIdx = palIndex(tileId, sx * 8 / N, sy * 8 / N);
        const RGB col = palIdx >= 0 ? track.palette[size_t(palIdx)] : RGB{80, 85, 95};
        double r = col.r;
        double g = col.g;
        double b = col.b;

        switch (surface) {
          case SurfaceType::road:
          case SurfaceType::mine: {
            if (tileId == 0x9b) {
              const bool chk = palIdx == startLight;
              r = chk ? 245 : 30;
              g = chk ? 248 : 34;
              b = chk ? 255 : 42;
            }
            break;
          }
          case SurfaceType::magnet_left:
          case SurfaceType::magnet_right: {
            if (!track.meta.hasWind) {
              // Port Town / Fire Field magnetic floor coils: metallic blue-violet tint
              const double stripe = ((vx >> 1) + (vz >> 1)) % 2 == 0 ? 1.12 : 0.88;
              r = std::min(255.0, jsRound((r * 0.6 + 65) * stripe));
              g = std::min(255.0, jsRound((g * 0.6 + 90) * stripe));
              b = std::min(255.0, jsRound((b * 0.7 + 145) * stripe));
            }
            break;
          }
          case SurfaceType::rail_inner: {
            if (lip[idx]) {  // white-hot core of the energy lip
              r = track.meta.venueId == 7 ? 215 : 205;
              g = 255;
              b = track.meta.venueId == 7 ? 160 : 255;
            } else if (solid[idx] == 5) {
              r = track.meta.venueId == 7 ? 170 : 115;
              g = 255;
              b = track.meta.venueId == 7 ? 54 : 255;
            } else {
              r = 28;
              g = 43;
              b = 72;
            }
            break;
          }
          case SurfaceType::rail_outer: {
            r = 56;
            g = 69;
            b = 102;
            break;
          }
          case SurfaceType::rough: {
            const double tint = roughH > 0.68 ? 1.12 : roughH > 0.32 ? 0.96 : 0.84;
            r = std::min(255.0, jsRound(r * tint));
            g = std::min(255.0, jsRound(g * tint));
            b = std::min(255.0, jsRound(b * tint));
            break;
          }
          case SurfaceType::slip: {
            const double glint = ((tx + ty) & 1) == 0 ? 1.05 : 0.96;
            r = std::min(255.0, jsRound((r * 0.55 + 115) * glint));
            g = std::min(255.0, jsRound((g * 0.65 + 165) * glint));
            b = std::min(255.0, jsRound((b * 0.75 + 215) * glint));
            break;
          }
          case SurfaceType::pit: {
            // The TS stripes run diagonally over its 2x2 cells; trace them per voxel.
            const bool stripe = ((fx + fz) & (8 * N - 1)) < 2 * N;
            r = stripe ? 255 : 70;
            g = stripe ? 95 : 235;
            b = stripe ? 215 : 255;
            break;
          }
          case SurfaceType::dash: {
            const bool chev = ((vx ^ vz) & 1) == 0;
            r = chev ? 255 : 40;
            g = chev ? 230 : 245;
            b = chev ? 60 : 255;
            break;
          }
          case SurfaceType::jump: {
            const bool band = std::fmod(jsRound(rampFrac[idx] * 3), 2) == 0;
            r = 255;
            g = band ? 210 : 120;
            b = band ? 30 : 20;
            break;
          }
          default:
            break;
        }
        block[size_t(sy) * N + sx] = pack(r, g, b);
      }
    }
    tileBlock[size_t(ty - minTy) * tilesW + (tx - minTx)] = blockId(block);
  }
  dome = {};
  lip = {};
  rampFrac = {};
  // Half floats hold the block numbers exactly up to 2048 (a track uses a few hundred).
  if (blocks.size() > 2048) SDL_Log("voxel mesher: %zu deck blocks, the deck shader reads up to 2048", blocks.size());

  // The atlas (64 blocks a row, mips 0..3 averaged inside each block) and the per-tile texture
  // (RGBA16F: the block's mean colour, and its number in alpha).
  {
    auto& deck = built.deck;
    constexpr int32_t PER_ROW = 64;
    deck.atlasWidth = PER_ROW * N;
    deck.atlasHeight = int32_t((blocks.size() + PER_ROW - 1) / PER_ROW) * N;
    for (int32_t mip = 0; mip < 4; mip++) {
      const int32_t w = deck.atlasWidth >> mip, h = deck.atlasHeight >> mip, n = N >> mip, f = 1 << mip;
      std::vector<uint32_t>& level = deck.atlas[size_t(mip)];
      level.assign(size_t(w) * h, 0xff000000u);
      for (size_t k = 0; k < blocks.size(); k++) {
        const int32_t ox = int32_t(k % PER_ROW) * n, oy = int32_t(k / PER_ROW) * n;
        for (int32_t y = 0; y < n; y++) {
          for (int32_t x = 0; x < n; x++) {
            std::array<uint32_t, 3> sum{};
            for (int32_t yy = 0; yy < f; yy++)
              for (int32_t xx = 0; xx < f; xx++) {
                const uint32_t c = blocks[k][size_t(y * f + yy) * N + x * f + xx];
                for (int ch = 0; ch < 3; ch++) sum[size_t(ch)] += (c >> (8 * ch)) & 255;
              }
            const uint32_t area = uint32_t(f * f);
            level[size_t(oy + y) * w + ox + x] = ((sum[0] + area / 2) / area) | ((sum[1] + area / 2) / area) << 8 |
                                                 ((sum[2] + area / 2) / area) << 16 | 0xff000000u;
          }
        }
      }
    }
    deck.tilesWidth = tilesW;
    deck.tilesHeight = tilesH;
    deck.tiles.resize(size_t(tilesW) * tilesH * 4);
    for (size_t t = 0; t < tileBlock.size(); t++) {
      const uint32_t mean = deck.atlas[3][size_t(tileBlock[t] / PER_ROW) * (deck.atlasWidth >> 3) + tileBlock[t] % PER_ROW];
      for (int ch = 0; ch < 3; ch++) deck.tiles[t * 4 + size_t(ch)] = glm::packHalf1x16(float((mean >> (8 * ch)) & 255) / 255.0f);
      deck.tiles[t * 4 + 3] = glm::packHalf1x16(float(tileBlock[t]));
    }
  }

  // 2. Emit culled 3D voxel quads grouped by material bucket
  // 1 matte track / guardrails / dirt, 2 glossy ice / slip, 3 dash & jump emissive,
  // 4 pit lane emissive, 5 energy guardrail emissive, 6 guardrail energy lip
  std::array<MeshAccumulator, 7> buckets;

  const double originX = minTx * TILE_WORLD_SIZE;
  const double originZ = minTy * TILE_WORLD_SIZE;
  const double s = TRACK_VOXEL_SIZE;
  // Deck shader coordinates: tiles from the bounds' top-left tile; x < 0 is an untextured quad.
  const std::array<double, 2> whiteUv{-1, -1};
  const QuadUvs untextured{whiteUv, whiteUv, whiteUv, whiteUv};

  auto getNeighborTop = [&](int32_t fx, int32_t fz) -> double {
    const int64_t ni = cellAt(fx, fz);
    return ni >= 0 && solid[size_t(ni)] ? topY[size_t(ni)] : -999;
  };
  auto getNeighborBot = [&](int32_t fx, int32_t fz) -> double {
    const int64_t ni = cellAt(fx, fz);
    return ni >= 0 && solid[size_t(ni)] ? botY[size_t(ni)] : 999;
  };

  // AO level per voxel; the top faces merge over equal material, height and AO (the colours come
  // from the deck shader, so a merged face may span any colours).
  std::vector<uint8_t> occlusion(totalCells);
  for (size_t slot = 0; slot < slotTile.size(); slot++) {
    const int32_t tx = slotTile[slot] & 1023, ty = slotTile[slot] >> 10;
    for (int32_t sy = 0; sy < N; sy++) {
      for (int32_t sx = 0; sx < N; sx++) {
        const size_t idx = slot * NN + size_t(sy) * N + sx;
        const int32_t fx = (tx - minTx) * N + sx, fz = (ty - minTy) * N + sy;
        const double yt = topY[idx];
        int occ = 0;
        if (getNeighborTop(fx - 1, fz) > yt + 0.5) occ++;
        if (getNeighborTop(fx + 1, fz) > yt + 0.5) occ++;
        if (getNeighborTop(fx, fz - 1) > yt + 0.5) occ++;
        if (getNeighborTop(fx, fz + 1) > yt + 0.5) occ++;
        occlusion[idx] = uint8_t(occ);
      }
    }
  }
  const auto sameTop = [&](size_t a, size_t b) {
    return solid[a] == solid[b] && topY[a] == topY[b] && occlusion[a] == occlusion[b];
  };

  // 2A. True 2D Greedy Meshing for Top Faces (cuts triangle count ~6x-10x with identical crisp voxels!)
  std::vector<uint8_t> visited(totalCells);
  for (int32_t fz = 0; fz < gridH; fz++) {
    for (int32_t fx = 0; fx < gridW; fx++) {
      const int64_t at = cellAt(fx, fz);
      if (at < 0) {
        fx += N - 1 - fx % N;
        continue;
      }
      const size_t idx = size_t(at);
      if (visited[idx]) continue;

      int32_t runW = 1;
      for (;; runW++) {
        const int64_t next = cellAt(fx + runW, fz);
        if (next < 0 || visited[size_t(next)] || !sameTop(size_t(next), idx)) break;
      }
      int32_t runH = 1;
      for (;; runH++) {
        bool same = true;
        for (int32_t dx = 0; dx < runW && same; dx++) {
          const int64_t next = cellAt(fx + dx, fz + runH);
          same = next >= 0 && !visited[size_t(next)] && sameTop(size_t(next), idx);
        }
        if (!same) break;
      }
      for (int32_t dz = 0; dz < runH; dz++)
        for (int32_t dx = 0; dx < runW; dx++) visited[size_t(cellAt(fx + dx, fz + dz))] = 1;

      MeshAccumulator& acc = buckets[solid[idx]];
      const double yt = topY[idx];
      const double x0 = originX + fx * s;
      const double x1 = x0 + runW * s;
      const double z0 = originZ + fz * s;
      const double z1 = z0 + runH * s;
      const double u0 = double(fx) / N, u1 = double(fx + runW) / N;
      const double v0 = double(fz) / N, v1 = double(fz + runH) / N;
      const double ao = 1.0 - occlusion[idx] * 0.11;
      pushQuad(acc, x0, yt, z1, x1, yt, z1, x1, yt, z0, x0, yt, z0, 0, 1, 0, ao, ao, ao,
               {{{u0, v1}, {u1, v1}, {u1, v0}, {u0, v0}}});
      fx += runW - 1;
    }
  }
  visited = {};
  occlusion = {};

  // 2B. Culled Side Faces (only emitted where adjacent voxel heights differ!), merged along each edge
  // where the next voxel's face continues it (Task 12: textured faces join like the top faces do).
  struct Side {
    int32_t bucket;  // 0: none
    float yLow, yHigh;
    double r, g, b;
    bool textured;
    bool joins(const Side& o) const {
      return bucket == o.bucket && yLow == o.yLow && yHigh == o.yHigh && r == o.r && g == o.g && b == o.b &&
             textured == o.textured;
    }
  };
  struct Dir {
    int32_t dx, dz;
    double shade;
  };
  // +x, -x, +z, -z with the TS shades.
  const std::array<Dir, 4> dirs{{{1, 0, 0.78}, {-1, 0, 0.72}, {0, 1, 0.85}, {0, -1, 0.65}}};
  for (const Dir& dir : dirs) {
    const bool alongZ = dir.dx != 0;  // ±x faces run along z
    const int32_t lines = alongZ ? gridW : gridH, cells = alongZ ? gridH : gridW;
    // Emit the run [first, last] of one kind of face on line `line`, in the TS vertex order.
    const auto emit = [&](int32_t line, int32_t first, int32_t last, const Side& q) {
      MeshAccumulator& acc = buckets[size_t(q.bucket)];
      const double lo = (alongZ ? originZ : originX) + first * s, hi = (alongZ ? originZ : originX) + (last + 1) * s;
      double ax, az, bx, bz;
      if (alongZ) {
        const double x = originX + (line + (dir.dx > 0 ? 1 : 0)) * s;
        ax = bx = x;
        az = dir.dx > 0 ? hi : lo;
        bz = dir.dx > 0 ? lo : hi;
      } else {
        const double z = originZ + (line + (dir.dz > 0 ? 1 : 0)) * s;
        az = bz = z;
        ax = dir.dz > 0 ? lo : hi;
        bx = dir.dz > 0 ? hi : lo;
      }
      QuadUvs uv = untextured;
      if (q.textured) {
        // The face shows the voxels it bounds: their centre line, along the run.
        const double across = (line + 0.5) / N;
        if (alongZ) {
          const double va = (az - originZ) / TILE_WORLD_SIZE, vb = (bz - originZ) / TILE_WORLD_SIZE;
          uv = {{{across, va}, {across, vb}, {across, vb}, {across, va}}};
        } else {
          const double ua = (ax - originX) / TILE_WORLD_SIZE, ub = (bx - originX) / TILE_WORLD_SIZE;
          uv = {{{ua, across}, {ub, across}, {ub, across}, {ua, across}}};
        }
      }
      pushQuad(acc, ax, q.yLow, az, bx, q.yLow, bz, bx, q.yHigh, bz, ax, q.yHigh, az, dir.dx, 0, dir.dz, q.r, q.g, q.b,
               uv);
    };
    for (int32_t line = 0; line < lines; line++) {
      // Two kinds of face per voxel side: the wall above the neighbour and the underside below it.
      std::array<Side, 2> run{};
      std::array<int32_t, 2> runStart{};
      const auto flush = [&](int32_t c, const std::array<Side, 2>& face) {
        for (size_t k = 0; k < 2; k++) {
          if (run[k].bucket && face[k].bucket && run[k].joins(face[k])) continue;
          if (run[k].bucket) emit(line, runStart[k], c - 1, run[k]);
          run[k] = face[k];
          runStart[k] = c;
        }
      };
      for (int32_t c = 0; c <= cells; c++) {
        std::array<Side, 2> face{};
        if (c < cells) {
          const int32_t fx = alongZ ? line : c, fz = alongZ ? c : line;
          const int64_t at = cellAt(fx, fz);
          if (at < 0) {
            // An empty tile: no faces up to its end.
            flush(c, face);
            c += N - 1 - c % N;
            continue;
          }
          const size_t idx = size_t(at);
          const int32_t matKind = solid[idx];
          const double yt = topY[idx];
          const double yb = botY[idx];
          const double nbTop = getNeighborTop(fx + dir.dx, fz + dir.dz);
          const double nbBot = getNeighborBot(fx + dir.dx, fz + dir.dz);
          if (nbTop < yt - 0.01) {
            const double yLow = std::max(yb, nbTop == -999 ? yb : nbTop);
            const bool isDeckEdge = yLow < -0.3 && yt <= 0.1;
            const double shade = dir.shade;
            face[0] = isDeckEdge ? Side{matKind, float(yLow), float(yt), 0.16 * shade, 0.19 * shade, 0.26 * shade, false}
                                 : Side{matKind, float(yLow), float(yt), shade, shade, shade, true};
          }
          if (nbBot > yb + 0.01 && nbTop != -999) {
            face[1] = Side{matKind, float(yb), float(std::min(yt, nbBot)), 0.12, 0.14, 0.2, false};
          }
        }
        flush(c, face);
      }
    }
  }

  // 3. Create meshes for each material bucket
  // PBR road deck: semi-gloss composite that catches the venue IBL and lamp pools.
  auto matteMat = standard(0xffffff, 0.55f, 0.3f);
  matteMat->vertexColors = true;
  auto iceMat = standard(0xffffff, 0.08f, 0.2f);  // MeshPhysicalMaterial
  iceMat->vertexColors = true;
  iceMat->clearcoat = 1;
  iceMat->clearcoatRoughness = 0.03f;
  auto dashMat = standard(0xffffff, 0.35f, 0.2f);
  dashMat->vertexColors = true;
  dashMat->emissive = gfx::hexColor(0xffe040);
  dashMat->emissiveIntensity = 0.65f;
  auto pitMat = standard(0xffffff, 0.3f, 0.25f);
  pitMat->vertexColors = true;
  pitMat->emissive = gfx::hexColor(0xff44cc);
  pitMat->emissiveIntensity = 0.6f;
  auto railGlowMat = standard(0xffffff, 0.35f, 0.35f);
  railGlowMat->vertexColors = true;
  railGlowMat->emissive = gfx::hexColor(track.meta.venueId == 7 ? 0x7aff20 : 0x44ccff);
  railGlowMat->emissiveIntensity = 0.55f;
  // The energy lip: a steady white-hot core tinted with the rail colour, bright enough to bloom.
  auto lipMat = standard(0xffffff, 0.3f, 0.2f);
  lipMat->vertexColors = true;
  lipMat->emissive = glm::mix(railGlowMat->emissive, glm::vec3(1.0f), 0.3f);
  lipMat->emissiveIntensity = 3.0f;

  const std::array<std::shared_ptr<gfx::StandardMaterial>, 7> matMap{nullptr, matteMat, iceMat,     dashMat,
                                                                     pitMat,  railGlowMat, lipMat};
  for (int key = 1; key <= 6; key++) {
    const MeshAccumulator& acc = buckets[key];
    if (acc.indices.empty()) continue;
    TrackMesh mesh;
    mesh.geometry = buildBufferGeometry(acc);
    mesh.material = matMap[key];
    mesh.receiveShadow = true;
    mesh.castShadow = key == 1;
    mesh.deckMap = true;
    built.meshes.push_back(std::move(mesh));
  }

  // 3B. The rail lights' domes: half-ellipsoids with smooth normals, squashed to stay low under the
  // hulls, banded like the tile art (one band per ring, its colour from the track palette), glossy
  // and glowing. One mesh per palette colour.
  {
    constexpr int SEG = 16;  // with the rings, ~270 triangles a dome (simulation_render_test budget)
    constexpr double SQUASH = 0.4;  // height / radius
    std::map<int32_t, MeshAccumulator> bands;
    for (const RailLight& light : railLights) {
      // Ring k spans radii [k, k + 1] round an even centre, [k - 0.5, k + 0.5] round an odd one.
      const auto edge = [&](double k) { return light.even ? k : std::max(0.0, k - 0.5); };
      const double radius = edge(double(light.rings.size())), a = radius * s, h = a * SQUASH;
      const double cx = originX + light.x * s, cz = originZ + light.z * s;
      const auto vertex = [&](MeshAccumulator& acc, double rho, double phi) {
        const double c = std::cos(phi), sn = std::sin(phi), t = rho / radius;
        const double y = h * std::sqrt(std::max(0.0, 1 - t * t));
        // Ellipsoid normal: the gradient of (x^2 + z^2) / a^2 + y^2 / h^2.
        const glm::dvec3 n = glm::normalize(glm::dvec3(c * t / a, y / (h * h), sn * t / a));
        acc.positions.insert(acc.positions.end(), {float(cx + c * rho * s), float(light.foot + y), float(cz + sn * rho * s)});
        acc.normals.insert(acc.normals.end(), {float(n.x), float(n.y), float(n.z)});
        acc.colors.insert(acc.colors.end(), {1.0f, 1.0f, 1.0f});
        acc.uvs.insert(acc.uvs.end(), {-1.0f, -1.0f});
      };
      for (size_t k = 0; k < light.rings.size(); k++) {
        if (light.rings[k] < 0) continue;
        MeshAccumulator& acc = bands[light.rings[k]];
        // The steep outer band gets a finer ring for a round silhouette.
        const int sub = k + 1 == light.rings.size() ? 2 : 1;
        for (int j = 0; j < sub; j++) {
          const double r0 = edge(k + double(j) / sub), r1 = edge(k + double(j + 1) / sub);
          for (int i = 0; i < SEG; i++) {
            const double p0 = 2 * PI * i / SEG, p1 = 2 * PI * (i + 1) / SEG;
            const uint32_t base = uint32_t(acc.positions.size() / 3);
            vertex(acc, r0, p0), vertex(acc, r1, p0), vertex(acc, r1, p1), vertex(acc, r0, p1);
            // Counter-clockwise from outside (x right, z toward the viewer, seen from above).
            acc.indices.insert(acc.indices.end(), {base, base + 2, base + 1});
            if (r0 > 0) acc.indices.insert(acc.indices.end(), {base, base + 3, base + 2});
          }
        }
      }
    }
    for (auto& [pal, acc] : bands) {
      const RGB& c = track.palette[size_t(pal)];
      auto mat = standard(0xffffff, 0.18f, 0.0f);
      mat->color = glm::vec3(c.r, c.g, c.b) / 255.0f;  // linear like the deck's palette colours
      mat->clearcoat = 1;
      mat->clearcoatRoughness = 0.04f;
      mat->emissive = mat->color;
      mat->emissiveIntensity = 1.6f;
      TrackMesh mesh;
      mesh.geometry = buildBufferGeometry(acc);
      mesh.material = mat;
      mesh.receiveShadow = true;
      built.meshes.push_back(std::move(mesh));
    }
  }

  // 4. Add towering 3D Voxel Highway Support Pylons along the checkpoints
  addSupportPylons(track, built);

  // 5. Add Iconic 3D Voxel Start/Finish Gantry with 4 Countdown Lights!
  built.emissiveMaterials.countdownLights = addStartFinishGantry(track, built);
  built.emissiveMaterials.dash = dashMat;
  built.emissiveMaterials.pit = pitMat;
  built.emissiveMaterials.railGlow = railGlowMat;
  return built;
}

// --- GPU ------------------------------------------------------------------------------------------

VoxelTrackRenderer::VoxelTrackRenderer(gfx::Device& dev, const BuiltVoxelTrack& built) : built_(&built) {
  // The upload below frees the deck copies, so a second renderer over the same track would upload an
  // empty buffer and draw null geometry (codex final review, finding 15). Refuse before touching the GPU.
  bool consumed = built.deck.tilesWidth > 0 && built.deck.tiles.empty();
  for (const TrackMesh& m : built.meshes) consumed |= !m.geometry;
  if (consumed) throw std::logic_error("VoxelTrackRenderer: this BuiltVoxelTrack was already uploaded");
  // Task 12: the deck voxels' colours (see BuiltVoxelTrack::deck and pbr.frag deckColor). Magnified,
  // each voxel stays a crisp square; minified, the mips average them instead of shimmering.
  auto& deck = built.deck;
  if (deck.tilesWidth > 0) {
    gfx::TextureDesc atlas;
    atlas.width = uint32_t(deck.atlasWidth);
    atlas.height = uint32_t(deck.atlasHeight);
    atlas.mipLevels = uint32_t(deck.atlas.size());
    deckAtlas_ = std::make_unique<gfx::Texture>(dev, atlas);
    for (uint32_t mip = 0; mip < atlas.mipLevels; mip++) deckAtlas_->upload(deck.atlas[mip].data(), mip);
    gfx::TextureDesc tiles;
    tiles.width = uint32_t(deck.tilesWidth);
    tiles.height = uint32_t(deck.tilesHeight);
    tiles.format = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
    while ((std::max(tiles.width, tiles.height) >> tiles.mipLevels) > 0) tiles.mipLevels++;
    tiles.usage |= SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    deckTiles_ = std::make_unique<gfx::Texture>(dev, tiles);
    deckTiles_->upload(deck.tiles.data());
    deckTiles_->generateMipmaps();
    // The GPU has them now.
    deck.atlas = {};
    deck.tiles = {};
    SDL_GPUSamplerCreateInfo info{};
    info.mag_filter = SDL_GPU_FILTER_NEAREST;
    info.min_filter = SDL_GPU_FILTER_LINEAR;
    info.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_LINEAR;
    info.address_mode_u = info.address_mode_v = info.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    info.min_lod = 0;
    info.max_lod = 1000.0f;
    info.enable_anisotropy = true;
    info.max_anisotropy = 8;
    deckSampler_ = {dev.gpu, SDL_CreateGPUSampler(dev.gpu, &info)};
    for (const TrackMesh& m : built.meshes) {
      if (!m.deckMap) continue;
      m.material->map = deckAtlas_.get();
      m.material->deckTiles = deckTiles_.get();
      m.material->mapSampler = deckSampler_.get();
    }
  }
  std::unordered_map<const gfx::Geometry*, std::shared_ptr<gfx::Mesh>> uploaded;
  for (const TrackMesh& m : built.meshes) {
    if (!m.instances.empty()) {
      auto inst = std::make_unique<gfx::InstancedMesh>(dev, *m.geometry, uint32_t(m.instances.size()));
      for (uint32_t i = 0; i < m.instances.size(); i++) inst->setMatrixAt(i, m.instances[i]);
      inst->upload();
      instanced_.push_back(std::move(inst));
      meshes_.push_back(nullptr);
      continue;
    }
    std::shared_ptr<gfx::Mesh>& mesh = uploaded[m.geometry.get()];
    if (!mesh) mesh = std::make_shared<gfx::Mesh>(dev, *m.geometry);
    meshes_.push_back(mesh);
    instanced_.push_back(nullptr);
  }
  for (const TrackMesh& m : built.meshes)
    if (m.deckMap) m.geometry.reset();
}

VoxelTrackRenderer::~VoxelTrackRenderer() {
  if (!built_ || !deckTiles_) return;
  for (const TrackMesh& m : built_->meshes) {
    if (m.deckMap && m.material->deckTiles == deckTiles_.get()) {
      m.material->map = nullptr;
      m.material->deckTiles = nullptr;
      m.material->mapSampler = nullptr;
    }
  }
}

void VoxelTrackRenderer::draw(gfx::Pass& pass, const gfx::RenderTarget& target, gfx::MeshRenderer& renderer) const {
  for (size_t i = 0; i < built_->meshes.size(); i++) {
    const TrackMesh& m = built_->meshes[i];
    if (m.mine >= 0 && !built_->mineVisible[m.mine]) continue;
    if (instanced_[i]) renderer.draw(pass, target, *instanced_[i], m.matrixWorld, *m.material, m.receiveShadow);
    else renderer.draw(pass, target, *meshes_[i], m.matrixWorld, *m.material, m.receiveShadow);
  }
}

void VoxelTrackRenderer::drawShadowCasters(gfx::Pass& pass, const gfx::RenderTarget& shadowTarget,
                                           gfx::MeshRenderer& renderer) const {
  for (size_t i = 0; i < built_->meshes.size(); i++) {
    const TrackMesh& m = built_->meshes[i];
    if (!m.castShadow || (m.mine >= 0 && !built_->mineVisible[m.mine])) continue;
    if (instanced_[i]) renderer.drawDepth(pass, shadowTarget, *instanced_[i], m.matrixWorld);
    else renderer.drawDepth(pass, shadowTarget, *meshes_[i], m.matrixWorld);
  }
}

}  // namespace fnero
