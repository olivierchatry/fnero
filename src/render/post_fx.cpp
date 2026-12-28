#include "render/post_fx.h"

#include <algorithm>
#include <cmath>
#include <random>
#include <vector>

#include "gfx/device.h"
#include "gfx/pass.h"
#include "shaders/fullscreen_vert.h"
#include "shaders/post_atmosphere_frag.h"
#include "shaders/post_lens_frag.h"
#include "shaders/volume_march_frag.h"
#include "shaders/volume_resolve_frag.h"

namespace fnero {

namespace {

// shaders/post_atmosphere.frag AtmosphereBlock
struct AtmosphereBlock {
  glm::mat4 uInvProj, uCamWorld;
  glm::vec4 uCamPosAspect, uSunDirVisible, uSunUVTarget;
  glm::vec4 uSunColor, uSkyTop, uSkyHorizon, uFogColor, uHeightFogColor;
  glm::vec4 uFogParams, uRayParams;
  SkyBands uSkyBands;
};

// shaders/volume_march.frag VolumeBlock
struct VolumeBlock {
  glm::mat4 uInvProj, uCamWorld;
  glm::vec4 uCamPosFrame, uSunDirTime, uSunColorGround, uGroundFogColorHaze, uWakeColorCount, uFogOrigin,
      uWindBlock, uTargetFog;
  glm::vec4 uLightPos[MAX_VOLUME_LIGHTS], uLightDir[MAX_VOLUME_LIGHTS], uLightCol[MAX_VOLUME_LIGHTS];
  glm::vec4 uSkullEye, uSkullDirection;
};

// shaders/volume_resolve.frag ResolveBlock
struct ResolveBlock {
  glm::mat4 uInvProj, uCamWorld, uPrevViewProj;
  glm::vec4 uCamPosBlend;
};

// THREE.MathUtils.smoothstep(x, min, max)
double smoothstep(double x, double min, double max) {
  if (x <= min) return 0;
  if (x >= max) return 1;
  x = (x - min) / (max - min);
  return x * x * (3 - 2 * x);
}

gfx::Pipeline fullscreenPipeline(gfx::Device& dev, gfx::ShaderSource frag, SDL_GPUTextureFormat format) {
  gfx::PipelineDesc d;
  d.vert = FNERO_SHADER(fullscreen_vert);
  d.frag = frag;
  d.vertexInput = gfx::VertexInput::none;
  d.depthTest = d.depthWrite = false;
  d.side = gfx::Side::double_side;  // the fullscreen triangle winds clockwise (FullScreenQuad has no culling)
  d.colorFormat = format;
  d.depthFormat = SDL_GPU_TEXTUREFORMAT_INVALID;
  return gfx::Pipeline(dev, d);
}

void clearTarget(gfx::Device& dev, gfx::RenderTarget& rt) { gfx::Pass(dev, rt, {glm::vec4(0.0f)}); }

// Billows for the fog march: red is three octaves of noise, the rest its slope (0.5 = flat). Tiles.
gfx::Texture billowTexture(gfx::Device& dev) {
  constexpr int N = 64;
  constexpr auto at = [](int x, int y, int z) { return size_t(((z & (N - 1)) * N + (y & (N - 1))) * N + (x & (N - 1))); };
  std::minstd_rand rng;
  std::vector<float> n(N * N * N);
  float strength = 0.55f;
  for (int cells = 8; cells <= 32; cells *= 2, strength *= 0.55f) {
    std::vector<float> value(size_t(cells * cells * cells));
    for (float& v : value) v = float(rng() - rng.min()) / float(rng.max() - rng.min()) - 0.5f;
    for (int z = 0; z < N; z++)
      for (int y = 0; y < N; y++)
        for (int x = 0; x < N; x++) {
          const glm::vec3 p = glm::vec3(x, y, z) * float(cells) / float(N);
          const glm::ivec3 i(p);
          const glm::vec3 f = glm::smoothstep(0.0f, 1.0f, glm::fract(p));
          float sum = 0;
          for (int k = 0; k < 8; k++) {
            const glm::ivec3 o(k & 1, k >> 1 & 1, k >> 2), c = (i + o) % cells;
            const glm::vec3 w = glm::mix(1.0f - f, f, glm::vec3(o));
            sum += w.x * w.y * w.z * value[size_t((c.z * cells + c.y) * cells + c.x)];
          }
          n[at(x, y, z)] += strength * sum;
        }
  }
  std::vector<glm::u8vec4> texels(n.size());
  for (int z = 0; z < N; z++)
    for (int y = 0; y < N; y++)
      for (int x = 0; x < N; x++) {
        const glm::vec3 slope(n[at(x + 1, y, z)] - n[at(x - 1, y, z)], n[at(x, y + 1, z)] - n[at(x, y - 1, z)],
                              n[at(x, y, z + 1)] - n[at(x, y, z - 1)]);
        texels[at(x, y, z)] = glm::u8vec4(glm::clamp(glm::vec4(n[at(x, y, z)] * 1.6f, slope * 2.0f) + 0.5f, 0.0f, 1.0f) * 255.0f);
      }
  gfx::TextureDesc d{N, N, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM};
  d.depth = N;
  gfx::Texture tex(dev, d);
  tex.upload(texels.data());
  return tex;
}

}  // namespace

PostFx::PostFx(gfx::Device& dev, gfx::Camera& camera, SDL_GPUTextureFormat outputFormat)
    : dev_(dev), camera_(camera) {
  scene_ = gfx::RenderTarget(dev, {1, 1, gfx::kHdrFormat, true});
  fx_ = gfx::RenderTarget(dev, {1, 1, gfx::kHdrFormat, false});
  raw_ = gfx::RenderTarget(dev, {1, 1, gfx::kHdrFormat, false});
  history_ = gfx::RenderTarget(dev, {1, 1, gfx::kHdrFormat, false});
  next_ = gfx::RenderTarget(dev, {1, 1, gfx::kHdrFormat, false});
  noise_ = billowTexture(dev);
  march_ = fullscreenPipeline(dev, FNERO_SHADER(volume_march_frag), gfx::kHdrFormat);
  resolve_ = fullscreenPipeline(dev, FNERO_SHADER(volume_resolve_frag), gfx::kHdrFormat);
  atmosphere_ = fullscreenPipeline(dev, FNERO_SHADER(post_atmosphere_frag), gfx::kHdrFormat);
  lens_ = fullscreenPipeline(dev, FNERO_SHADER(post_lens_frag), gfx::kHdrFormat);
  // new UnrealBloomPass(size, 0.25, 0.35, 3.0): only genuinely hot pixels bloom.
  bloom_ = gfx::Bloom(dev, 1, 1, 0.25f, 0.35f, 3.0f);
  output_ = gfx::OutputPass(dev, outputFormat);
  // AtmosphereShader / VolumeMarchShader uniform defaults.
  atm_.fogDensity = 0.001f;
  atm_.heightFog = 0.02f;
  atm_.heightFalloff = 0.05f;
  atm_.godRays = 1;
  atm_.sunDisc = 4;
}

void PostFx::setAtmosphere(const VenueAtmosphere& a, const glm::vec3& sunColor) {
  atm_ = a;
  sunColor_ = sunColor * a.sunIntensity;  // uSunColor (atmosphere and volume march)
  blend_ = a.windyFog ? 0.24f : 0.15f;
  fresh_ = true;  // new venue: don't smear the previous track's fog in
  bloom_.strength = a.bloom * 0.3f;
}

void PostFx::setSize(uint32_t width, uint32_t height) {
  if (width == scene_.width() && height == scene_.height()) return;
  scene_.setSize(width, height);
  fx_.setSize(width, height);
  bloom_.setSize(width, height);
  // Half-res fog march + full-res, depth-aware temporal resolve.
  const uint32_t hw = (width + 1) / 2, hh = (height + 1) / 2;
  raw_.setSize(hw, hh);
  history_.setSize(width, height);
  next_.setSize(width, height);
  // Fresh WebGL targets are zeroed; the resolve reads history (x0 on fresh frames) and NaN * 0 = NaN.
  for (gfx::RenderTarget* rt : {&raw_, &history_, &next_}) clearTarget(dev_, *rt);
  fresh_ = true;
}

void PostFx::render(const FrameFx& fx, SDL_GPUTexture* output, uint32_t width, uint32_t height) {
  gfx::Camera& cam = camera_;
  cam.updateMatrixWorld();
  SDL_GPUSampler* linear = dev_.sampler(gfx::Filter::linear, gfx::Wrap::clamp);
  SDL_GPUSampler* nearest = dev_.sampler(gfx::Filter::nearest, gfx::Wrap::clamp);  // DepthTexture
  SDL_GPUSampler* repeat = dev_.sampler(gfx::Filter::linear, gfx::Wrap::repeat);
  const uint32_t w = scene_.width(), h = scene_.height();

  // --- VolumetricPass ---------------------------------------------------------------------------
  {
    VolumeBlock v{};
    v.uInvProj = cam.projectionMatrixInverse;
    v.uCamWorld = cam.matrixWorld;
    v.uCamPosFrame = glm::vec4(cam.position, float(frame_++ & 63u));
    v.uSunDirTime = glm::vec4(fx.sunDir, float(fx.timeSec));
    v.uSunColorGround = glm::vec4(sunColor_, atm_.groundFog);
    v.uGroundFogColorHaze = glm::vec4(atm_.groundFogColor, atm_.volumeHaze);
    const int n = std::min<int>(MAX_VOLUME_LIGHTS, int(fx.lights.size()));
    v.uWakeColorCount = glm::vec4(atm_.wakeColor, float(n));
    v.uFogOrigin = glm::vec4(fx.fog->origin, 0);
    v.uWindBlock = glm::vec4(fx.fog->windOffset, 0, 0);
    v.uTargetFog = glm::vec4(float(raw_.height()), atm_.fogDensity, atm_.heightFog, atm_.heightFalloff);
    v.uSkullEye = glm::vec4(fx.skullBeam.origin, 0);
    v.uSkullDirection = glm::vec4(fx.skullBeam.direction, 0);
    for (int i = 0; i < MAX_VOLUME_LIGHTS; i++) {
      v.uLightPos[i] = glm::vec4(0, 0, 0, 1);
      v.uLightDir[i] = glm::vec4(0, -1, 0, 0);
    }
    for (int i = 0; i < n; i++) {
      const VolumeLight& l = fx.lights[i];
      v.uLightPos[i] = glm::vec4(l.pos, l.cosOuter);
      v.uLightDir[i] = glm::vec4(l.dir, 0);
      v.uLightCol[i] = glm::vec4(l.color, 0);
    }
    gfx::Pass pass(dev_, raw_);
    pass.bind(march_);
    pass.fragmentUniforms(1, v);
    pass.fragmentTextures({{&scene_.depth, nearest}, {&fx.fog->air(), linear}, {&fx.fog->wake(), linear}, {&noise_, repeat}});
    pass.drawFullscreen();
  }
  {
    ResolveBlock r{};
    r.uInvProj = cam.projectionMatrixInverse;
    r.uCamWorld = cam.matrixWorld;
    r.uPrevViewProj = prevViewProj_;
    r.uCamPosBlend = glm::vec4(cam.position, fresh_ ? 1.0f : blend_);
    gfx::Pass pass(dev_, next_);
    pass.bind(resolve_);
    pass.fragmentUniforms(1, r);
    pass.fragmentTextures({{&raw_.color, linear}, {&history_.color, linear}, {&scene_.depth, nearest}});
    pass.drawFullscreen();
  }
  std::swap(history_, next_);
  prevViewProj_ = cam.projectionMatrix * cam.matrixWorldInverse;
  fresh_ = false;

  // --- AtmospherePass: scene -> fx ---------------------------------------------------------------
  {
    // Fade shafts out as the sun leaves the view frustum or swings behind the camera.
    const glm::vec3 fwd = cam.getWorldDirection();
    const double facing = smoothstep(glm::dot(fwd, fx.sunDir), 0.05, 0.45);
    const glm::vec3 ndc = cam.project(fx.sunDir * 1000.0f + cam.position);
    const double edge = std::max(std::abs(ndc.x), std::abs(ndc.y));
    AtmosphereBlock a{};
    a.uInvProj = cam.projectionMatrixInverse;
    a.uCamWorld = cam.matrixWorld;
    a.uCamPosAspect = glm::vec4(cam.position, cam.aspect);
    a.uSunDirVisible = glm::vec4(fx.sunDir, float(facing * (1 - smoothstep(edge, 1.0, 2.4))));
    a.uSunUVTarget = glm::vec4(ndc.x * 0.5f + 0.5f, 0.5f - ndc.y * 0.5f, float(h), 0);  // top-left uv
    a.uSunColor = glm::vec4(sunColor_, 0);
    a.uSkyTop = glm::vec4(atm_.skyTop, 0);
    a.uSkyHorizon = glm::vec4(atm_.skyHorizon, 0);
    a.uFogColor = glm::vec4(atm_.fogColor, 0);
    a.uHeightFogColor = glm::vec4(atm_.heightFogColor, 0);
    a.uFogParams = glm::vec4(atm_.fogDensity, atm_.heightFog, atm_.heightFalloff, -36.0f);  // uHeightBase
    a.uRayParams = glm::vec4(atm_.godRays, atm_.sunDisc, 0, 0);
    a.uSkyBands = atm_.skyBands;
    gfx::Pass pass(dev_, fx_.color.get(), w, h);
    pass.bind(atmosphere_);
    pass.fragmentUniforms(1, a);
    pass.fragmentTextures({{&scene_.color, linear}, {&scene_.depth, nearest}, {&history_.color, linear}});
    pass.drawFullscreen();
  }

  // --- UnrealBloomPass (in place on fx) ------------------------------------------------------------
  bloom_.render(fx_);

  // --- Lens: fx -> scene colour ----------------------------------------------------------------------
  lensBoost_ += (float(fx.boost) - lensBoost_) * 0.12f;
  {
    gfx::Pass pass(dev_, scene_.color.get(), w, h);
    pass.bind(lens_);
    pass.fragmentUniforms(1, glm::vec4(float(fx.timeSec), atm_.haze, lensBoost_, 0));
    pass.fragmentTextures({{&fx_.color, linear}});
    pass.drawFullscreen();
  }

  // --- OutputPass ------------------------------------------------------------------------------------
  {
    gfx::Pass pass(dev_, output, width, height);
    output_.render(pass, scene_.color);
  }
}

}  // namespace fnero
