#pragma once
// A box around geometries under their world matrices.
#include <glm/glm.hpp>
#include <limits>

#include "gfx/mesh.h"

struct Box3 {
  glm::dvec3 min{std::numeric_limits<double>::infinity()};
  glm::dvec3 max{-std::numeric_limits<double>::infinity()};

  void expandByGeometry(const fnero::gfx::Geometry& geometry, const glm::dmat4& world) {
    for (const glm::vec3& p : geometry.positions) {
      const glm::dvec3 v(world * glm::dvec4(p, 1.0));
      min = glm::min(min, v);
      max = glm::max(max, v);
    }
  }
};
