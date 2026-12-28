#include "ui/machine_preview.h"

#include <algorithm>
#include <cmath>
#include <numbers>

#include "gfx/device.h"
#include "gfx/pass.h"
#include "shaders/env_room_frag.h"

namespace fnero::ui {

namespace {
// three r188 WebGLRenderer.setProgram: MeshStandardMaterials without their own envMap take
// scene.environmentIntensity as envMapIntensity.
constexpr float kEnvironmentIntensity = 0.32f;
}  // namespace

MachineTurntablePreview::MachineTurntablePreview(gfx::Device& dev)
    : dev_(dev),
      // Supersample the fine panel lines even on a 1x display.
      hdr_(dev, {kCanvasWidth * 2, kCanvasHeight * 2, gfx::kHdrFormat, true, SDL_GPU_SAMPLECOUNT_4}),
      ldr_(dev, {kCanvasWidth * 2, kCanvasHeight * 2, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, false}),
      renderer_(dev),
      environment_(dev),
      output_(dev, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM),
      camera_(42, float(kCanvasWidth) / float(kCanvasHeight), 0.1f, 100),
      machines_(dev, hdr_) {
  // IBL so the clear-coated PBR hull reads like a showroom paint job.
  // new PMREMGenerator(renderer).fromScene(new RoomEnvironment(), 0.04)
  environment_.fromShader(FNERO_SHADER(env_room_frag), nullptr, 0, 0.04f);
  output_.unpremultiply = true;  // ImGui::Image blends straight alpha
  camera_.position = {0, 6.6f, 11.8f};
  camera_.lookAt({0, 1.2f, 0});
  camera_.updateMatrixWorld();

  lights_.hemisphere = gfx::HemisphereLight{gfx::hexColor(0xd8f0ff), gfx::hexColor(0x1a1e38), 1.2f};
  lights_.directional = gfx::DirectionalLight{gfx::hexColor(0xffffff), 1.8f, {6, 10, 8}, {0, 0, 0}};
  gfx::PointLight rim;
  rim.color = gfx::hexColor(0x00e5ff);
  rim.intensity = 3.0f;
  rim.distance = 20;
  rim.position = {-5, 3, -5};
  lights_.points.push_back(rim);

  // Subtle voxel holographic pedestal disc
  base_ = gfx::Mesh(dev, gfx::cylinderGeometry(4.5f, 4.65f, 0.35f, 16));
  baseMat_.color = gfx::hexColor(0x162238);
  baseMat_.emissive = gfx::hexColor(0x005588);
  baseMat_.emissiveIntensity = 0.45f;
  baseMat_.roughness = 0.4f;
  baseMat_.metalness = 0.6f;
  baseMat_.envMapIntensity = kEnvironmentIntensity;
}

MachineTurntablePreview::~MachineTurntablePreview() = default;

void MachineTurntablePreview::setMachine(const FZeroRomData& rom, int machineIndex) {
  if (currentRom_ == &rom && machineIndex_ == machineIndex) return;
  machineIndex_ = machineIndex;
  currentRom_ = &rom;
  angle_ = std::numbers::pi + 0.68;
  currentRig_ = buildVoxelHovercraft(rom, 4 + machineIndex);
  currentRig_->hullMat.envMapIntensity = kEnvironmentIntensity;
  currentRig_->body.position.y = 0.65;
}

void MachineTurntablePreview::start() {
  if (active_) return;
  active_ = true;
  last_ = -1;
}

void MachineTurntablePreview::stop() { active_ = false; }

void MachineTurntablePreview::frame(double nowSec) {
  if (!active_) return;
  if (last_ >= 0) angle_ += std::min(0.05, nowSec - last_) * 0.72;
  last_ = nowSec;
  renderOnce(nowSec);
}

void MachineTurntablePreview::renderOnce(double nowSec) {
  if (currentRig_) {
    VoxelHovercraftRig& rig = *currentRig_;
    rig.root.rotation.y = angle_;
    rig.body.position.y = 0.72 + std::sin(angle_ * 3.0) * 0.14;
    rig.setThrust(0, false, nowSec, -1);  // no road under the pedestal: no reflection
    rig.updateMatrixWorld();
    machines_.upload(rig);
  }
  {
    gfx::Pass pass(dev_, hdr_, {glm::vec4(0.0f), 1.0f});  // alpha: true, clear alpha 0
    pass.setCamera(camera_);
    renderer_.setLights(pass, lights_, &environment_, nullptr);
    glm::mat4 baseModel(1.0f);
    baseModel[3].y = -0.35f;
    renderer_.draw(pass, hdr_, base_, baseModel, baseMat_);
    if (currentRig_) {
      machines_.drawOpaque(pass, hdr_, renderer_, *currentRig_);
      const VoxelHovercraftRig* rigs[] = {currentRig_.get()};
      machines_.drawTransparent(pass, hdr_, renderer_, camera_, rigs);
    }
  }
  gfx::Pass out(dev_, ldr_, {glm::vec4(0.0f)});
  output_.render(out, hdr_.color);
}

}  // namespace fnero::ui
