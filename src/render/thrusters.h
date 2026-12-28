#pragma once
// Port of src/render/thrusters.ts.
//
// Split along the line the TS tests exercise:
// - Thrusters (pure logic, no GPU): the jet groups parented to the hull, the live engine colour and
//   uniform values, the mirror's nozzle/axis/deck uniforms and the world-space trail ribbons
//   (`trail`: the same position / aDir / aST Float32 arrays and index list as the TS geometry).
//   update() is the TS `update` closure.
// - ThrusterRenderer (GPU): the five ShaderMaterials (shaders/thruster_{mirror,nozzle,trail,plume,
//   halo}.{vert,frag}, 1:1 ports of the TS GLSL strings) and their shared geometries. It draws one
//   renderOrder layer of a Thrusters at a time; MachineRenderer (voxel_machines.h) sorts the layers.
//   The TS `encode()` (tone mapping + sRGB for the showroom canvas) compiles to nothing in the
//   race's linear HDR target, which is the only target here, so it is not ported.
#include <SDL3/SDL.h>

#include <array>
#include <cstdint>
#include <glm/glm.hpp>
#include <span>
#include <vector>

#include "gfx/mesh.h"
#include "gfx/pass.h"
#include "gfx/pipeline.h"
#include "gfx/resources.h"
#include "render/object3d.h"
#include "rom/sprite_hull.h"

namespace fnero {

inline constexpr int MAX_JETS = 4;
inline constexpr int TRAIL_POINTS = 32;
inline constexpr double FLAME_RADIUS = 0.34;  // world units; bigger bells stay visible around their jet
inline constexpr int PETALS = 16;             // per nozzle: 8 flaps over the 8 seals that fill their gaps
inline constexpr double PETAL_LENGTH = 1.1;   // in rim radii, like every nozzle measure below

/** Plasma hue from the hull paint (linear working colour, like THREE.Color). */
glm::dvec3 engineTint(uint32_t paint);

// One THREE.Group per ROM jet, parented to the hull's body, with its three meshes.
struct ThrusterJet : Object3D {
  Object3D nozzle;  // renderOrder 2, CircleGeometry(1, 32)
  Object3D plume;   // renderOrder 4, BoxGeometry(2, 2, 1).translate(0, 0, 0.5); quaternion follows the wake
  Object3D halo;    // renderOrder 5, PlaneGeometry(8, 8)
};

class Thrusters {
 public:
  Thrusters() = default;
  // createThrusters(): body must be a direct child of root. Both must outlive this object.
  Thrusters(Object3D& root, Object3D& body, std::span<const Jet> specs, double unit, double scale, uint32_t paint);

  /**
   * throttle ≈ speed fraction (0..1.6), boost = S-Jet / dash plate, altitude above deck (negative: no deck,
   * no reflection), engaged = accelerator held: releasing it winds the reactor down, pressing it relights.
   */
  void update(double throttle, bool boost, double timeSec, double altitude, bool engaged = true);
  // Jet children world matrices (nozzle / plume / halo), after body.matrixWorld is current.
  void updateMatrixWorld();
  /** Pose of petal `i` of every nozzle, in jet space: hinged on the rim, its tip on the exit circle. */
  glm::dmat4 petal(int i) const;

  /** One group per ROM jet, parented to the hull. */
  std::vector<ThrusterJet> jets;
  /** Live engine light: team hue, shifted toward ice-blue while boosting, dimmed while the reactor is cut. */
  glm::dvec3 color{1.0};
  /** Shader tint: the same hue at full strength (uTint). */
  glm::dvec3 tint{1.0};

  // `live` uniforms shared by every thruster material.
  double uTime = 0, uPower = 0, uBoost = 0, uReach = 1;
  // Mirror uniforms: uNozzle (world exit centre, flame radius), uAxis, uDeck; uJets = jets.size().
  std::array<glm::dvec4, MAX_JETS> nozzles{};
  glm::dvec3 axis{0, 0, 1};
  double uDeck = 0;
  bool mirrorVisible = true;
  double lit = 1;  // reactor spool, 0 pilot flame .. 1 throttled up: the pilot barely touches the road
  std::vector<double> radii;  // of the flames, world units

  // Variable nozzles: the iris tightens as the machine accelerates and opens when it coasts.
  double vectoring = 0;            // yaw of the thrust in radians, + swings the exhaust right like the rudders
  double exitRadius = 1;           // of the iris, in rim radii
  glm::dvec3 exitCenter{0, 0, 1};  // in jet space, off the axis while vectoring

  // The trail BufferGeometry: 2 vertices per point, TRAIL_POINTS points per jet.
  struct Trail {
    std::vector<float> position, aDir, aST;  // 3 floats per vertex
    std::vector<uint32_t> index;
  } trail;

 private:
  Object3D* root_ = nullptr;
  Object3D* body_ = nullptr;
  glm::dvec3 base_{1.0};
  glm::dvec3 at_{0.0}, wake_{0.0}, prev_{0.0};
  glm::dvec2 lean_{0.0};
  double boostMix_ = 0, kick_ = 0, last_ = 0, iris_ = 0;
  double spool_ = 1, ignite_ = 0;
  bool wasBoost_ = false, primed_ = false, wasOn_ = true;
};

inline Thrusters createThrusters(Object3D& root, Object3D& body, std::span<const Jet> specs, double unit, double scale,
                                 uint32_t paint) {
  return Thrusters(root, body, specs, unit, scale, paint);
}

// std140 mirror of ThrusterBlock in shaders/thrusters.glsl.
struct ThrusterUniforms {
  glm::vec4 uNozzle[MAX_JETS];
  glm::vec3 uAxis;
  float uTime;
  glm::vec3 uTint;
  float uPower;
  float uBoost, uReach, uDeck;
  int32_t uJets;
};
static_assert(sizeof(ThrusterUniforms) == 112);

class ThrusterRenderer {
 public:
  // renderOrder of the TS meshes.
  enum Layer { mirror = 1, nozzle = 2, trail = 3, plume = 4, halo = 5 };

  ThrusterRenderer() = default;
  // Pipelines are built for the colour/depth formats of `target`.
  ThrusterRenderer(gfx::Device& dev, const gfx::RenderTarget& target);

  // Streams the trail ribbon into `mesh` (outside any open pass; creates it on first use).
  void uploadTrail(gfx::Device& dev, const Thrusters& thrusters, gfx::Mesh& mesh) const;
  // Draws one layer: mirror / trail are world-space meshes; nozzle, plume, halo draw jet `jet`.
  // The camera must already be set on the pass.
  void draw(gfx::Pass& pass, Layer layer, const Thrusters& thrusters, int jet, const gfx::Mesh* trailMesh) const;

 private:
  gfx::Pipeline mirror_, nozzle_, trail_, plume_, halo_;
  gfx::Mesh plumeGeo_, nozzleGeo_, haloGeo_, mirrorGeo_;
};

}  // namespace fnero
