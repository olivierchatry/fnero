#include "render/fog_fluid.h"

#include <algorithm>
#include <cmath>
#include <glm/gtc/packing.hpp>
#include <vector>

#include "gfx/device.h"
#include "gfx/pass.h"
#include "render/voxel_environment.h"
#include "render/voxel_mesher.h"
#include "shaders/fog_advect_comp.h"
#include "shaders/fog_curl_comp.h"
#include "shaders/fog_divergence_comp.h"
#include "shaders/fog_forces_comp.h"
#include "shaders/fog_gradient_comp.h"
#include "shaders/fog_pressure_comp.h"

namespace fnero {

namespace {
constexpr int MAX_SHIPS = 8, MAX_BLASTS = 8;
constexpr double LOWEST = -4;            // cell where the box ends: the road (y = 0) lies between two layers of cells
constexpr int PRESSURE_ITERATIONS = 7;   // odd: the result ends where the next step reads it
constexpr double MAX_STEP = 0.01;        // s; in longer steps a wake turns too far at once and loses its spiral
}  // namespace

// shaders/fog_common.glsl FogBlock
struct FogFluid::Uniforms {
  glm::vec4 originCell, shiftDt, wind, ground, counts;
  struct {
    glm::vec4 pos, step, right, forward, cockpit;
  } ships[MAX_SHIPS];
  struct {
    glm::vec4 pos, force;
  } blasts[MAX_BLASTS];
};

FogFluid::FogFluid(gfx::Device& dev) : dev_(dev) {
  auto field = [&](SDL_GPUTextureFormat format) {
    gfx::TextureDesc d;
    d.width = FOG_CELLS.x, d.height = FOG_CELLS.y, d.depth = FOG_CELLS.z;
    d.format = format;
    d.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE;
    return gfx::Texture(dev, d);
  };
  for (auto* pair : {&vel_, &air_, &wake_})
    for (gfx::Texture& t : *pair) t = field(gfx::kHdrFormat);
  for (gfx::Texture& t : pressure_) t = field(SDL_GPU_TEXTUREFORMAT_R32_FLOAT);
  for (gfx::Texture* t : {&curl_, &div_, &flow_}) *t = field(gfx::kHdrFormat);
  // Until setGround(): open air everywhere.
  const std::array<uint16_t, 2> none{glm::packHalf1x16(-1000.0f), glm::packHalf1x16(-1000.0f)};
  ground_ = gfx::Texture(dev, {2, 1, SDL_GPU_TEXTUREFORMAT_R16_FLOAT});
  ground_.upload(none.data());

  curlP_ = gfx::ComputePipeline(dev, FNERO_SHADER(fog_curl_comp));
  forces_ = gfx::ComputePipeline(dev, FNERO_SHADER(fog_forces_comp));
  divP_ = gfx::ComputePipeline(dev, FNERO_SHADER(fog_divergence_comp));
  pressP_ = gfx::ComputePipeline(dev, FNERO_SHADER(fog_pressure_comp));
  gradP_ = gfx::ComputePipeline(dev, FNERO_SHADER(fog_gradient_comp));
  advect_ = gfx::ComputePipeline(dev, FNERO_SHADER(fog_advect_comp));
}

void FogFluid::setGround(const DecodedTrack& track, const VenueLayout& venue) {
  // Height of the highest solid thing per square unit, over the track and the buildings around it.
  const auto [minTx, maxTx, minTy, maxTy] = track.bounds;
  constexpr int MARGIN = 100;  // the box never reaches further from the road
  const int x0 = int(minTx * TILE_WORLD_SIZE) - MARGIN, z0 = int(minTy * TILE_WORLD_SIZE) - MARGIN;
  const int w = int((maxTx + 1) * TILE_WORLD_SIZE) + MARGIN - x0, h = int((maxTy + 1) * TILE_WORLD_SIZE) + MARGIN - z0;
  std::vector<float> top(size_t(w) * h, -1000.0f);
  auto box = [&](double cx, double cz, double sx, double sz, double height) {
    const int ax = std::max(1, int(std::lround(cx - sx / 2)) - x0), bx = std::min(w - 1, int(std::lround(cx + sx / 2)) - x0);
    const int az = std::max(1, int(std::lround(cz - sz / 2)) - z0), bz = std::min(h - 1, int(std::lround(cz + sz / 2)) - z0);
    for (int z = az; z < bz; z++)
      for (int x = ax; x < bx; x++) top[size_t(z) * w + x] = std::max(top[size_t(z) * w + x], float(height));
  };
  for (int ty = minTy; ty <= maxTy; ty++)
    for (int tx = minTx; tx <= maxTx; tx++) {
      const SurfaceType surface = classifyTile(track.tiles[size_t(ty) * 1024 + tx]);
      if (isTrackSurface(surface))
        box((tx + 0.5) * TILE_WORLD_SIZE, (ty + 0.5) * TILE_WORLD_SIZE, TILE_WORLD_SIZE, TILE_WORLD_SIZE,
            surface == SurfaceType::jump ? 0.9 : 0);
    }
  for (const LandmarkPlacement& p : venue.placements) box(p.x, p.z, p.sx, p.sz, p.y + p.sy / 2);
  for (const Floodlight& f : venue.floodlights) box(f.head.x, f.head.z, 1, 1, f.head.y);
  std::vector<uint16_t> half(top.size());
  std::transform(top.begin(), top.end(), half.begin(), [](float v) { return glm::packHalf1x16(v); });
  ground_ = gfx::Texture(dev_, {uint32_t(w), uint32_t(h), SDL_GPU_TEXTUREFORMAT_R16_FLOAT});
  ground_.upload(half.data());
  groundRect_ = glm::vec4(x0, z0, 1.0f / w, 1.0f / h);
}

void FogFluid::step(double dt, const glm::dvec3& focus, std::span<const FogShip> ships, std::span<const FogBlast> blasts) {
  if (dt <= 0 && !fresh_) return;  // the first step also clears the textures
  dt = std::min(dt, 1.0 / 30);
  const int steps = std::max(1, int(std::ceil(dt / MAX_STEP - 0.01)));
  for (int i = 0; i < steps; i++)
    substep(dt / steps, float(i + 1) / float(steps), 1.0f / float(steps), focus, ships, i ? decltype(blasts){} : blasts);
}

void FogFluid::substep(double dt, float at, float part, const glm::dvec3& focus, std::span<const FogShip> ships,
                       std::span<const FogBlast> blasts) {
  time_ = std::fmod(time_ + dt, 64.0);
  windOffset += wind * dt;
  const glm::dvec3 drift(windOffset.x, 0, windOffset.y);
  glm::dvec3 corner = glm::floor((focus - drift) / FOG_CELL) - glm::dvec3(FOG_CELLS / 2);
  corner.y = std::max(corner.y, LOWEST);
  // A new track sees nothing of the old box: every cell starts calm.
  const glm::dvec3 shift = fresh_ ? glm::dvec3(1e6) : corner - corner_;
  corner_ = corner;
  fresh_ = false;
  origin = glm::vec3(corner * FOG_CELL + drift);

  Uniforms u{};
  u.originCell = glm::vec4(origin, float(FOG_CELL));
  u.shiftDt = glm::vec4(glm::vec3(shift), float(dt));
  u.wind = glm::vec4(wind, windOffset);
  u.ground = groundRect_;
  const int nShips = std::min<int>(MAX_SHIPS, int(ships.size())), nBlasts = std::min<int>(MAX_BLASTS, int(blasts.size()));
  u.counts = glm::vec4(float(nShips), float(nBlasts), float(time_), 0);
  const glm::vec3 blown(float(wind.x * dt), 0, float(wind.y * dt));
  for (int i = 0; i < nShips; i++) {
    const FogShip& s = ships[size_t(i)];
    u.ships[i] = {glm::vec4(s.pos - s.moved * (1 - at), 0), glm::vec4(s.moved * part - blown, s.thrust), glm::vec4(s.right, s.loadRight),
                  glm::vec4(s.forward, s.loadLeft), s.cockpit};
  }
  for (int i = 0; i < nBlasts; i++)
    u.blasts[i] = {glm::vec4(blasts[size_t(i)].pos, blasts[size_t(i)].radius),
                   glm::vec4(blasts[size_t(i)].speed, blasts[size_t(i)].heat, 0, 0)};

  SDL_GPUSampler* linear = dev_.sampler(gfx::Filter::linear, gfx::Wrap::clamp);
  SDL_GPUSampler* nearest = dev_.sampler(gfx::Filter::nearest, gfx::Wrap::clamp);
  auto pass = [&](const gfx::ComputePipeline& pipeline, std::initializer_list<const gfx::Texture*> out,
                  std::initializer_list<gfx::TextureBinding> in) {
    gfx::ComputePass cp(dev_, out);
    cp.bind(pipeline);
    cp.uniforms(0, u);
    cp.textures(in);
    cp.dispatch(FOG_CELLS.x / pipeline.threadsX, FOG_CELLS.y / pipeline.threadsY, FOG_CELLS.z / pipeline.threadsZ);
  };
  const int from = read_, to = 1 - read_;
  pass(curlP_, {&curl_}, {{&vel_[from], linear}});
  pass(forces_, {&vel_[to]}, {{&vel_[from], linear}, {&curl_, linear}, {&air_[from], linear}, {&wake_[from], linear}, {&ground_, nearest}});
  pass(divP_, {&div_, &pressure_[1]}, {{&vel_[to], linear}, {&pressure_[0], nearest}});
  for (int i = 0; i < PRESSURE_ITERATIONS; i++)
    pass(pressP_, {&pressure_[i % 2]}, {{&pressure_[1 - i % 2], nearest}, {&div_, nearest}});
  pass(gradP_, {&flow_, &vel_[from]}, {{&vel_[to], linear}, {&pressure_[0], nearest}, {&div_, nearest}});
  pass(advect_, {&vel_[to], &air_[to], &wake_[to]}, {{&flow_, linear}, {&vel_[from], linear}, {&air_[from], linear}, {&wake_[from], linear}});
  read_ = to;
}

}  // namespace fnero
