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
// - Mesh uploads on construction; update() re-uploads (reallocating when it grows). Like any upload,
//   both must happen outside an open gfx::Pass.
// - InstancedMesh: setMatrixAt/setColorAt edit CPU copies; call upload() where TS sets
//   `instanceMatrix.needsUpdate` / `instanceColor.needsUpdate`. Colours default to white (no
//   instanceColor in three multiplies by 1 too). `count` = instances drawn (<= capacity()).
#include <cstdint>
#include <glm/glm.hpp>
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
  Geometry& rotateY(float angle);
  Geometry& rotateZ(float angle);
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
  Mesh(Device& dev, const Geometry& geometry);
  void update(const Geometry& geometry);

  Buffer vertices, indices;
  uint32_t vertexCount = 0, indexCount = 0;

 private:
  Device* dev_ = nullptr;
};

class InstancedMesh {
 public:
  InstancedMesh() = default;
  InstancedMesh(Device& dev, const Geometry& geometry, uint32_t count);
  void setMatrixAt(uint32_t index, const glm::mat4& matrix) { matrices_[index] = matrix; }
  void setColorAt(uint32_t index, const glm::vec3& color) { colors_[index] = color; }
  const glm::mat4& getMatrixAt(uint32_t index) const { return matrices_[index]; }
  void upload();
  uint32_t capacity() const { return uint32_t(matrices_.size()); }

  Mesh mesh;
  Buffer instanceMatrix, instanceColor;
  uint32_t count = 0;

 private:
  std::vector<glm::mat4> matrices_;
  std::vector<glm::vec3> colors_;
};

}  // namespace fnero::gfx
