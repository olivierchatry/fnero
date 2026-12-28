#include "gfx/demo.h"

#include <imgui.h>
#include <imgui_impl_sdl3.h>

#include <cmath>
#include <glm/gtc/matrix_transform.hpp>

#include "gfx/capture.h"
#include "gfx/device.h"
#include "gfx/environment.h"
#include "gfx/material.h"
#include "gfx/post.h"
#include "shaders/env_sky_frag.h"
#include "shaders/gfx_demo_grid_comp.h"

namespace fnero::gfx {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr int kGrid = 7;
constexpr uint32_t kGridTexSize = 256;

struct SkyUniforms {
  glm::vec4 uTop, uHorizon, uBottom, uSun, uSunDir, uGlow;
};

glm::vec3 hsl(float h, float s, float l) {  // THREE.Color.setHSL (result treated as linear here)
  auto hue2rgb = [](float p, float q, float t) {
    t = t - std::floor(t);
    if (t < 1.0f / 6) return p + (q - p) * 6 * t;
    if (t < 0.5f) return q;
    if (t < 2.0f / 3) return p + (q - p) * 6 * (2.0f / 3 - t);
    return p;
  };
  const float q = l <= 0.5f ? l * (1 + s) : l + s - l * s, p = 2 * l - q;
  return {hue2rgb(p, q, h + 1.0f / 3), hue2rgb(p, q, h), hue2rgb(p, q, h - 1.0f / 3)};
}

}  // namespace

