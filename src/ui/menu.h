#pragma once
// The setup menu (#menu-overlay) and the ROM drop card (#rom-overlay) of index.html, drawn with the
// styles.css rules. main.cpp (port of main.ts refreshMenuUI / populateTrackGrid) fills MenuView; these
// functions only draw and report clicks as UiActions.
#include <imgui.h>

#include <SDL3/SDL.h>

#include <string>
#include <vector>

#include "engine/fzero_race.h"
#include "rom/fzero_rom_parser.h"
#include "ui/minimap.h"
#include "ui/theme.h"

namespace fnero::ui {

struct MenuView {
  const FZeroRomData* rom = nullptr;
  std::string romBadge;
  std::string hzLabel = "60Hz NTSC";
  std::string muteLabel = "AUDIO ON";
  GameMode mode = GameMode::grand_prix;
  int league = 0, track = 0, machine = 0;
  Difficulty difficulty = Difficulty::standard;
  const std::vector<MapRect>* thumbnail = nullptr;  // drawTrackThumbnail(160x92) of `track`
  std::string thumbMeta, thumbBest;
  SDL_GPUTexture* showroom = nullptr;  // the turntable canvas (MachineTurntablePreview::texture())
};

// Both draw into the current ImGui window (full viewport) and append clicks to `out`.
void drawMenuOverlay(ImVec2 viewport, const MenuView& v, std::vector<UiAction>& out);
void drawRomOverlay(ImVec2 viewport, const std::string& status, std::vector<UiAction>& out);

}  // namespace fnero::ui
