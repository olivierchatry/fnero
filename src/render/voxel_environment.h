#pragma once
// Port of src/render/voxelEnvironment.ts: per-venue theme, atmosphere, floor, voxel landmarks, sky
// voxels, lamp posts, stadium floodlights, searchlights, static light pillars and venue motion.
//
// Contract:
// - findLampPosts / getVenueTheme / buildVenueLayout are pure CPU code. The native renderer
//   adds the ROM horizon and detailed landmarks without changing the random sequence for lights
//   and traffic. VenueLayout::update() advances the CPU animation state.
// - buildVenueEnvironment(dev, track) = the TS function: a VenueEnvironment (the layout + its GPU
//   meshes, textures and materials). TS `group` is replaced by explicit draw calls, in three's order:
//     drawShadowCasters  -> in the sun ShadowMap pass (castShadow: lamp poles/arms, masts, panels)
//     drawOpaque         -> scene pass, opaque list (floor, landmarks, lamps, motion, ROM horizon)
//     drawTransparent    -> scene pass after all opaque objects (fallback sky voxels, light pools, beams)
//   VenueEnvironment::update() records instance/uv uploads, so call it outside any open gfx::Pass.
// - Colours are linear (THREE.Color working space). World units: TILE_WORLD_SIZE per Mode 7 tile.
#include <algorithm>
#include <array>
#include <cstdint>
#include <glm/glm.hpp>
#include <memory>
#include <optional>
#include <vector>

#include "gfx/material.h"
#include "gfx/mesh.h"
#include "render/light_beams.h"
#include "render/venue_motion.h"
#include "render/voxel_horizon.h"
#include "rom/fzero_rom_parser.h"

namespace fnero {

enum class VenueStyle { city, ocean, desert, wind, silence, port, canyon, ice, fire };

/** Post-process atmosphere tuning per venue (see post_fx.h). */
struct VenueAtmosphere {
  glm::vec3 skyTop, skyHorizon, fogColor, heightFogColor;
  SkyBands skyBands{};
  float fogDensity, heightFog, heightFalloff;
  /** Radians above the horizon of the visual sun/moon driving god rays & scattering. */
  float sunElevation;
  float sunIntensity, godRays, sunDisc, haze, bloom;
  /** Extinction per unit of the fluid-simulated ground fog slab (0 disables). */
  float groundFog;
  glm::vec3 groundFogColor;
  /** Rim tint for churned ship wake vortices / mist. */
  glm::vec3 wakeColor;
  /** Thin everywhere-haze that makes floodlight cones visible in the raymarch. */
  float volumeHaze;
  /** Fast wind-driven fog: the temporal resolve trusts history less to avoid trailing. */
  bool windyFog;
};

struct LampPost {
  /** Pole base just outside the road edge (world units). */
  double x, z;
  /** Unit vector pointing from the pole over the road. */
  double dirX, dirZ;
  /** Distance from the pole back to the checkpoint spline (road centre). */
  double reach;
};

/**
 * Walk the ROM checkpoint spline and plant a lamp post on alternating road edges,
 * found by marching perpendicular to the spline until the Mode 7 tile is no longer road.
 */
std::vector<LampPost> findLampPosts(const DecodedTrack& track, int every = 2, int max = 140, int offset = 0);

struct VenueTheme {
  uint32_t sky, fog, sun, ambient, floor, floorAccent;
  std::array<uint32_t, 4> propColors;
  uint32_t glowColor;
  VenueStyle style;
};

VenueTheme getVenueTheme(int venueId, int variant);

/** Stadium floodlight head and its aim point, for the scene's real SpotLights. */
struct Floodlight {
  glm::vec3 head, target;
};

/** Intensity of a light picked among the nearest few: 0 at `cut`, the distance where it enters or leaves the set. */
inline float nearestFade(double distance, double cut) {
  const double t = std::clamp((cut - distance) / (cut * 0.45), 0.0, 1.0);
  return float(t * t * (3 - 2 * t));
}

/** The floodlights that light the road for real (SpotLights), nearest to (x, z) first, `fade` 0..1. */
struct NearFlood {
  const Floodlight* light;
  float fade;
};
std::vector<NearFlood> nearestFloods(const std::vector<Floodlight>& floods, double x, double z);

/** CPU contents of one THREE.InstancedMesh: matrices, instance colours, drawn count. */
struct InstanceData {
  std::vector<glm::mat4> matrices;
  std::vector<glm::vec3> colors;
  uint32_t count = 0;
  explicit InstanceData(size_t capacity = 0)
      : matrices(capacity, glm::mat4(1.0f)), colors(capacity, glm::vec3(1.0f)), count(uint32_t(capacity)) {}
};

struct LandmarkPlacement {
  double x, y, z, sx, sy, sz;
  uint32_t color;
  bool hasGlowCap;
};

struct VenueLayout {
  VenueTheme theme;
  VenueStyle style;
  bool urban, isNight;
  double centerX, centerZ, spanX, spanZ, floorY;

