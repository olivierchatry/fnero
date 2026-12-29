#include "render/voxel_machines.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <exception>
#include <numbers>
#include <optional>
#include <thread>
#include <unordered_map>

#include "gfx/device.h"
#include "gfx/math.h"

namespace fnero {

struct VoxelHovercraftGpu {
  gfx::Mesh hull, shadow, trail;
  std::vector<gfx::Mesh> rudders;
  gfx::Mesh hullCoarse;  // Original-resolution hull for far machines
  std::vector<gfx::Mesh> ruddersCoarse;
  gfx::InstancedMesh petals;  // every petal of every nozzle, in body space
};

namespace {
// Meshed once per part: rigs are rebuilt whenever a racer slot changes machine.
std::shared_ptr<const gfx::Geometry> partGeometry(const HullPart& part) {
  if (!part.meshCache) part.meshCache = std::make_shared<const gfx::Geometry>(hullGeometry(part));
  return std::static_pointer_cast<const gfx::Geometry>(part.meshCache);
}

// The fine render hull's meshes, the only thing kept of it (on the machineHull() it refines,
// Hull::fineMeshes). Its voxels are dropped once meshed.
struct FineMeshes {
  std::vector<std::shared_ptr<const gfx::Geometry>> parts;  // hull, then rudders
  std::vector<std::optional<HullPivot>> pivots;             // in fine voxels
  double unit = 0;
};

std::shared_ptr<const FineMeshes> meshFineHull(const FZeroRomData& rom, int paletteIndex, bool explosive) {
  auto meshes = std::make_shared<FineMeshes>();
  Hull fine = machineHullFine(rom, paletteIndex, explosive);
  meshes->unit = fine.grid.unit;
  for (const HullPart& part : hullParts(std::move(fine))) {
    meshes->parts.push_back(std::make_shared<const gfx::Geometry>(hullGeometry(part)));
    meshes->pivots.push_back(part.pivot);
  }
  return meshes;
}

const FineMeshes& fineMeshes(const FZeroRomData& rom, int paletteIndex, bool explosive) {
  const Hull& coarse = machineHull(rom, paletteIndex, explosive);
  if (!coarse.fineMeshes) coarse.fineMeshes = meshFineHull(rom, paletteIndex, explosive);
  return *std::static_pointer_cast<const FineMeshes>(coarse.fineMeshes);
}

// One nozzle petal, hinged at the origin: a curved plate along +z (outside up) that tapers to its tip.
// The curved normals matter: a flat metal plate flashes white when it mirrors the sky.
gfx::Geometry petalGeometry() {
  gfx::Geometry geo;
  const auto at = [](float across, float along, float depth) {
    const float bend = 1 - 0.3f * along, a = across * (0.35f - 0.07f * along);
    return glm::vec3((bend - depth) * std::sin(a), (bend - depth) * std::cos(a) - bend, along * float(PETAL_LENGTH));
  };
  const auto normal = [](float across, float along) {
    const float a = across * (0.35f - 0.07f * along);
    return glm::vec3(std::sin(a), std::cos(a), 0);
  };
  // glow: 0..1 of the emissive map's ramp (texel centres at 0.25 and 0.75).
  const auto vertex = [&](const glm::vec3& p, const glm::vec3& n, float glow, float shade) {
    geo.positions.push_back(p);
    geo.normals.push_back(n);
    geo.uvs.push_back({0.25f + 0.5f * glow, 0.5f});
    geo.colors.push_back({shade, shade, shade, 1});
  };
  const auto face = [&](bool flip) {
    const uint32_t i = uint32_t(geo.positions.size()) - 4;
    if (flip) geo.indices.insert(geo.indices.end(), {i, i + 2, i + 1, i + 1, i + 2, i + 3});
    else geo.indices.insert(geo.indices.end(), {i, i + 1, i + 2, i + 1, i + 3, i + 2});
  };
  constexpr float THICK = 0.055f;
  constexpr int STRIPS = 4;
  for (int s = 0; s < STRIPS; s++) {
    const float a = s * 2.0f / STRIPS - 1, b = a + 2.0f / STRIPS;
    for (const bool inside : {false, true}) {
      const float depth = inside ? THICK : 0, sign = inside ? -1.0f : 1.0f;
      for (const float along : {0.0f, 1.0f})
        for (const float across : {a, b})
          vertex(at(across, along, depth), normal(across, along) * sign, inside ? 1 - 0.7f * along : 0, inside ? 0.5f : 1);
      face(!inside);
    }
    for (const float depth : {0.0f, THICK})
      for (const float across : {a, b}) vertex(at(across, 1, depth), {0, 0, 1}, 0.3f, 1);
    face(true);
  }
  for (const float side : {-1.0f, 1.0f}) {
    for (const float depth : {0.0f, THICK})
      for (const float along : {0.0f, 1.0f}) vertex(at(side, along, depth), {side, 0, 0}, 0, 0.6f);
    face(side > 0);
  }
  return geo;
}
}  // namespace

void prewarmVoxelHovercrafts(const FZeroRomData& rom) {
  // Every model a race can field: the 4 heroes and the 4 traffic hulls, plain and explosive.
  std::vector<std::pair<int, bool>> models;
  for (int p = 0; p < 8; p++)
    for (const bool explosive : {false, true})
      if (!explosive || p < 4) models.push_back({p, explosive});
  // The collision hulls first, here: the workers below only read them (and the ROM).
  std::vector<const Hull*> coarse;
  for (const auto& [p, explosive] : models) coarse.push_back(&machineHull(rom, p, explosive));
  std::vector<std::shared_ptr<const FineMeshes>> built(models.size());
  // A malformed ROM makes the hull split throw: carry each worker's error back to this thread
  // (an exception escaping a std::thread terminates the process), and join on every exit.
  std::vector<std::exception_ptr> errors(models.size());
  const auto work = [&](size_t i) {
    try {
      // Each worker owns its model's caches: the original-resolution parts' meshes, the fine meshes.
      for (const HullPart& part : hullParts(*coarse[i])) partGeometry(part);
      if (!coarse[i]->fineMeshes) built[i] = meshFineHull(rom, models[i].first, models[i].second);
    } catch (...) {
      errors[i] = std::current_exception();
    }
  };
#ifdef __EMSCRIPTEN__
  // No threads in the browser build: they need cross-origin isolation headers GitHub Pages cannot send.
  for (size_t i = 0; i < models.size(); i++) work(i);
#else
  std::vector<std::thread> workers;
  const auto joinAll = [&] {
    for (std::thread& worker : workers)
      if (worker.joinable()) worker.join();
  };
  try {
    for (size_t i = 0; i < models.size(); i++) workers.emplace_back(work, i);
  } catch (...) {
    joinAll();
    throw;
  }
  joinAll();
#endif
  for (const std::exception_ptr& error : errors)
    if (error) std::rethrow_exception(error);
  for (size_t i = 0; i < models.size(); i++)
    if (built[i]) coarse[i]->fineMeshes = built[i];
}

VoxelHovercraftRig::VoxelHovercraftRig() = default;
VoxelHovercraftRig::~VoxelHovercraftRig() = default;

void VoxelHovercraftRig::updateMatrixWorld() {
  root.updateMatrixWorld();
  body.updateMatrixWorld(root.matrixWorld);
  hull.updateMatrixWorld(body.matrixWorld);
  for (RigMesh& rudder : rudders) rudder.updateMatrixWorld(hull.matrixWorld);
  shadow.updateMatrixWorld(root.matrixWorld);
  thrusters.updateMatrixWorld();
}

// A light directional bake keeps voxel edges legible in tunnels; PBR lighting does the rest.
// Normals are the hull's smooth ones and colour alpha is the face shade: pbr.frag rebuilds the flat
// faces while voxels are big on screen (StandardMaterial::facetSize).
gfx::Geometry hullGeometry(const HullPart& part) {
  const std::vector<uint32_t>& cells = part.cells;
  const auto [width, height, depth, unit] = part.grid;
  gfx::Geometry geo;
  const std::array<int32_t, 3> stride{1, width * depth, width};
  const std::array<int32_t, 3> size{width, height, depth};
  const std::array<double, 3> origin{-width / 2.0, 0, part.pivot ? 0 : -depth / 2.0};
  std::array<double, 3> corner{0, 0, 0};
  const std::array<double, 6> shade{0.82, 0.9, 0.65, 1, 0.86, 0.94};
  auto cell = [&](int64_t index) -> uint32_t {
    return index >= 0 && index < int64_t(cells.size()) ? cells[size_t(index)] : 0;
  };
  // Smooth normal at a grid corner: from the solid cells toward the empty ones within a few voxels,
  // so a staircase of steps gets the normal of the slope it approximates. Shared by every quad there.
  constexpr int R = 3, MAX_RUN = 4;
  std::unordered_map<uint64_t, glm::vec3> slopes;
  auto slope = [&](int32_t x, int32_t y, int32_t z) {
    const uint64_t key = (uint64_t(uint32_t(x)) << 42) | (uint64_t(uint32_t(y)) << 21) | uint32_t(z);
    if (const auto it = slopes.find(key); it != slopes.end()) return it->second;
    glm::vec3 sum(0.0f);
    for (int dy = -R; dy < R; dy++)
      for (int dz = -R; dz < R; dz++)
        for (int dx = -R; dx < R; dx++) {
          const int32_t cx = x + dx, cy = y + dy, cz = z + dz;
          const bool solid = cx >= 0 && cy >= 0 && cz >= 0 && cx < width && cy < height && cz < depth &&
                             cells[(size_t(cy) * depth + cz) * width + cx];
          if (solid) continue;
          const glm::vec3 o(dx + 0.5f, dy + 0.5f, dz + 0.5f);
          sum += o * std::max(0.0f, 1 - glm::dot(o, o) / (R * R));
        }
    return slopes[key] = sum;
  };

  for (int face = 0; face < 6; face++) {
    const int axis = face >> 1;
    const int positive = face & 1;
    const int u = (axis + 1) % 3, v = (axis + 2) % 3;
    const int32_t step = stride[axis] * (positive ? 1 : -1);
    glm::vec3 normal(0.0f);
    normal[axis] = positive ? 1.0f : -1.0f;
    const int32_t cols = size[u], rows = size[v];
    std::vector<uint32_t> visible(size_t(cols) * rows);
    for (int32_t plane = 0; plane < size[axis]; plane++) {
      const bool edge = plane == (positive ? size[axis] - 1 : 0);
      corner[axis] = plane + positive + origin[axis];
      // Collect just the exposed faces. A zero cell means empty or consumed.
      for (int32_t row = 0; row < rows; row++) {
        int64_t index = int64_t(plane) * stride[axis] + int64_t(row) * stride[v];
        for (int32_t col = 0; col < cols; col++, index += stride[u]) {
          const uint32_t c = cell(index);
          visible[size_t(row) * cols + col] = c && (edge || !cell(index + step)) ? c : 0;
        }
      }
      // Merge equal paint across both axes, at most MAX_RUN voxels each way: the smooth normals are
      // only known at the corners, and a longer quad would smear them into streaks.
      for (int32_t row = 0; row < rows; row++) {
        for (int32_t col = 0; col < cols; col++) {
          const uint32_t paint = visible[size_t(row) * cols + col];
          if (!paint) continue;
          int32_t end = col + 1;
          while (end < cols && end - col < MAX_RUN && visible[size_t(row) * cols + end] == paint) end++;
          int32_t bottom = row + 1;
          while (bottom < rows && bottom - row < MAX_RUN) {
            const size_t base = size_t(bottom) * cols;
            bool same = true;
            for (int32_t x = col; x < end; x++) {
              if (visible[base + x] != paint) {
                same = false;
                break;
              }
            }
            if (!same) break;
            std::fill(visible.begin() + base + col, visible.begin() + base + end, 0u);
            bottom++;
          }
          const glm::dvec3 color = colorFromHex(paint) * shade[face];
          const uint32_t i = uint32_t(geo.positions.size());
          for (int vertex = 0; vertex < 4; vertex++) {
            corner[u] = (vertex == 1 || vertex == 2 ? end : col) + origin[u];
            corner[v] = (vertex >= 2 ? bottom : row) + origin[v];
            geo.positions.emplace_back(float(corner[0] * unit), float(corner[1] * unit), float(corner[2] * unit));
            geo.colors.emplace_back(float(color.r), float(color.g), float(color.b), float(shade[face]));
            const glm::vec3 s = slope(int32_t(corner[0] - origin[0]), int32_t(corner[1] - origin[1]),
                                      int32_t(corner[2] - origin[2]));
            const float len = glm::length(s);
            // Thin plates and nooks have no clear slope: lean on the face so the normal stays on its side.
            glm::vec3 n = len > 1e-3f ? s / len : normal;
            if (glm::dot(n, normal) < -0.1f) n = glm::normalize(n * 0.5f + normal);
            geo.normals.push_back(n);
          }
          if (positive) geo.indices.insert(geo.indices.end(), {i, i + 1, i + 2, i, i + 2, i + 3});
          else geo.indices.insert(geo.indices.end(), {i, i + 2, i + 1, i, i + 3, i + 2});
          col = end - 1;
        }
      }
    }
  }
  return geo;
}

glm::dvec4 cockpitOf(const Hull& hull) {
  const auto [width, height, depth, unit] = hull.grid;
  const auto top = [&](int x, int z) {
    int y = height;
    while (y > 0 && !hull.cells[(size_t(y - 1) * depth + z) * width + x]) y--;
    return y;
  };
  // The highest part of the front two thirds, just beside the middle: fins and wings stand further back.
  const int mid = width / 2 + width / 40;
  int crest = 0;
  for (int z = 0; z < depth * 2 / 3; z++)
    if (top(mid, z) > top(mid, crest)) crest = z;
  // It ends where the hull has dropped by a sixth.
  const auto high = [&](int x, int z) { return top(x, z) * 6 >= top(mid, crest) * 5; };
  int side = mid, front = crest, rear = crest;
  while (side + 1 < width && high(side + 1, crest)) side++;
  while (front > 0 && high(mid, front - 1)) front--;
  while (rear + 1 < depth && high(mid, rear + 1)) rear++;
  return {side + 1 - width / 2.0, top(mid, crest), depth / 2.0 - front, depth / 2.0 - rear - 1};
}

std::unique_ptr<VoxelHovercraftRig> buildVoxelHovercraft(const FZeroRomData& rom, int paletteIndex,
                                                         bool isExplosiveBumper, double fitWidth) {
  auto rig = std::make_unique<VoxelHovercraftRig>();

  const Hull& model = machineHull(rom, paletteIndex, isExplosiveBumper);
  // The meshes come from the twice-as-fine render hull. Its rudder pivots are the
  // exact doubles of the collision hull's at half the unit, so every world position below is unchanged;
  // jets, paint, scale and the contact shadow still come from `model`.
  const FineMeshes& fine = fineMeshes(rom, paletteIndex, isExplosiveBumper);
  const double unit = model.grid.unit;
  const int32_t width = model.grid.width, depth = model.grid.depth;
  const double k = fitWidth ? fitWidth / (width * unit) : 1;
  rig->body.scale = glm::dvec3(k);
  // Clear-coated metallic race paint: picks up the venue IBL, sun specular and neon reflections.
  gfx::StandardMaterial& hullMat = rig->hullMat;
  hullMat.vertexColors = true;
  hullMat.metalness = 0.24f;
  hullMat.roughness = 0.38f;
  hullMat.clearcoat = 0.55f;
  hullMat.clearcoatRoughness = 0.18f;

  const double fineUnit = fine.unit;
  for (size_t p = 0; p < fine.parts.size(); p++) {
    const std::optional<HullPivot>& pivot = fine.pivots[p];
    RigMesh mesh;
    mesh.geometry = fine.parts[p];
    if (pivot) mesh.position = {pivot->x * fineUnit, pivot->y * fineUnit, pivot->z * fineUnit};
    if (p == 0) rig->hull = std::move(mesh);
    else rig->rudders.push_back(std::move(mesh));
  }
  // The original-resolution parts: same pivots in world units, so they share the nodes above.
  const std::vector<HullPart>& coarseParts = hullParts(model);
  rig->hullCoarse = partGeometry(coarseParts[0]);
  for (size_t p = 1; p < coarseParts.size(); p++) rig->ruddersCoarse.push_back(partGeometry(coarseParts[p]));
  rig->fineVoxelSize = fineUnit * k;

  // Contact shadow fading to nothing at its rim (vertex alpha), so no polygon edge shows on the road.
  gfx::Geometry shadowGeo = gfx::circleGeometry(1, 32);
  shadowGeo.colors.assign(shadowGeo.positions.size(), glm::vec4(1, 1, 1, 0));
  shadowGeo.colors[0].a = 1;
  // shadowGeo.rotateX(-PI / 2).scale(sx, 1, sz), with three's double matrix math on the positions.
  const std::vector<glm::vec3> flat = shadowGeo.positions;
  const double angle = -std::numbers::pi / 2, c = std::cos(angle), s = std::sin(angle);
  const double sx = k * width * unit / 2, sz = k * depth * unit / 2;
  shadowGeo.rotateX(float(angle));  // normals
  for (size_t i = 0; i < flat.size(); i++) {
    const double y = float(c * flat[i].y - s * flat[i].z), z = float(s * flat[i].y + c * flat[i].z);
    shadowGeo.positions[i] = {float(flat[i].x * sx), float(y), float(z * sz)};
  }
  rig->shadow.geometry = std::make_shared<const gfx::Geometry>(std::move(shadowGeo));
  rig->shadowMat.color = gfx::hexColor(0x040418);
  rig->shadowMat.vertexColors = true;
  rig->shadowMat.transparent = true;
  rig->shadowMat.opacity = 0.6f;
  rig->shadowMat.depthWrite = false;
  rig->shadow.position.y = 0.06;

  rig->thrusters = Thrusters(rig->root, rig->body, model.jets, unit, k, model.paint);
  rig->primaryHex = model.paint;
  rig->cockpit = glm::vec4(cockpitOf(model) * (unit * k));
  return rig;
}

// --- GPU ------------------------------------------------------------------------------------------

MachineRenderer::MachineRenderer(gfx::Device& dev, const gfx::RenderTarget& target)
    : dev_(&dev), thrusters_(dev, target) {
  const uint8_t ramp[8] = {0, 0, 0, 255, 255, 255, 255, 255};
  petalGlow_ = gfx::Texture::rgba8(dev, 2, 1, ramp, false);
}

void MachineRenderer::selectDetail(VoxelHovercraftRig& rig, const gfx::Camera& camera, uint32_t viewportHeight) {
  if (rig.pinFine) {
    rig.fineDetail = true;
    return;
  }
  const glm::dvec3 at(rig.hull.matrixWorld[3]);
  const double distance = glm::length(at - glm::dvec3(camera.position));
  // Pixels per world unit at that distance (perspective focal length in pixels).
  const double focal = 0.5 * viewportHeight * camera.projectionMatrix[1][1];
  const double pixels = distance > 0 ? rig.fineVoxelSize * focal / distance : INFINITY;
  // Below a pixel per fine voxel the finer steps add no visible detail, only aliasing.
  rig.fineDetail = pixels >= (rig.fineDetail ? 0.9 : 1.1);
}

void MachineRenderer::upload(VoxelHovercraftRig& rig) {
  const uint32_t jets = uint32_t(rig.thrusters.jets.size());
  std::vector<glm::vec3> colors;  // of the petals, sent once
  if (!rig.gpu) {
    rig.gpu = std::make_unique<VoxelHovercraftGpu>();
    rig.gpu->hull = gfx::Mesh(*dev_, *rig.hull.geometry);
    for (const RigMesh& rudder : rig.rudders) rig.gpu->rudders.emplace_back(*dev_, *rudder.geometry);
    if (rig.hullCoarse) rig.gpu->hullCoarse = gfx::Mesh(*dev_, *rig.hullCoarse);
    for (const auto& rudder : rig.ruddersCoarse) rig.gpu->ruddersCoarse.emplace_back(*dev_, *rudder);
    rig.gpu->shadow = gfx::Mesh(*dev_, *rig.shadow.geometry);
    if (jets) {
      rig.gpu->trail = gfx::Mesh(*dev_, rig.thrusters.trail);
      rig.gpu->petals = gfx::InstancedMesh(*dev_, petalGeometry(), jets * PETALS);
      for (uint32_t i = 0; i < jets * PETALS; i++) colors.push_back(gfx::hexColor(i % 2 ? 0x4c525c : 0x9aa1ab));
    }
  } else if (jets) {
    rig.gpu->trail.update(rig.thrusters.trail);
  }
  if (!jets) return;
  std::array<glm::mat4, size_t(MAX_JETS) * PETALS> petals;
  for (uint32_t i = 0; i < jets * PETALS; i++)
    petals[i] = glm::mat4(rig.thrusters.jets[i / PETALS].matrix() * rig.thrusters.petal(i % PETALS));
  rig.gpu->petals.upload(std::span(petals).first(jets * PETALS), colors);
}

void MachineRenderer::drawOpaque(gfx::Pass& pass, const gfx::RenderTarget& target, gfx::MeshRenderer& renderer,
                                 const VoxelHovercraftRig& rig) const {
  if (!rig.ghost) drawBody(pass, target, renderer, rig, 1);
}

void MachineRenderer::drawGhost(gfx::Pass& pass, const gfx::RenderTarget& target, gfx::MeshRenderer& renderer,
                                const VoxelHovercraftRig& rig) const {
  if (!rig.ghost) return;
  drawBody(pass, target, renderer, rig, 0);  // depth alone, so that only the nearest faces blend
  drawBody(pass, target, renderer, rig, 0.55f);
}

void MachineRenderer::drawBody(gfx::Pass& pass, const gfx::RenderTarget& target, gfx::MeshRenderer& renderer,
                               const VoxelHovercraftRig& rig, float opacity) const {
  if (!rig.root.visible || !rig.gpu) return;
  const bool fine = rig.fineDetail || !rig.hullCoarse;
  gfx::StandardMaterial hullMat = rig.hullMat;
  hullMat.facetSize = float(rig.fineVoxelSize * (fine ? 1 : 2));  // the coarse hull's voxels are twice as big
  hullMat.transparent = opacity < 1;
  hullMat.opacity = opacity;
  renderer.draw(pass, target, fine ? rig.gpu->hull : rig.gpu->hullCoarse, glm::mat4(rig.hull.matrixWorld),
                hullMat, true);
  for (size_t i = 0; i < rig.rudders.size(); i++)
    renderer.draw(pass, target, fine ? rig.gpu->rudders[i] : rig.gpu->ruddersCoarse[i],
                  glm::mat4(rig.rudders[i].matrixWorld), hullMat, true);
  if (!rig.gpu->petals.count) return;  // no jets
  gfx::StandardMaterial metal;
  metal.vertexColors = true;
  metal.metalness = 0.55f;
  metal.roughness = 0.5f;
  metal.emissive = glm::vec3(rig.thrusters.color);
  metal.emissiveMap = &petalGlow_;
  metal.transparent = hullMat.transparent;
  metal.opacity = opacity;
  renderer.draw(pass, target, rig.gpu->petals, glm::mat4(rig.body.matrixWorld), metal, true);
}

void MachineRenderer::drawShadowCaster(gfx::Pass& pass, const gfx::RenderTarget& shadowTarget,
                                       gfx::MeshRenderer& renderer, const VoxelHovercraftRig& rig) const {
  if (!rig.root.visible || !rig.gpu || rig.ghost) return;
  // The caster is the mesh drawn, so a hull never shadows itself through the other resolution.
  const bool fine = rig.fineDetail || !rig.hullCoarse;
  renderer.drawDepth(pass, shadowTarget, fine ? rig.gpu->hull : rig.gpu->hullCoarse, glm::mat4(rig.hull.matrixWorld));
  for (size_t i = 0; i < rig.rudders.size(); i++)
    renderer.drawDepth(pass, shadowTarget, fine ? rig.gpu->rudders[i] : rig.gpu->ruddersCoarse[i],
                       glm::mat4(rig.rudders[i].matrixWorld));
}

void MachineRenderer::drawTransparent(gfx::Pass& pass, const gfx::RenderTarget& target, gfx::MeshRenderer& renderer,
                                      const gfx::Camera& camera,
                                      std::span<const VoxelHovercraftRig* const> rigs,
                                      const std::function<void()>& sceneTransparent) const {
  struct Item {
    int order;
    float z;
    size_t id;
    const VoxelHovercraftRig* rig;
    int jet;
  };
  std::vector<Item> items;
  auto depth = [&](const glm::dvec3& p) { return camera.project(glm::vec3(p)).z; };
  constexpr int kShadow = 0;
  if (sceneTransparent) items.push_back({kShadow, depth(glm::dvec3(0.0)), 0, nullptr, -1});
  for (const VoxelHovercraftRig* rig : rigs) {
    if (!rig->root.visible || !rig->gpu) continue;
    // Creation order inside a rig: shadow, nozzle/plume/halo per jet, then the world meshes.
    size_t id = items.size();
    if (rig->shadow.visible) items.push_back({kShadow, depth(rig->shadow.getWorldPosition()), id++, rig, -1});
    for (int j = 0; j < int(rig->thrusters.jets.size()); j++) {
      const ThrusterJet& jet = rig->thrusters.jets[j];
      items.push_back({ThrusterRenderer::nozzle, depth(jet.nozzle.getWorldPosition()), id++, rig, j});
      items.push_back({ThrusterRenderer::plume, depth(jet.plume.getWorldPosition()), id++, rig, j});
      items.push_back({ThrusterRenderer::halo, depth(jet.halo.getWorldPosition()), id++, rig, j});
    }
    const float origin = depth(glm::dvec3(0.0));  // world meshes keep an identity matrixWorld
    items.push_back({ThrusterRenderer::mirror, origin, id++, rig, -1});
    items.push_back({ThrusterRenderer::trail, origin, id++, rig, -1});
  }
  // three's reversePainterSortStable: renderOrder, then back to front, then id.
  std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) {
    if (a.order != b.order) return a.order < b.order;
    if (a.z != b.z) return a.z > b.z;
    return a.id < b.id;
  });
  for (const Item& item : items) {
    if (!item.rig) {
      sceneTransparent();
    } else if (item.order == kShadow) {
      renderer.draw(pass, target, item.rig->gpu->shadow, glm::mat4(item.rig->shadow.matrixWorld), item.rig->shadowMat);
    } else {
      thrusters_.draw(pass, ThrusterRenderer::Layer(item.order), item.rig->thrusters, item.jet, &item.rig->gpu->trail);
    }
  }
}

}  // namespace fnero
