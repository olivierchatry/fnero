#include "gfx/math.h"

#include <cmath>
#include <glm/gtc/matrix_transform.hpp>

namespace fnero::gfx {

glm::vec3 srgbToLinear(glm::vec3 c) {
  auto f = [](float v) { return v < 0.04045f ? v * 0.0773993808f : std::pow(v * 0.9478672986f + 0.0521327014f, 2.4f); };
  return {f(c.r), f(c.g), f(c.b)};
}

glm::vec3 hexColor(uint32_t hex) {
  return srgbToLinear(glm::vec3((hex >> 16) & 255, (hex >> 8) & 255, hex & 255) / 255.0f);
}

glm::mat4 compose(const glm::vec3& position, const glm::quat& quaternion, const glm::vec3& scale) {
  glm::mat4 m = glm::mat4_cast(quaternion);
  m[0] *= scale.x;
  m[1] *= scale.y;
  m[2] *= scale.z;
  m[3] = glm::vec4(position, 1.0f);
  return m;
}

glm::quat eulerXYZ(float x, float y, float z) {
  return glm::angleAxis(x, glm::vec3(1, 0, 0)) * glm::angleAxis(y, glm::vec3(0, 1, 0)) *
         glm::angleAxis(z, glm::vec3(0, 0, 1));
}

Camera::Camera(float fov_, float aspect_, float near_, float far_) : fov(fov_), aspect(aspect_), near(near_), far(far_) {
  updateProjectionMatrix();
}

void Camera::makeOrthographic(float l, float r, float t, float b, float n, float f) {
  left = l, right = r, top = t, bottom = b, near = n, far = f;
  isOrthographic = true;
  updateProjectionMatrix();
}

void Camera::lookAt(const glm::vec3& target) {
  // Matrix4.lookAt(eye, target, up) as used by Object3D.lookAt for cameras and lights.
  glm::vec3 z = position - target;
  if (glm::dot(z, z) == 0) z.z = 1;
  z = glm::normalize(z);
  glm::vec3 x = glm::cross(up, z);
  if (glm::dot(x, x) == 0) {
    if (std::abs(up.z) == 1) z.x += 0.0001f;
    else z.z += 0.0001f;
    z = glm::normalize(z);
    x = glm::cross(up, z);
  }
  x = glm::normalize(x);
  const glm::vec3 y = glm::cross(z, x);
  quaternion = glm::quat_cast(glm::mat3(x, y, z));
}

void Camera::updateProjectionMatrix() {
  projectionMatrix = isOrthographic ? glm::orthoRH_ZO(left, right, bottom, top, near, far)
                                    : glm::perspectiveRH_ZO(glm::radians(fov), aspect, near, far);
  projectionMatrixInverse = glm::inverse(projectionMatrix);
}

void Camera::updateMatrixWorld() {
  matrixWorld = compose(position, quaternion, glm::vec3(1.0f));
  matrixWorldInverse = glm::inverse(matrixWorld);
}

glm::vec3 Camera::getWorldDirection() const { return -glm::normalize(glm::vec3(matrixWorld[2])); }

glm::vec3 Camera::project(const glm::vec3& world) const {
  const glm::vec4 clip = projectionMatrix * matrixWorldInverse * glm::vec4(world, 1.0f);
  return glm::vec3(clip) / clip.w;
}

}  // namespace fnero::gfx
