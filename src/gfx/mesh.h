#pragma once
// gfx::Geometry / gfx::Mesh / gfx::InstancedMesh — THREE.BufferGeometry, its GPU copy, and
// THREE.InstancedMesh's per-instance data.
//
// Contract:
// - Geometry holds three's standard attributes. Missing normals/uvs are zero, missing colours white
//   (alpha 1). A 3-component three colour attribute is stored with alpha 1. Any custom vec3/vec4
//   attribute (e.g. thrusters' aDir/aST) may be stored in `normals`/`colors`; the shader reads it at
//   that location under its own name (see shaders/common.glsl). indices may be empty (non-indexed).
// - The builders reproduce three's vertex order, normals and uvs (uv v = 1 at the top, as in three).
// - Mesh uploads on construction; update() streams new vertices for the same triangles. Like any upload,
//   both must happen outside an open gfx::Pass.
// - InstancedMesh draws the instances of the last upload(), none before it.
#include <cmath>
#include <cstdint>
#include <glm/glm.hpp>
#include <span>
#include <vector>

#include "gfx/resources.h"

namespace fnero::gfx {

struct Geometry {
  std::vector<glm::vec3> positions, normals;
  std::vector<glm::vec4> colors;
  std::vector<glm::vec2> uvs;
  std::vector<uint32_t> indices;

  Geometry& applyMatrix4(const glm::mat4& m);  // positions by m, normals by its normal matrix
  Geometry& rotateX(float angle);
  Geometry& translate(float x, float y, float z);
  Geometry& scale(float x, float y, float z);
};

Geometry boxGeometry(float width = 1, float height = 1, float depth = 1);
Geometry planeGeometry(float width = 1, float height = 1);
Geometry circleGeometry(float radius = 1, int segments = 32);
Geometry cylinderGeometry(float radiusTop = 1, float radiusBottom = 1, float height = 1, int radialSegments = 32,
                          int heightSegments = 1, bool openEnded = false);
Geometry sphereGeometry(float radius = 1, int widthSegments = 32, int heightSegments = 16);

class Mesh {
 public:
  Mesh() = default;
  Mesh(Device& dev, const Geometry& geometry, bool cull = true);  // cull: build the sectors
  void update(const Geometry& geometry);  // same vertex count, `indices` are ignored

  Buffer vertices, indices;
  uint32_t vertexCount = 0, indexCount = 0;

  // The indices are sorted into square sectors, so that Pass::drawVisible() can skip those out of view.
  // None without `cull` or indices, or after an update(): the mesh is drawn whole.
  struct Sector {
    uint32_t firstIndex = 0, indexCount = 0;
    glm::vec3 low{INFINITY}, high{-INFINITY};
  };
  std::vector<Sector> sectors;
};

class InstancedMesh {
 public:
  InstancedMesh() = default;
  InstancedMesh(Device& dev, const Geometry& geometry, uint32_t capacity);
  // colors: one per matrix, or none to keep those of the last upload (white at first).
  void upload(std::span<const glm::mat4> matrices, std::span<const glm::vec3> colors = {});

  Mesh mesh;
  Buffer instanceMatrix, instanceColor;
  uint32_t count = 0;
};

}  // namespace fnero::gfx
