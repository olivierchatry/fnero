// Codex final review, finding 11: at 800 x 480 the menu must still let the player pick a track and
// start a race with real mouse input (wheel + clicks fed through ImGuiIO, no dispatched actions).
// Headless ImGui: no renderer, the font atlas textures are acknowledged and never uploaded.
#include <doctest/doctest.h>
#include <imgui.h>

#include <algorithm>
#include <vector>

#include "rom/fzero_rom_parser.h"
#include "test_rom.h"
#include "ui/menu.h"
#include "ui/theme.h"

namespace {

struct HeadlessMenu {
  ImVec2 viewport;
  fnero::ui::MenuView view;
  std::vector<fnero::ui::UiAction> actions;
  float scrollY = 0, scrollMaxY = 0;

  explicit HeadlessMenu(ImVec2 size) : viewport(size) {
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = size;
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    fnero::ui::loadFonts();
    fnero::ui::applyStyle();
  }
  ~HeadlessMenu() { ImGui::DestroyContext(); }

  // One frame of main.cpp's overlay window; returns the actions it reported.
  std::vector<fnero::ui::UiAction> frame() {
    ImGuiIO& io = ImGui::GetIO();
    io.DeltaTime = 1.0f / 60;
    ImGui::NewFrame();
    ImGui::SetNextWindowPos({0, 0});
    ImGui::SetNextWindowSize(viewport);
    ImGui::Begin("##overlay", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNav);
    actions.clear();
    fnero::ui::drawMenuOverlay(viewport, view, actions);
    scrollY = ImGui::GetScrollY();
    scrollMaxY = ImGui::GetScrollMaxY();
    ImGui::End();
    ImGui::Render();
    for (ImTextureData* t : ImGui::GetPlatformIO().Textures)  // pretend the renderer uploaded them
      if (t->Status != ImTextureStatus_OK) t->SetStatus(t->Status == ImTextureStatus_WantDestroy ? ImTextureStatus_Destroyed : ImTextureStatus_OK);
    return actions;
  }

  // Move, press, release at p; true when the click reported `kind`.
  bool click(ImVec2 p, fnero::ui::UiAction::Kind kind, int* value = nullptr) {
    ImGuiIO& io = ImGui::GetIO();
    io.AddMousePosEvent(p.x, p.y);
    frame();
    io.AddMouseButtonEvent(0, true);
    frame();
    io.AddMouseButtonEvent(0, false);
    for (const auto& a : frame())
      if (a.kind == kind) {
        if (value) *value = a.value;
        return true;
      }
    return false;
  }

  // Scan a vertical line of the visible window for a click that reports `kind`.
  bool clickAnywhere(float x, fnero::ui::UiAction::Kind kind, int* value = nullptr) {
    for (float y = 4; y < viewport.y; y += 6)
      if (click({x, y}, kind, value)) return true;
    return false;
  }
};

}  // namespace

TEST_CASE("at 800x480 the menu scrolls to Start Race and a track can be picked with the mouse") {
  const fnero::FZeroRomData rom = fnero::parseFZeroRom(testRomBytes());
  HeadlessMenu ui({800, 480});
  ui.view.rom = &rom;
  ui.view.mode = fnero::GameMode::practice;
  ui.frame();

  // Unscrolled, the practice track chips are reachable.
  int track = -1;
  REQUIRE(ui.clickAnywhere(400, fnero::ui::UiAction::track, &track));
  CHECK(track >= 0);
  CHECK(track < 15);

  // Start Race starts below the fold, so it cannot be clicked before scrolling...
  CHECK_FALSE(ui.clickAnywhere(400, fnero::ui::UiAction::startRace));

  // ...and the wheel brings it into view.
  ImGuiIO& io = ImGui::GetIO();
  for (int i = 0; i < 60; i++) {
    io.AddMouseWheelEvent(0, -1);
    ui.frame();
  }
  CHECK(ui.scrollMaxY > 0);
  CHECK(ui.scrollY == doctest::Approx(ui.scrollMaxY));
  CHECK(ui.clickAnywhere(400, fnero::ui::UiAction::startRace));
}
