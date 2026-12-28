#pragma once
// The slice of THREE.Object3D / Box3 the render ports need: a transform node with three's
// position / Euler XYZ rotation / scale, matrixWorld = parent.matrixWorld * compose(...), all in
// double like three's JS math. There is no scene graph: owners update children after parents.
#include <cstdint>
#include <glm/glm.hpp>
#include <limits>
#include <optional>

#include "gfx/mesh.h"

namespace fnero {

// new THREE.Color(hex): the sRGB hex converted to the linear working space, in double like three.
glm::dvec3 colorFromHex(uint32_t hex);

struct Quaternion {
  double x = 0, y = 0, z = 0, w = 1;
};

// Quaternion.setFromEuler(new Euler(x, y, z, 'XYZ'))
Quaternion quaternionFromEuler(const glm::dvec3& euler);
// Quaternion.setFromUnitVectors(from, to)
Quaternion quaternionFromUnitVectors(const glm::dvec3& from, const glm::dvec3& to);
// Matrix4.compose(position, quaternion, scale)
glm::dmat4 composeMatrix(const glm::dvec3& position, const Quaternion& q, const glm::dvec3& scale);
// Vector3.transformDirection(m): upper 3x3, then normalize.
glm::dvec3 transformDirection(const glm::dvec3& v, const glm::dmat4& m);

struct Object3D {
  glm::dvec3 position{0.0};
  glm::dvec3 rotation{0.0};  // Euler XYZ
  glm::dvec3 scale{1.0};
  // three keeps rotation and quaternion in sync; here a set quaternion replaces `rotation`
  // (only the plumes use Quaternion.setFromUnitVectors).
  std::optional<Quaternion> quaternion;
  bool visible = true;
  glm::dmat4 matrixWorld{1.0};

  glm::dmat4 matrix() const {
    return composeMatrix(position, quaternion ? *quaternion : quaternionFromEuler(rotation), scale);
  }
  // Object3D.updateMatrixWorld for this node only; parentWorld must already be current.
  void updateMatrixWorld(const glm::dmat4& parentWorld) { matrixWorld = parentWorld * matrix(); }
  void updateMatrixWorld() { matrixWorld = matrix(); }
  glm::dvec3 getWorldPosition() const { return glm::dvec3(matrixWorld[3]); }
};

// THREE.Box3 expanded precisely by a geometry under a world matrix (Box3.setFromObject(o, true)).
struct Box3 {
  glm::dvec3 min{std::numeric_limits<double>::infinity()};
  glm::dvec3 max{-std::numeric_limits<double>::infinity()};
  Box3& expandByGeometry(const gfx::Geometry& geometry, const glm::dmat4& matrixWorld);
};

}  // namespace fnero
