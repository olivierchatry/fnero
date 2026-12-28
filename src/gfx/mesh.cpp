#include "gfx/mesh.h"

#include <cmath>
#include <glm/gtc/matrix_transform.hpp>

#include "gfx/device.h"

namespace fnero::gfx {

namespace {

constexpr float kPi = 3.14159265358979323846f;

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
Geometry& Geometry::rotateY(float a) { return applyMatrix4(glm::rotate(glm::mat4(1.0f), a, {0, 1, 0})); }
Geometry& Geometry::rotateZ(float a) { return applyMatrix4(glm::rotate(glm::mat4(1.0f), a, {0, 0, 1})); }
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

Mesh::Mesh(Device& dev, const Geometry& geometry) : dev_(&dev) { update(geometry); }

void Mesh::update(const Geometry& geo) {
  std::vector<Vertex> verts(geo.positions.size());
  for (size_t i = 0; i < verts.size(); i++) {
    verts[i].position = geo.positions[i];
    verts[i].normal = i < geo.normals.size() ? geo.normals[i] : glm::vec3(0.0f);
    verts[i].color = i < geo.colors.size() ? geo.colors[i] : glm::vec4(1.0f);
    verts[i].uv = i < geo.uvs.size() ? geo.uvs[i] : glm::vec2(0.0f);
  }
  vertexCount = uint32_t(verts.size());
  indexCount = uint32_t(geo.indices.size());
  const uint32_t vbytes = uint32_t(verts.size() * sizeof(Vertex));
  const uint32_t ibytes = uint32_t(geo.indices.size() * sizeof(uint32_t));
  if (vbytes > vertices.size()) vertices = Buffer(*dev_, SDL_GPU_BUFFERUSAGE_VERTEX, vbytes);
  if (ibytes > indices.size()) indices = Buffer(*dev_, SDL_GPU_BUFFERUSAGE_INDEX, ibytes);
  vertices.upload(verts.data(), vbytes);
  if (ibytes) indices.upload(geo.indices.data(), ibytes);
}

InstancedMesh::InstancedMesh(Device& dev, const Geometry& geometry, uint32_t capacity)
    : mesh(dev, geometry),
      instanceMatrix(dev, SDL_GPU_BUFFERUSAGE_VERTEX, std::max(1u, capacity) * 64),
      instanceColor(dev, SDL_GPU_BUFFERUSAGE_VERTEX, std::max(1u, capacity) * 12),
      count(capacity),
      matrices_(std::max(1u, capacity), glm::mat4(1.0f)),
      colors_(std::max(1u, capacity), glm::vec3(1.0f)) {
  upload();
}

void InstancedMesh::upload() {
  instanceMatrix.upload(matrices_.data(), uint32_t(matrices_.size() * sizeof(glm::mat4)));
  instanceColor.upload(colors_.data(), uint32_t(colors_.size() * sizeof(glm::vec3)));
}

}  // namespace fnero::gfx
