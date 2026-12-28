#include "render/object3d.h"

#include <algorithm>
#include <cmath>

namespace fnero {

namespace {
double srgbToLinear(double c) { return c < 0.04045 ? c * 0.0773993808 : std::pow(c * 0.9478672986 + 0.0521327014, 2.4); }
}  // namespace

glm::dvec3 colorFromHex(uint32_t hex) {
  return {srgbToLinear(((hex >> 16) & 255) / 255.0), srgbToLinear(((hex >> 8) & 255) / 255.0),
          srgbToLinear((hex & 255) / 255.0)};
}

Quaternion quaternionFromEuler(const glm::dvec3& e) {
  const double c1 = std::cos(e.x / 2), c2 = std::cos(e.y / 2), c3 = std::cos(e.z / 2);
  const double s1 = std::sin(e.x / 2), s2 = std::sin(e.y / 2), s3 = std::sin(e.z / 2);
  return {s1 * c2 * c3 + c1 * s2 * s3, c1 * s2 * c3 - s1 * c2 * s3, c1 * c2 * s3 + s1 * s2 * c3,
          c1 * c2 * c3 - s1 * s2 * s3};
}

Quaternion quaternionFromUnitVectors(const glm::dvec3& from, const glm::dvec3& to) {
  double r = glm::dot(from, to) + 1;
  Quaternion q;
  if (r < 1e-8) {
    // vFrom and vTo point in opposite directions
    r = 0;
    if (std::abs(from.x) > std::abs(from.z)) q = {-from.y, from.x, 0, r};
    else q = {0, -from.z, from.y, r};
  } else {
    q = {from.y * to.z - from.z * to.y, from.z * to.x - from.x * to.z, from.x * to.y - from.y * to.x, r};
  }
  double l = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
  if (l == 0) return {0, 0, 0, 1};
  l = 1 / l;
  return {q.x * l, q.y * l, q.z * l, q.w * l};
}

glm::dmat4 composeMatrix(const glm::dvec3& position, const Quaternion& q, const glm::dvec3& s) {
  const double x2 = q.x + q.x, y2 = q.y + q.y, z2 = q.z + q.z;
  const double xx = q.x * x2, xy = q.x * y2, xz = q.x * z2;
  const double yy = q.y * y2, yz = q.y * z2, zz = q.z * z2;
  const double wx = q.w * x2, wy = q.w * y2, wz = q.w * z2;
  glm::dmat4 m(1.0);
  m[0] = {(1 - (yy + zz)) * s.x, (xy + wz) * s.x, (xz - wy) * s.x, 0};
  m[1] = {(xy - wz) * s.y, (1 - (xx + zz)) * s.y, (yz + wx) * s.y, 0};
  m[2] = {(xz + wy) * s.z, (yz - wx) * s.z, (1 - (xx + yy)) * s.z, 0};
  m[3] = {position.x, position.y, position.z, 1};
  return m;
}

glm::dvec3 transformDirection(const glm::dvec3& v, const glm::dmat4& m) {
  const glm::dvec3 d(m[0][0] * v.x + m[1][0] * v.y + m[2][0] * v.z, m[0][1] * v.x + m[1][1] * v.y + m[2][1] * v.z,
                     m[0][2] * v.x + m[1][2] * v.y + m[2][2] * v.z);
  const double len = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
  return d * (1 / (len != 0 ? len : 1));
}

Box3& Box3::expandByGeometry(const gfx::Geometry& geometry, const glm::dmat4& e) {
  for (const glm::vec3& p : geometry.positions) {
    const double x = p.x, y = p.y, z = p.z;
    const double w = 1 / (e[0][3] * x + e[1][3] * y + e[2][3] * z + e[3][3]);
    const glm::dvec3 v((e[0][0] * x + e[1][0] * y + e[2][0] * z + e[3][0]) * w,
                       (e[0][1] * x + e[1][1] * y + e[2][1] * z + e[3][1]) * w,
                       (e[0][2] * x + e[1][2] * y + e[2][2] * z + e[3][2]) * w);
    min = glm::min(min, v);
    max = glm::max(max, v);
  }
  return *this;
}

}  // namespace fnero
