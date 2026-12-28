#pragma once
// three.js math conventions for the renderer: right-handed, Y up, cameras look down -Z.
//
// Contract:
// - hexColor(0xRRGGBB) = THREE.Color(hex): the hex is sRGB, the result is linear (three's working
//   colour space). Vertex colours / setColorAt values are already linear and pass through unchanged.
// - compose(position, quaternion, scale) = Matrix4.compose; eulerXYZ(x, y, z) = Quaternion from
//   Euler(x, y, z, 'XYZ') (what `dummy.rotation.set()` feeds).
// - Camera = PerspectiveCamera(fov in degrees, aspect, near, far) or, with makeOrthographic(),
//   OrthographicCamera. Call updateProjectionMatrix() after changing fov/aspect/near/far and
//   updateMatrixWorld() after moving it. lookAt() orients -Z toward the target using `up`.
//   Projection is zero-to-one depth (SDL_GPU clip space): NDC z and depth-buffer values are in [0, 1]
//   instead of three's [-1, 1]; x/y NDC match three (y up). project() returns that NDC.
#include <cstdint>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

namespace fnero::gfx {

glm::vec3 hexColor(uint32_t hex);
glm::vec3 srgbToLinear(glm::vec3 srgb);
glm::mat4 compose(const glm::vec3& position, const glm::quat& quaternion, const glm::vec3& scale);
glm::quat eulerXYZ(float x, float y, float z);

class Camera {
 public:
  Camera() { updateProjectionMatrix(); }
  Camera(float fov, float aspect, float near, float far);  // PerspectiveCamera
  void makeOrthographic(float left, float right, float top, float bottom, float near, float far);

  float fov = 50, aspect = 1, near = 0.1f, far = 2000;
  float left = -1, right = 1, top = 1, bottom = -1;
  bool isOrthographic = false;
  glm::vec3 position{0.0f};
  glm::quat quaternion{1, 0, 0, 0};
  glm::vec3 up{0, 1, 0};

  void lookAt(const glm::vec3& target);
  void updateProjectionMatrix();
  void updateMatrixWorld();
  glm::vec3 getWorldDirection() const;
  glm::vec3 project(const glm::vec3& world) const;

  glm::mat4 projectionMatrix{1.0f}, projectionMatrixInverse{1.0f};
  glm::mat4 matrixWorld{1.0f}, matrixWorldInverse{1.0f};
};

}  // namespace fnero::gfx
