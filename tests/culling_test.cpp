// Pass::drawVisible leaves out only what the camera cannot see.
#include <doctest/doctest.h>

#include <cstring>
#include <glm/gtc/matrix_transform.hpp>
#include <utility>

#include "gfx/capture.h"
#include "gfx/material.h"
#include "gfx/mesh.h"
#include "gfx/pass.h"
#include "headless_gpu.h"

using namespace fnero;

TEST_CASE("the sectors of a mesh out of view are skipped, and nothing else") {
  HeadlessGpu gpu;
  gfx::Device& dev = gpu.dev;
  if (!dev.gpu) {
    MESSAGE("skipped, no GPU here: " << SDL_GetError());
    return;
  }
  // A floor of 40 x 40 tiles, each of its own colour.
  gfx::Geometry floor;
  for (int z = 0; z < 40; z++)
    for (int x = 0; x < 40; x++) {
      const uint32_t base = uint32_t(floor.positions.size());
      for (int k = 0; k < 4; k++) {
        floor.positions.push_back({(x + (k & 1)) * 10, 0, (z + (k >> 1)) * 10});
        floor.colors.push_back({x / 40.0f, z / 40.0f, (x + z) % 2 ? 0.2f : 1.0f, 1});
      }
      for (uint32_t i : {0, 2, 1, 1, 2, 3}) floor.indices.push_back(base + i);
    }
  const gfx::Mesh mesh(dev, floor);
  CHECK(mesh.sectors.size() == 49);
  gfx::Mesh whole(dev, floor);  // the same, in a box that is always in view
  whole.sectors = {{0, whole.indexCount, glm::vec3(-1e6f), glm::vec3(1e6f)}};

  gfx::MeshRenderer renderer(dev);
  gfx::RenderTarget target(dev, {200, 120, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, true});
  gfx::BasicMaterial material;
  material.vertexColors = true;
  const auto picture = [&](const gfx::Mesh& m, const gfx::Camera& camera) {
    {
      gfx::Pass pass(dev, target, SDL_GPU_LOADOP_CLEAR);
      pass.setCamera(camera);
      renderer.draw(pass, target, m, glm::translate(glm::mat4(1.0f), {-200, 0, -200}), material);
    }
    return gfx::downloadTexture(dev, target.color);
  };
  gfx::Mesh moved(dev, floor);  // its sectors would be where the floor was
  moved.update(floor);
  gfx::Geometry loose = floor;  // no indices, so no sectors either
  loose.indices.clear(), loose.positions.clear(), loose.colors.clear();
  for (const uint32_t i : floor.indices) loose.positions.push_back(floor.positions[i]), loose.colors.push_back(floor.colors[i]);
  const gfx::Mesh plain(dev, loose);
  CHECK(moved.sectors.empty());
  CHECK(plain.sectors.empty());

  for (const glm::vec3& at : {glm::vec3(0, 5, 0), glm::vec3(-190, 40, 90), glm::vec3(260, 3, 10)})
    for (const glm::vec3& way : {glm::vec3(1, -0.1f, 0), glm::vec3(-0.6f, -0.3f, 0.7f), glm::vec3(0.1f, -1, 0.1f)})
      for (const bool ortho : {false, true}) {
        const float from = at.x, toward = way.x;
        CAPTURE(from);
        CAPTURE(toward);
        CAPTURE(ortho);
        gfx::Camera camera(60, 200.0f / 120, 0.5f, 300);
        if (ortho) camera.makeOrthographic(-50, 50, 30, -30, 0.5f, 100);
        camera.position = at;
        camera.lookAt(at + way);
        camera.updateMatrixWorld();
        const std::vector<uint8_t> full = picture(whole, camera);
        for (const gfx::Mesh* m : {&mesh, &std::as_const(moved), &plain}) {
          const std::vector<uint8_t> seen = picture(*m, camera);
          REQUIRE(seen.size() == full.size());
          size_t different = 0;
          for (size_t i = 0; i < full.size(); i += 4) different += std::memcmp(&full[i], &seen[i], 4) != 0;
          CHECK(different <= 5);  // a GPU may round an edge differently in another draw call
        }
      }
}