int runGfxDemo(Device& dev, const GfxDemoOptions& opt) {
  const bool capture = !opt.screenshot.empty();
  const int frames = opt.frames >= 0 ? opt.frames : capture ? 90 : -1;

  MeshRenderer renderer(dev);

  // Venue IBL from the TS sky dome shader (night-city palette), like loadRaceSession().
  const float el = 0.3f;
  const glm::vec2 az = glm::normalize(glm::vec2(75, -65));
  const glm::vec3 sunDir(az.x * std::cos(el), std::sin(el), az.y * std::cos(el));
  const glm::vec3 skyHorizon = hexColor(0x3e4288);
  SkyUniforms sky{glm::vec4(hexColor(0x070b24), 0), glm::vec4(skyHorizon, 0), glm::vec4(hexColor(0x151826), 0),
                  glm::vec4(hexColor(0xffe2b0) * 30.0f * 0.6f, 0), glm::vec4(sunDir, 0),
                  glm::vec4(hexColor(0x44ccff) * 3.0f, 0)};
  EnvironmentMap environment(dev);
  environment.fromShader(FNERO_SHADER(env_sky_frag), &sky, sizeof sky);

  // Compute-written emissive grid for the floor.
  ComputePipeline gridPipeline(dev, FNERO_SHADER(gfx_demo_grid_comp));
  Texture gridTex(dev, {kGridTexSize, kGridTexSize, kHdrFormat, 1, false,
                        SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE});

  Mesh floor(dev, planeGeometry(80, 80).rotateX(-kPi / 2));
  StandardMaterial floorMat;
  floorMat.color = hexColor(0x1c2230);
  floorMat.roughness = 0.35f;
  floorMat.metalness = 0.45f;
  floorMat.emissive = glm::vec3(1.0f);
  floorMat.emissiveMap = &gridTex;
  floorMat.mapSampler = dev.sampler(Filter::linear, Wrap::repeat);

  InstancedMesh boxes(dev, boxGeometry(2.2f, 2.2f, 2.2f), kGrid * kGrid);
  for (int i = 0; i < kGrid * kGrid; i++) boxes.setColorAt(i, hsl(float(i) / (kGrid * kGrid), 0.65f, 0.55f));
  StandardMaterial hullMat;  // voxelMachines hull (MeshPhysicalMaterial)
  hullMat.metalness = 0.24f;
  hullMat.roughness = 0.38f;
  hullMat.clearcoat = 0.55f;
  hullMat.clearcoatRoughness = 0.18f;
  hullMat.envMapIntensity = 1.25f;

  // PMREM / BRDF check: metal spheres from mirror (roughness 0) to rough (1).
  Mesh sphere(dev, sphereGeometry(1.7f, 48, 24));
  StandardMaterial sphereMat;
  sphereMat.color = hexColor(0xd8e0ec);
  sphereMat.metalness = 1;

  InstancedMesh bulbs(dev, boxGeometry(0.8f, 0.8f, 0.8f), 6);
  BasicMaterial bulbMat;  // floodlight bulbs: HDR basic colour so only they bloom
  bulbMat.color = hexColor(0xfff1dc) * 6.0f;
  for (int i = 0; i < 6; i++) {
    const float a = i * kPi / 3;
    bulbs.setMatrixAt(i, compose({std::cos(a) * 13, 7.5f, std::sin(a) * 13}, glm::quat(1, 0, 0, 0), glm::vec3(1)));
    bulbs.setColorAt(i, i % 2 ? glm::vec3(1.0f) : hexColor(0x44ccff) * 1.6f);
  }
  bulbs.upload();

  Lights lights;
  lights.hemisphere = HemisphereLight{hexColor(0xaad4ff), hexColor(0x555882), 0.35f};
  lights.directional = DirectionalLight{hexColor(0xfff4df), 1.55f, {75 * 0.3f, 135 * 0.3f, -65 * 0.3f}, {0, 0, 0}};
  SpotLight spot;
  spot.color = hexColor(0xfff1dc);
  spot.intensity = 900;
  spot.angle = 0.5f;
  spot.penumbra = 0.55f;
  spot.position = {-14, 18, 10};
  spot.target = {-6, 0, 4};
  lights.spots.push_back(spot);
  lights.points.push_back(PointLight{hexColor(0x00e5ff), 30, 20, 2, {8, 3, -8}});

  DirectionalLightShadow shadowDesc;
  shadowDesc.mapSize = 1024;
  shadowDesc.cameraNear = 1;
  shadowDesc.cameraFar = 120;
  shadowDesc.left = shadowDesc.bottom = -30;
  shadowDesc.right = shadowDesc.top = 30;
  shadowDesc.bias = -0.0005f;
  ShadowMap shadow(dev, shadowDesc);

  int pw = 0, ph = 0;
  SDL_GetWindowSizeInPixels(dev.window, &pw, &ph);
  RenderTarget hdr(dev, {uint32_t(pw), uint32_t(ph), kHdrFormat, true});
  RenderTarget ldr(dev, {uint32_t(pw), uint32_t(ph), dev.swapchainFormat, false});
  Bloom bloom(dev, uint32_t(pw), uint32_t(ph), 0.3f, 0.35f, 3.0f);  // PostFx: bloom * 0.3, 0.35, 3.0
  OutputPass output(dev, dev.swapchainFormat);
  Camera camera(64, float(pw) / float(ph), 0.5f, 2600);
  bool bloomOn = true;
  int result = 0;

  bool running = true;
  for (int frame = 0; running && frame != frames; frame++) {
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
      ImGui_ImplSDL3_ProcessEvent(&e);
      if (e.type == SDL_EVENT_QUIT) running = false;
    }
    const float t = capture ? frame / 60.0f : SDL_GetTicks() / 1000.0f;
    SDL_GetWindowSizeInPixels(dev.window, &pw, &ph);
    if (uint32_t(pw) != hdr.width() || uint32_t(ph) != hdr.height()) {
      hdr.setSize(pw, ph);
      ldr.setSize(pw, ph);
      bloom.setSize(pw, ph);
    }

    // Uploads + compute before any render pass.
    for (int z = 0; z < kGrid; z++)
      for (int x = 0; x < kGrid; x++) {
        const int i = z * kGrid + x;
        const glm::vec3 pos((x - kGrid / 2) * 4.5f, 2.2f + 0.6f * std::sin(t * 1.7f + i), (z - kGrid / 2) * 4.5f);
        boxes.setMatrixAt(i, compose(pos, eulerXYZ(t * 0.7f + i, t * 1.1f + i * 0.3f, 0), glm::vec3(1.0f)));
      }
    boxes.upload();
    {
      ComputePass cp(dev, {&gridTex});
      cp.bind(gridPipeline);
      cp.uniforms(0, glm::vec4(t, float(kGridTexSize), 0, 0));
      cp.dispatch(ComputePass::groupsFor(kGridTexSize, gridPipeline.threadsX),
                  ComputePass::groupsFor(kGridTexSize, gridPipeline.threadsY));
    }

    camera.aspect = float(pw) / float(ph);
    camera.updateProjectionMatrix();
    const float orbit = t * 0.15f;
    camera.position = {std::sin(orbit) * 34, 17, std::cos(orbit) * 34};
    camera.lookAt({0, 2, 0});
    camera.updateMatrixWorld();

    shadow.update(*lights.directional);
    {
      Pass pass(dev, shadow.target, {std::nullopt, 1.0f});
      pass.setCamera(shadow.camera);
      renderer.drawDepth(pass, shadow.target, boxes, glm::mat4(1.0f));
    }

    dev.imguiNewFrame();
    ImGui::SetNextWindowPos({12, 12}, ImGuiCond_Always);
    ImGui::Begin("gfx demo", nullptr, ImGuiWindowFlags_AlwaysAutoResize);
    ImGui::Text("%s  %dx%d  %.0f fps", SDL_GetGPUDeviceDriver(dev.gpu), pw, ph, ImGui::GetIO().Framerate);
    ImGui::Checkbox("bloom", &bloomOn);
    ImGui::SliderFloat("exposure", &output.toneMappingExposure, 0.1f, 4.0f);
    ImGui::End();

    if (!dev.beginFrame()) {
      dev.renderImGui(nullptr);
      dev.endFrame();
      continue;
    }
    {
      Pass pass(dev, hdr, {glm::vec4(skyHorizon, 1.0f), 1.0f});
      pass.setCamera(camera);
      renderer.setLights(pass, lights, &environment, &shadow);
      renderer.draw(pass, hdr, floor, glm::mat4(1.0f), floorMat, true);
      renderer.draw(pass, hdr, boxes, glm::mat4(1.0f), hullMat, true);
      for (int i = 0; i < 5; i++) {
        sphereMat.roughness = i / 4.0f;
        renderer.draw(pass, hdr, sphere, glm::translate(glm::mat4(1.0f), {(i - 2) * 4.5f, 1.8f, 17.0f}), sphereMat, true);
      }
      renderer.draw(pass, hdr, bulbs, glm::mat4(1.0f), bulbMat);
    }
    if (bloomOn) bloom.render(hdr);
    {
      Pass pass(dev, ldr);
      output.render(pass, hdr.color);
    }
    dev.renderImGui(ldr.color.get());

    SDL_GPUBlitInfo blit{};
    blit.source = {ldr.color.get(), 0, 0, 0, 0, ldr.width(), ldr.height()};
    blit.destination = {dev.swapchain, 0, 0, 0, 0, dev.swapchainWidth, dev.swapchainHeight};
    blit.load_op = SDL_GPU_LOADOP_DONT_CARE;
    blit.filter = SDL_GPU_FILTER_LINEAR;
    SDL_BlitGPUTexture(dev.cmd(), &blit);

    if (capture && frame == frames - 1) {
      std::vector<uint8_t> px = downloadTexture(dev, ldr.color);
      const bool bgra = dev.swapchainFormat == SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM ||
                        dev.swapchainFormat == SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM_SRGB;
      uint64_t black = 0;
      for (size_t i = 0; i < px.size(); i += 4) {
        if (bgra) std::swap(px[i], px[i + 2]);
        px[i + 3] = 255;
        if (px[i] == 0 && px[i + 1] == 0 && px[i + 2] == 0) black++;
      }
      const bool written = writePng(opt.screenshot, ldr.width(), ldr.height(), px.data());
      const HalfFloatStats s = checkHalfFloat(downloadTexture(dev, hdr.color));
      SDL_Log("gfx-demo: screenshot %s %s (%ux%u, %llu pure black pixels)", opt.screenshot.c_str(),
              written ? "written" : "FAILED", ldr.width(), ldr.height(), (unsigned long long)black);
      SDL_Log("gfx-demo: HDR check %llu values, NaN %llu, Inf %llu, negative %llu, max %.3f",
              (unsigned long long)s.values, (unsigned long long)s.nan, (unsigned long long)s.inf,
              (unsigned long long)s.negative, s.maxValue);
      if (!written || s.nan || s.inf) result = 1;
    }
    dev.endFrame();
  }
  dev.submitAndWait();
  return result;
}

}  // namespace fnero::gfx
