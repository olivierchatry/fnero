#include "render/object3d.h"

#include <cmath>

namespace fnero {

namespace {
double srgbToLinear(double c) { return c < 0.04045 ? c * 0.0773993808 : std::pow(c * 0.9478672986 + 0.0521327014, 2.4); }
}  // namespace

glm::dvec3 colorFromHex(uint32_t hex) {
  return {srgbToLinear(((hex >> 16) & 255) / 255.0), srgbToLinear(((hex >> 8) & 255) / 255.0),
          srgbToLinear((hex & 255) / 255.0)};
}

glm::dquat quaternionFromEuler(const glm::dvec3& e) {
  const glm::dvec3 c = glm::cos(e / 2.0), s = glm::sin(e / 2.0);
  return {c.x * c.y * c.z - s.x * s.y * s.z, s.x * c.y * c.z + c.x * s.y * s.z, c.x * s.y * c.z - s.x * c.y * s.z,
          c.x * c.y * s.z + s.x * s.y * c.z};
}

glm::dquat quaternionFromUnitVectors(const glm::dvec3& from, const glm::dvec3& to) {
  const double r = glm::dot(from, to) + 1;
  if (r >= 1e-8) return glm::normalize(glm::dquat(r, glm::cross(from, to)));
  // Opposite directions: half a turn around any axis across them.
  return glm::normalize(std::abs(from.x) > std::abs(from.z) ? glm::dquat(0, -from.y, from.x, 0) : glm::dquat(0, 0, -from.z, from.y));
}

glm::dmat4 composeMatrix(const glm::dvec3& position, const glm::dquat& q, const glm::dvec3& s) {
  const glm::dmat3 m = glm::mat3_cast(q);
  return {glm::dvec4(m[0] * s.x, 0), glm::dvec4(m[1] * s.y, 0), glm::dvec4(m[2] * s.z, 0), glm::dvec4(position, 1)};
}

glm::dvec3 transformDirection(const glm::dvec3& v, const glm::dmat4& m) { return glm::normalize(glm::dmat3(m) * v); }

}  // namespace fnero