  // Outputs of the TS VenueEnvironment.
  glm::vec3 skyColor, fogColor, sunColor, ambientColor, groundColor, glowColor;
  VenueAtmosphere atmosphere;
  std::vector<Floodlight> floodlights;
  float floodIntensity;

  // Textures (RGBA8, sRGB). floor 8x8, windows 40x128 (urban), lava crust/glow 64x64 (fire, canvas
  // rows top first).
  std::vector<uint8_t> floorPixels, windowPixels, lavaCrustPixels, lavaGlowPixels;

  // Materials.
  float floorRoughness, floorMetalness, floorEmissiveIntensity = 1;
  float propRoughness, propMetalness, propEmissiveIntensity = 1;
  glm::vec3 glowMatColor;                 // glowMat.color (animated for urban venues)
  glm::vec3 skyMatColor;
  float skyMatOpacity;
  glm::vec3 lampHeadColor{0.0f}, bulbColor{0.0f};

  std::vector<LandmarkPlacement> placements;
  std::vector<Tower> foundations;
  gfx::Geometry horizon;
  glm::vec3 horizonAnchor{0.0f};
  std::optional<glm::vec3> skullEye;
  InstanceData props, trim, glowCaps;  // building cores, solid details, emissive accents
  InstanceData sky{140};
  bool hasLamps = false, hasFloods = false, hasSearchlights = false, hasStaticBeams = false;
  InstanceData poles, arms, heads, pools, cones;
  InstanceData masts, panels, bulbs, fpools, fcones;
  InstanceData searchlights, staticBeams;
  PoolMaterial poolMat, floodPoolMat;
  BeamMaterial coneMat, fconeMat, searchMat, staticMat;

  struct Sweep {
    double x, y, z, phase, speed, tilt;
  };
  std::vector<Sweep> sweeps;
  std::optional<VenueMotion> motion;

  // Animated state written by update().
  float horizonTime = 0;
  double skyOffsetX = 0;                   // skyInst.position.x
  glm::dvec2 floorUvOffset{0.0};           // floorTex.offset (crust + glow for fire)

  void update(double timeSec, double x, double z);
  glm::vec3 horizonCenter(const glm::vec3& camera) const;
  HorizonBeam skullBeam(const glm::vec3& camera) const;
};

VenueLayout buildVenueLayout(const DecodedTrack& track);
// Populate the three shared box batches from the seeded building plots.
void buildLandmarkInstances(VenueLayout& layout, const DecodedTrack& track);

class VenueEnvironment : public VenueLayout {
 public:
  VenueEnvironment(gfx::Device& dev, VenueLayout layout);
  ~VenueEnvironment();
  VenueEnvironment(const VenueEnvironment&) = delete;
  VenueEnvironment& operator=(const VenueEnvironment&) = delete;

  void update(double timeSec, double x, double z);
  void drawShadowCasters(gfx::Pass& pass, const gfx::RenderTarget& target, gfx::MeshRenderer& renderer);
  void drawOpaque(gfx::Pass& pass, const gfx::RenderTarget& target, gfx::MeshRenderer& renderer,
                  const gfx::Camera& camera);
  void drawTransparent(gfx::Pass& pass, const gfx::RenderTarget& target, gfx::MeshRenderer& renderer);
  void dispose() {}  // RAII

 private:
  void uploadFloorUvs();
  gfx::Device* dev_;
  SDL_GPUSampler* pixelRepeat_ = nullptr;  // nearest mag, trilinear min, repeat (floor)
  SDL_GPUSampler* pixelClamp_ = nullptr;   // nearest mag, trilinear min, clamp (windows)
  gfx::Texture floorTex_, windowsTex_, claddingTex_, crustTex_, lavaGlowTex_;
  gfx::Geometry floorGeo_;
  glm::dvec2 uploadedUvOffset_{0.0};
  gfx::Mesh floor_;
  std::optional<gfx::Mesh> horizon_;
  gfx::Pipeline horizonPipeline_;
  gfx::StandardMaterial floorMat_, propMat_, trimMat_, poleMat_, mastMat_;
  gfx::BasicMaterial glowMat_, skyMat_, headMat_, bulbMat_, motionMat_;
  std::optional<gfx::InstancedMesh> props_, trim_, glowCaps_, sky_, poles_, arms_, heads_, pools_, cones_, masts_, panels_,
      bulbs_, fpools_, fcones_, searchlights_, staticBeams_, motion_;
  LightBeamRenderer beams_;
};

std::unique_ptr<VenueEnvironment> buildVenueEnvironment(gfx::Device& dev, const DecodedTrack& track);

}  // namespace fnero
