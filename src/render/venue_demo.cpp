#include "render/venue_demo.h"

#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_impl_sdl3.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <numbers>
#include <string>
#include <vector>

#include "engine/fzero_physics.h"
#include "gfx/capture.h"
#include "gfx/device.h"
#include "gfx/environment.h"
#include "gfx/material.h"
#include "render/fog_fluid.h"
#include "render/post_fx.h"
#include "render/voxel_environment.h"
#include "render/voxel_mesher.h"
#include "rom/fzero_rom_parser.h"
#include "shaders/env_sky_frag.h"

namespace fnero {

namespace {

constexpr double PI = std::numbers::pi;

struct SkyUniforms {  // shaders/env_sky.frag SkyBlock
  glm::vec4 uTop, uHorizon, uBottom, uSun, uSunDir, uGlow;
};

// Closed checkpoint polyline in world units, sampled by arc length.
struct Path {
  std::vector<glm::dvec2> pts;
  std::vector<double> acc;  // arc length at pts[i]
  double length = 0;

  explicit Path(const DecodedTrack& track) {
    for (const Checkpoint& c : track.checkpoints) pts.push_back({c.x * WORLD_SCALE, c.y * WORLD_SCALE});
    for (size_t i = 0; i < pts.size(); i++) {
      acc.push_back(length);
      length += glm::length(pts[(i + 1) % pts.size()] - pts[i]);
    }
  }
  glm::dvec2 at(double s) const {
    if (pts.empty() || length <= 0) return glm::dvec2(0.0);
    s = std::fmod(s, length);
    if (s < 0) s += length;
    const size_t i = size_t(std::upper_bound(acc.begin(), acc.end(), s) - acc.begin()) - 1;
    const glm::dvec2 a = pts[i], b = pts[(i + 1) % pts.size()];
    const double seg = glm::length(b - a);
    return seg > 0 ? a + (b - a) * ((s - acc[i]) / seg) : a;
  }
};

const char* styleName(VenueStyle s) {
  static const char* names[] = {"city", "ocean", "desert", "wind", "silence", "port", "canyon", "ice", "fire"};
  return names[int(s)];
}

}  // namespace

bool hasVenueDemoFlag(int argc, char** argv) {
  for (int i = 1; i < argc; i++)
    if (std::string(argv[i]) == "--venue-demo") return true;
  return false;
}

int runVenueDemo(int argc, char** argv, const char* defaultRomPath) {
  int trackIndex = 0, frames = -1;
  double startTime = 6;
  int camMode = 0;  // 0 chase, 1 orbit, 2 free (C cycles)
  std::string screenshot, romPath = std::getenv("FNERO_ROM") ? std::getenv("FNERO_ROM") : defaultRomPath;
  for (int i = 1; i < argc; i++) {
    const std::string a = argv[i];
    const bool more = i + 1 < argc;
    if (a == "--venue-demo" && more) trackIndex = std::clamp(std::atoi(argv[++i]), 0, 14);
    else if (a == "--screenshot" && more) screenshot = argv[++i];
    else if (a == "--frames" && more) frames = std::atoi(argv[++i]);
    else if (a == "--venue-time" && more) startTime = std::atof(argv[++i]);
    else if (a == "--venue-cam" && more) {
      const std::string m = argv[++i];
      camMode = m == "orbit" ? 1 : m == "free" ? 2 : 0;
    }
    else if (a == "--rom" && more) romPath = argv[++i];
  }
  const bool capture = !screenshot.empty();
  if (capture && frames < 0) frames = 240;

  std::ifstream romFile(romPath, std::ios::binary);
  if (!romFile) {
    SDL_Log("venue-demo: ROM not found: %s", romPath.c_str());
    return 1;
  }
  const std::vector<uint8_t> romBytes((std::istreambuf_iterator<char>(romFile)), {});
  const FZeroRomData rom = parseFZeroRom(romBytes);
  const DecodedTrack& track = rom.decodeTrack(trackIndex);

  if (!SDL_Init(SDL_INIT_VIDEO)) {
    SDL_Log("SDL_Init: %s", SDL_GetError());
    return 1;
  }
  int result = 0;
  {
    gfx::Device dev;
    if (!dev.init("fnero venue demo", 1280, 720)) {
      SDL_Quit();
      return 1;
    }
    dev.initImGui();

    std::unique_ptr<VenueEnvironment> env = buildVenueEnvironment(dev, track);
    SDL_Log("venue-demo: track %d %s, venue %s (%s), %zu landmarks, %zu floodlights, motion %zu", trackIndex,
            track.meta.name.c_str(), track.meta.venueName.c_str(), styleName(env->style), env->placements.size(),
            env->floodlights.size(), env->motion->matrices.size());

    // voxelScene.ts loadRaceSession(): sun, lights, IBL, post FX, fog wind.
    const glm::dvec2 az = glm::normalize(glm::dvec2(75, -65));  // SUN_AZIMUTH
    const double el = env->atmosphere.sunElevation;
    const glm::vec3 sunDir(float(az.x * std::cos(el)), float(std::sin(el)), float(az.y * std::cos(el)));
    const bool urbanGlow = env->style == VenueStyle::city || env->style == VenueStyle::port ||
                           env->style == VenueStyle::silence;
    const SkyUniforms sky{glm::vec4(env->atmosphere.skyTop, 0), glm::vec4(env->atmosphere.skyHorizon, 0),
                          glm::vec4(env->groundColor, 0),
                          glm::vec4(env->sunColor * (30 * env->atmosphere.sunIntensity), 0), glm::vec4(sunDir, 0),
                          glm::vec4(env->glowColor * (urbanGlow ? 3.0f : 0.0f), 0)};
    gfx::EnvironmentMap environment(dev);
    environment.fromShader(FNERO_SHADER(env_sky_frag), &sky, sizeof sky);

    gfx::MeshRenderer renderer(dev);
    gfx::Lights lights;
    lights.hemisphere = gfx::HemisphereLight{env->ambientColor, env->groundColor, 0.35f};
    lights.directional = gfx::DirectionalLight{env->sunColor, 1.55f};
    gfx::DirectionalLightShadow shadowDesc;
    shadowDesc.mapSize = 1024;
    shadowDesc.cameraNear = 10;
    shadowDesc.cameraFar = 420;
    shadowDesc.left = shadowDesc.bottom = -115;
    shadowDesc.right = shadowDesc.top = 115;
    shadowDesc.bias = -0.0005f;
    gfx::ShadowMap shadow(dev, shadowDesc);

    const BuiltVoxelTrack built = buildVoxelTrack(track);
    const VoxelTrackRenderer trackRenderer(dev, built);
    FogFluid fog(dev);
    fog.setGround(track, *env);
    if (track.meta.hasWind) {
      const double windRad = fzeroAngleToRadians(track.startAngle) + PI / 2;
      fog.wind = glm::dvec2(std::sin(windRad), -std::cos(windRad)) * 34.0;
    }

    int pw = 0, ph = 0;
    SDL_GetWindowSizeInPixels(dev.window, &pw, &ph);
    gfx::Camera camera(64, float(pw) / float(std::max(1, ph)), 0.5f, 2600);
    PostFx postFx(dev, camera, dev.swapchainFormat);
    postFx.setAtmosphere(env->atmosphere, env->sunColor);
    postFx.setSize(uint32_t(pw), uint32_t(ph));
    gfx::RenderTarget ldr(dev, {uint32_t(pw), uint32_t(ph), dev.swapchainFormat, false});

    const Path path(track);
    const double speed = 42;  // world units / s
    const glm::vec3 FLOOD_COLOR(1, 0.95f, 0.86f);
    const float FLOOD_CONE_COS = std::cos(0.34f);
    uint64_t lastTicks = SDL_GetTicksNS();
    double t = startTime;
    bool running = true;
    // Free-fly camera: WASD move, Q/E down/up, right-drag mouse-look, shift = faster.
    glm::vec3 freePos{0.0f}, lastTarget{0.0f};
    float yaw = 0, pitch = 0;
    bool freeInit = false;
    for (int frame = 0; running && frame != frames; frame++) {
      SDL_Event e;
      while (SDL_PollEvent(&e)) {
        ImGui_ImplSDL3_ProcessEvent(&e);
        if (e.type == SDL_EVENT_QUIT) running = false;
        if (e.type == SDL_EVENT_KEY_DOWN && e.key.key == SDLK_ESCAPE) running = false;
        if (e.type == SDL_EVENT_KEY_DOWN && e.key.key == SDLK_C && !e.key.repeat) camMode = (camMode + 1) % 3;
        if (e.type == SDL_EVENT_MOUSE_MOTION && camMode == 2 && (e.motion.state & SDL_BUTTON_RMASK)) {
          yaw += e.motion.xrel * 0.0025f;
          pitch = std::clamp(pitch - e.motion.yrel * 0.0025f, -1.5f, 1.5f);
        }
      }
      const uint64_t now = SDL_GetTicksNS();
      const double dt = capture ? 1.0 / 60 : std::min(0.1, (now - lastTicks) / 1e9);
      lastTicks = now;
      if (frame > 0) t += dt;
      SDL_GetWindowSizeInPixels(dev.window, &pw, &ph);
      if (uint32_t(pw) != ldr.width() || uint32_t(ph) != ldr.height()) {
        postFx.setSize(uint32_t(pw), uint32_t(ph));
        ldr.setSize(uint32_t(pw), uint32_t(ph));
      }

      // A virtual racer flying the checkpoint spline stirs the fog and carries the exhaust light.
      const double s = t * speed;
      const glm::dvec2 p = path.at(s), ahead = path.at(s + 4);
      const glm::dvec2 fwd = glm::length(ahead - p) > 0 ? glm::normalize(ahead - p) : glm::dvec2(0, -1);
      const double px = p.x, pz = p.y;

      env->update(t, px, pz);
      const glm::vec3 heading(glm::dvec3(fwd.x, 0, fwd.y));
      const FogShip ship{{float(px), 0.7f, float(pz)}, {-heading.z, 0, heading.x}, heading, heading * float(speed * dt),
                         float(speed), 1, 0.6f, 0.6f};
      fog.step(dt, {px, 0, pz}, {&ship, 1});

      lights.directional->position = {float(px + 75), 135, float(pz - 65)};
      lights.directional->target = {float(px), 0, float(pz)};
      lights.spots.clear();
      for (const NearFlood& n : nearestFloods(env->floodlights, px, pz)) {
        gfx::SpotLight spot;
        spot.color = gfx::hexColor(0xfff1dc);
        spot.intensity = env->floodIntensity * n.fade;
        spot.angle = 0.5f;
        spot.penumbra = 0.55f;
        spot.position = n.light->head;
        spot.target = n.light->target;
        lights.spots.push_back(spot);
      }

      camera.aspect = float(pw) / float(std::max(1, ph));
      camera.fov = camMode == 1 ? 55 : 65;
      camera.updateProjectionMatrix();
      if (camMode == 2) {
        if (!freeInit) {  // start from wherever the previous camera was looking
          if (glm::length(lastTarget - camera.position) < 1e-4f) {  // --venue-cam free: no previous camera yet
            const glm::dvec2 back = path.at(s - 13.3), look = path.at(s + 17);
            camera.position = {float(back.x), 6.85f, float(back.y)};
            lastTarget = {float(look.x), 2.6f, float(look.y)};
          }
          const glm::vec3 d = glm::normalize(lastTarget - camera.position);
          freePos = camera.position;
          yaw = std::atan2(d.x, -d.z);
          pitch = std::asin(std::clamp(d.y, -1.0f, 1.0f));
          freeInit = true;
        }
        const glm::vec3 dir{std::sin(yaw) * std::cos(pitch), std::sin(pitch), -std::cos(yaw) * std::cos(pitch)};
        const glm::vec3 right{std::cos(yaw), 0, std::sin(yaw)};
        const bool* k = SDL_GetKeyboardState(nullptr);
        glm::vec3 move{0.0f};
        if (k[SDL_SCANCODE_W]) move += dir;
        if (k[SDL_SCANCODE_S]) move -= dir;
        if (k[SDL_SCANCODE_D]) move += right;
        if (k[SDL_SCANCODE_A]) move -= right;
        if (k[SDL_SCANCODE_E]) move.y += 1;
        if (k[SDL_SCANCODE_Q]) move.y -= 1;
        const float flySpeed = (k[SDL_SCANCODE_LSHIFT] || k[SDL_SCANCODE_RSHIFT]) ? 160.0f : 40.0f;
        if (glm::length(move) > 0) freePos += glm::normalize(move) * flySpeed * float(dt);
        camera.position = freePos;
        lastTarget = freePos + dir;
      } else if (camMode == 1) {
        freeInit = false;
        const double radius = 0.55 * std::max(env->spanX, env->spanZ);
        const double a = t * 0.05;
        camera.position = {float(env->centerX + std::cos(a) * radius), float(40 + radius * 0.3),
                           float(env->centerZ + std::sin(a) * radius)};
        lastTarget = {float(env->centerX), 0, float(env->centerZ)};
      } else {
        freeInit = false;
        const glm::dvec2 back = path.at(s - 13.3), look = path.at(s + 17);
        camera.position = {float(back.x), 6.85f, float(back.y)};
        lastTarget = {float(look.x), 2.6f, float(look.y)};
      }
      camera.lookAt(lastTarget);
      camera.updateMatrixWorld();

      // Volumetric lights: exhaust + every floodlight beam (voxel_scene.cpp syncSession).
      FrameFx fx{sunDir, 0.0, t, &fog, {}};
      fx.skullBeam = env->skullBeam(camera.position);
      VolumeLight exhaust;
      exhaust.pos = {float(px - fwd.x * 5.2), 0.65f, float(pz - fwd.y * 5.2)};
      exhaust.cosOuter = -2;
      exhaust.color = FLOOD_COLOR * (3.0f + 1.0f * 3.5f);
      fx.lights.push_back(exhaust);
      for (const Floodlight& f : env->floodlights) {
        VolumeLight l;
        l.pos = f.head;
        l.dir = glm::normalize(f.target - f.head);
        l.color = FLOOD_COLOR * (env->floodIntensity * 1.3f);
        l.cosOuter = FLOOD_CONE_COS;
        fx.lights.push_back(l);
      }

      shadow.update(*lights.directional);
      {
        gfx::Pass pass(dev, shadow.target, {std::nullopt, 1.0f});
        pass.setCamera(shadow.camera);
        trackRenderer.drawShadowCasters(pass, shadow.target, renderer);
        env->drawShadowCasters(pass, shadow.target, renderer);
      }

      if (!capture) {
        dev.imguiNewFrame();
        ImGui::SetNextWindowPos({12, 12}, ImGuiCond_Always);
        ImGui::Begin("venue demo", nullptr, ImGuiWindowFlags_AlwaysAutoResize);
        ImGui::Text("%s  [%s]  %.0f fps  (C: chase/orbit/free; free: WASD QE, RMB look, shift)", track.meta.name.c_str(), styleName(env->style),
                    ImGui::GetIO().Framerate);
        ImGui::End();
      }

      if (!dev.beginFrame()) {
        if (!capture) dev.renderImGui(nullptr);
        dev.endFrame();
        continue;
      }
      {
        gfx::RenderTarget& hdr = postFx.sceneTarget();
        gfx::Pass pass(dev, hdr, {glm::vec4(env->skyColor, 1.0f), 1.0f});
        pass.setCamera(camera);
        renderer.setLights(pass, lights, &environment, &shadow);
        trackRenderer.draw(pass, hdr, renderer);
        env->drawOpaque(pass, hdr, renderer, camera);
        env->drawTransparent(pass, hdr, renderer);
      }
      postFx.render(fx, ldr.color.get(), ldr.width(), ldr.height());
      if (!capture) dev.renderImGui(ldr.color.get());

      SDL_GPUBlitInfo blit{};
      blit.source = {ldr.color.get(), 0, 0, 0, 0, ldr.width(), ldr.height()};
      blit.destination = {dev.swapchain, 0, 0, 0, 0, dev.swapchainWidth, dev.swapchainHeight};
      blit.load_op = SDL_GPU_LOADOP_DONT_CARE;
      blit.filter = SDL_GPU_FILTER_LINEAR;
      SDL_BlitGPUTexture(dev.cmd(), &blit);

      if (capture && frame == frames - 1) {
        std::vector<uint8_t> px8 = gfx::downloadTexture(dev, ldr.color);
        const bool bgra = dev.swapchainFormat == SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM ||
                          dev.swapchainFormat == SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM_SRGB;
        uint64_t black = 0;
        for (size_t i = 0; i < px8.size(); i += 4) {
          if (bgra) std::swap(px8[i], px8[i + 2]);
          px8[i + 3] = 255;
          if (px8[i] == 0 && px8[i + 1] == 0 && px8[i + 2] == 0) black++;
        }
        const bool written = gfx::writePng(screenshot, ldr.width(), ldr.height(), px8.data());
        SDL_Log("venue-demo: screenshot %s %s (%ux%u, %llu pure black pixels)", screenshot.c_str(),
                written ? "written" : "FAILED", ldr.width(), ldr.height(), (unsigned long long)black);
        if (!written) result = 1;
        const struct {
          const char* name;
          const gfx::Texture* tex;
        } checks[] = {{"hdr (atmosphere+bloom)", &postFx.hdrTarget().color},
                      {"lens", &postFx.sceneTarget().color},
                      {"volume", &postFx.volumeTexture()},
                      {"fog air", &fog.air()},
                      {"fog wake", &fog.wake()}};
        for (const auto& c : checks) {
          const gfx::HalfFloatStats st = gfx::checkHalfFloat(gfx::downloadTexture(dev, *c.tex));
          SDL_Log("venue-demo: %s check %llu values, NaN %llu, Inf %llu, negative %llu, max %.3f", c.name,
                  (unsigned long long)st.values, (unsigned long long)st.nan, (unsigned long long)st.inf,
                  (unsigned long long)st.negative, st.maxValue);
          if (st.nan || st.inf) result = 1;
        }
      }
      dev.endFrame();
    }
    dev.submitAndWait();
  }
  SDL_Quit();
  return result;
}

}  // namespace fnero
