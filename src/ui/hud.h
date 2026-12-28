#pragma once
// The in-race HUD of index.html (#hud), the pause overlay and the results overlay, drawn with the
// styles.css rules. The game flow (main.cpp, port of main.ts updateHud / togglePause /
// showRaceResult) fills the view structs; these functions only draw and report clicks.
#include <imgui.h>

#include <array>
#include <string>
#include <vector>

#include "engine/fzero_race.h"
#include "game/championship.h"
#include "ui/minimap.h"
#include "ui/theme.h"

namespace fnero::ui {

/** Every element main.ts updateHud() writes. */
struct HudView {
  int32_t rank = 1;
  std::string rankSuffix = "ST";
  std::string rankTotal = "/ 20";
  bool safeVisible = false;
  std::string safeText;
  bool safeDanger = false;
  std::string lap = "1 / 5";
  std::string trackLabel;
  std::array<bool, 3> pipCharged{}, pipActive{};
  double energyPct = 100;
  bool powerWarn = false;
  bool livesVisible = false;
  std::string lives;
  std::string surface;
  std::string speed = "000";
  bool speedBoosting = false;
  std::string time, best;
  bool reverse = false;
  std::string camPill, hzPill, mutePill;
  bool bannerVisible = false;
  std::string banner;
};

// Draws the HUD into `dl` (a background list: the HUD takes no input). `viewport` = window size.
void drawHud(ImDrawList* dl, ImVec2 viewport, const HudView& v, const TrackMinimap& minimap,
             const RaceSession& session, double timeSec);

// The overlays draw into the current ImGui window (full viewport) and append clicks to `out`.
void drawPauseOverlay(ImVec2 viewport, const std::string& subtitle, std::vector<UiAction>& out);
void drawResultOverlay(ImVec2 viewport, const RaceResultView& r, std::vector<UiAction>& out);

}  // namespace fnero::ui
