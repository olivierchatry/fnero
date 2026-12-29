#include "gfx/mesh.h"

#include <cmath>
#include <glm/gtc/matrix_transform.hpp>
#include <numbers>

#include "gfx/device.h"

namespace fnero::gfx {

namespace {

constexpr float kPi = std::numbers::pi_v<float>;

struct Vertex {
  glm::vec3 position, normal;
  glm::vec4 color;
  glm::vec2 uv;
};
static_assert(sizeof(Vertex) == 48, "matches the mesh layout in pipeline.cpp");

}  // namespace

Geometry& Geometry::applyMatrix4(const glm::mat4& m) {
  const glm::mat3 n = glm::transpose(glm::inverse(glm::mat3(m)));
  for (auto& p : positions) p = glm::vec3(m * glm::vec4(p, 1.0f));
  for (auto& v : normals) v = glm::normalize(n * v);
  return *this;
}
Geometry& Geometry::rotateX(float a) { return applyMatrix4(glm::rotate(glm::mat4(1.0f), a, {1, 0, 0})); }
Geometry& Geometry::translate(float x, float y, float z) {
  return applyMatrix4(glm::translate(glm::mat4(1.0f), {x, y, z}));
}
Geometry& Geometry::scale(float x, float y, float z) { return applyMatrix4(glm::scale(glm::mat4(1.0f), {x, y, z})); }

Geometry boxGeometry(float width, float height, float depth) {
  Geometry g;
  // BoxGeometry.buildPlane with one segment per side; u/v/w are axis indices.
  auto buildPlane = [&](int u, int v, int w, float udir, float vdir, float pw, float ph, float pd) {
    const uint32_t base = uint32_t(g.positions.size());
    for (int iy = 0; iy < 2; iy++) {
      const float y = iy * ph - ph / 2;
      for (int ix = 0; ix < 2; ix++) {
        const float x = ix * pw - pw / 2;
        glm::vec3 p(0.0f), n(0.0f);
        p[u] = x * udir;
        p[v] = y * vdir;
        p[w] = pd / 2;
        n[w] = pd > 0 ? 1.0f : -1.0f;
        g.positions.push_back(p);
        g.normals.push_back(n);
        g.uvs.push_back({float(ix), 1.0f - float(iy)});
      }
    }
    const uint32_t a = base, b = base + 2, c = base + 3, d = base + 1;
    g.indices.insert(g.indices.end(), {a, b, d, b, c, d});
  };
  buildPlane(2, 1, 0, -1, -1, depth, height, width);   // px
  buildPlane(2, 1, 0, 1, -1, depth, height, -width);   // nx
  buildPlane(0, 2, 1, 1, 1, width, depth, height);     // py
  buildPlane(0, 2, 1, 1, -1, width, depth, -height);   // ny
  buildPlane(0, 1, 2, 1, -1, width, height, depth);    // pz
  buildPlane(0, 1, 2, -1, -1, width, height, -depth);  // nz
  return g;
}

Geometry planeGeometry(float width, float height) {
  Geometry g;
  for (int iy = 0; iy < 2; iy++)
    for (int ix = 0; ix < 2; ix++) {
      g.positions.push_back({ix * width - width / 2, -(iy * height - height / 2), 0});
      g.normals.push_back({0, 0, 1});
      g.uvs.push_back({float(ix), 1.0f - float(iy)});
    }
  g.indices = {0, 2, 1, 2, 3, 1};
  return g;
}

Geometry circleGeometry(float radius, int segments) {
  Geometry g;
  segments = std::max(3, segments);
  g.positions.push_back({0, 0, 0});
  g.normals.push_back({0, 0, 1});
  g.uvs.push_back({0.5f, 0.5f});
  for (int s = 0; s <= segments; s++) {
    const float segment = float(s) / segments * 2 * kPi;
    const glm::vec3 p(radius * std::cos(segment), radius * std::sin(segment), 0);
    g.positions.push_back(p);
    g.normals.push_back({0, 0, 1});
    g.uvs.push_back({(p.x / radius + 1) / 2, (p.y / radius + 1) / 2});
  }
  for (uint32_t i = 1; i <= uint32_t(segments); i++) g.indices.insert(g.indices.end(), {i, i + 1, 0});
  return g;
}

Geometry cylinderGeometry(float radiusTop, float radiusBottom, float height, int radialSegments, int heightSegments,
                          bool openEnded) {
  Geometry g;
  const float halfHeight = height / 2;
  uint32_t index = 0;
  std::vector<std::vector<uint32_t>> indexArray;
  const float slope = (radiusBottom - radiusTop) / height;
  for (int y = 0; y <= heightSegments; y++) {
    std::vector<uint32_t> row;
    const float v = float(y) / heightSegments;
    const float radius = v * (radiusBottom - radiusTop) + radiusTop;
    for (int x = 0; x <= radialSegments; x++) {
      const float u = float(x) / radialSegments;
      const float theta = u * 2 * kPi;
      const float sinTheta = std::sin(theta), cosTheta = std::cos(theta);
      g.positions.push_back({radius * sinTheta, -v * height + halfHeight, radius * cosTheta});
      g.normals.push_back(glm::normalize(glm::vec3(sinTheta, slope, cosTheta)));
      g.uvs.push_back({u, 1 - v});
      row.push_back(index++);
    }
    indexArray.push_back(row);
  }
  for (int x = 0; x < radialSegments; x++)
    for (int y = 0; y < heightSegments; y++) {
      const uint32_t a = indexArray[y][x], b = indexArray[y + 1][x], c = indexArray[y + 1][x + 1], d = indexArray[y][x + 1];
      if (radiusTop > 0 || y != 0) g.indices.insert(g.indices.end(), {a, b, d});
      if (radiusBottom > 0 || y != heightSegments - 1) g.indices.insert(g.indices.end(), {b, c, d});
    }
  auto generateCap = [&](bool top) {
    const uint32_t centerIndexStart = index;
    const float radius = top ? radiusTop : radiusBottom;
    const float sign = top ? 1.0f : -1.0f;
    for (int x = 1; x <= radialSegments; x++) {
      g.positions.push_back({0, halfHeight * sign, 0});
      g.normals.push_back({0, sign, 0});
      g.uvs.push_back({0.5f, 0.5f});
      index++;
    }
    const uint32_t centerIndexEnd = index;
    for (int x = 0; x <= radialSegments; x++) {
      const float theta = float(x) / radialSegments * 2 * kPi;
      const float cosTheta = std::cos(theta), sinTheta = std::sin(theta);
      g.positions.push_back({radius * sinTheta, halfHeight * sign, radius * cosTheta});
      g.normals.push_back({0, sign, 0});
      g.uvs.push_back({cosTheta * 0.5f + 0.5f, sinTheta * 0.5f * sign + 0.5f});
      index++;
    }
    for (uint32_t x = 0; x < uint32_t(radialSegments); x++) {
      const uint32_t c = centerIndexStart + x, i = centerIndexEnd + x;
      if (top) g.indices.insert(g.indices.end(), {i, i + 1, c});
      else g.indices.insert(g.indices.end(), {i + 1, i, c});
    }
  };
  if (!openEnded) {
    if (radiusTop > 0) generateCap(true);
    if (radiusBottom > 0) generateCap(false);
  }
  return g;
}

Geometry sphereGeometry(float radius, int widthSegments, int heightSegments) {
  Geometry g;
  widthSegments = std::max(3, widthSegments);
  heightSegments = std::max(2, heightSegments);
  uint32_t index = 0;
  std::vector<std::vector<uint32_t>> grid;
  for (int iy = 0; iy <= heightSegments; iy++) {
    std::vector<uint32_t> row;
    const float v = float(iy) / heightSegments;
    const float theta = v * kPi;
    const float y = radius * std::cos(theta);
    const float ringRadius = std::sqrt(std::max(0.0f, radius * radius - y * y));
    float uOffset = 0;
    if (iy == 0) uOffset = 0.5f / widthSegments;
    else if (iy == heightSegments) uOffset = -0.5f / widthSegments;
    for (int ix = 0; ix <= widthSegments; ix++) {
      const float u = float(ix) / widthSegments;
      const float phi = u * 2 * kPi;
      const glm::vec3 p(-ringRadius * std::cos(phi), y, ringRadius * std::sin(phi));
      g.positions.push_back(p);
      g.normals.push_back(glm::normalize(p));
      g.uvs.push_back({u + uOffset, 1 - v});
      row.push_back(index++);
    }
    grid.push_back(row);
  }
  for (int iy = 0; iy < heightSegments; iy++)
    for (int ix = 0; ix < widthSegments; ix++) {
      const uint32_t a = grid[iy][ix + 1], b = grid[iy][ix], c = grid[iy + 1][ix], d = grid[iy + 1][ix + 1];
      if (iy != 0) g.indices.insert(g.indices.end(), {a, b, d});
      if (iy != heightSegments - 1) g.indices.insert(g.indices.end(), {b, c, d});
    }
  return g;
}

// The triangles of `geo`, sector by sector, in their old order inside each.
static std::vector<uint32_t> sortIntoSectors(const Geometry& geo, std::vector<Mesh::Sector>& sectors) {
  constexpr float SIZE = 64;  // world units
  const auto ground = [](const glm::vec3& p) { return glm::vec2(p.x, p.z); };
  glm::vec3 low(INFINITY), high(-INFINITY);
  for (const glm::vec3& p : geo.positions) low = glm::min(low, p), high = glm::max(high, p);
  const glm::ivec2 grid = glm::ivec2(ground(high - low) / SIZE) + 1;
  if (grid == glm::ivec2(1)) {
    sectors = {{0, uint32_t(geo.indices.size()), low, high}};
    return geo.indices;
  }
  sectors.resize(size_t(grid.x) * grid.y);
  const auto sectorOf = [&](size_t triangle) -> Mesh::Sector& {  // the one of its first corner
    const glm::ivec2 at(ground(geo.positions[geo.indices[triangle]] - low) / SIZE);
    return sectors[size_t(at.y) * grid.x + at.x];
  };
  for (size_t t = 0; t < geo.indices.size(); t += 3) sectorOf(t).indexCount += 3;
  uint32_t first = 0;
  for (Mesh::Sector& s : sectors) s.firstIndex = first, first += s.indexCount, s.indexCount = 0;
  std::vector<uint32_t> sorted(geo.indices.size());
  for (size_t t = 0; t < geo.indices.size(); t += 3) {
    Mesh::Sector& s = sectorOf(t);
    for (size_t i = t; i < t + 3; i++) {
      const glm::vec3& p = geo.positions[geo.indices[i]];
      s.low = glm::min(s.low, p), s.high = glm::max(s.high, p);
      sorted[s.firstIndex + s.indexCount++] = geo.indices[i];
    }
  }
  std::erase_if(sectors, [](const Mesh::Sector& s) { return s.indexCount == 0; });
  return sorted;
}

Mesh::Mesh(Device& dev, const Geometry& geo, bool cull)
    : vertices(dev, SDL_GPU_BUFFERUSAGE_VERTEX, uint32_t(geo.positions.size() * sizeof(Vertex))),
      vertexCount(uint32_t(geo.positions.size())),
      indexCount(uint32_t(geo.indices.size())) {
  update(geo);
  if (!indexCount) return;
  indices = Buffer(dev, SDL_GPU_BUFFERUSAGE_INDEX, indexCount * uint32_t(sizeof(uint32_t)));
  indices.upload(cull ? sortIntoSectors(geo, sectors).data() : geo.indices.data(), indices.size());
}

void Mesh::update(const Geometry& geo) {
  sectors.clear();  // no longer where the vertices are
  std::vector<Vertex> verts(vertexCount);
  for (size_t i = 0; i < verts.size(); i++) {
    verts[i].position = geo.positions[i];
    verts[i].normal = i < geo.normals.size() ? geo.normals[i] : glm::vec3(0.0f);
    verts[i].color = i < geo.colors.size() ? geo.colors[i] : glm::vec4(1.0f);
    verts[i].uv = i < geo.uvs.size() ? geo.uvs[i] : glm::vec2(0.0f);
  }
  vertices.upload(verts.data(), uint32_t(verts.size() * sizeof(Vertex)));
}

InstancedMesh::InstancedMesh(Device& dev, const Geometry& geometry, uint32_t capacity)
    : mesh(dev, geometry, false),
      instanceMatrix(dev, SDL_GPU_BUFFERUSAGE_VERTEX, std::max(1u, capacity) * uint32_t(sizeof(glm::mat4))),
      instanceColor(dev, SDL_GPU_BUFFERUSAGE_VERTEX, std::max(1u, capacity) * uint32_t(sizeof(glm::vec3))) {
  const std::vector<glm::vec3> white(capacity, glm::vec3(1.0f));
  instanceColor.upload(white.data(), uint32_t(white.size() * sizeof(glm::vec3)));
}

void InstancedMesh::upload(std::span<const glm::mat4> matrices, std::span<const glm::vec3> colors) {
  count = uint32_t(matrices.size());
  instanceMatrix.upload(matrices.data(), uint32_t(matrices.size_bytes()));
  instanceColor.upload(colors.data(), uint32_t(colors.size_bytes()));
}

}  // namespace fnero::gfx
