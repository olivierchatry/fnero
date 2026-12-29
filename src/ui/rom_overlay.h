#pragma once
// The card shown while no ROM is loaded: drop a file, or click to browse. The menus themselves are
// the cartridge's (ui/snes_menu.h).
#include <imgui.h>

#include <string>
#include <vector>

#include "ui/snes_menu.h"

namespace fnero::ui {

// Once, after ImGui::CreateContext(): the embedded Orbitron and JetBrains Mono (SIL OFL).
void loadFonts();

// Draws into the current ImGui window (full viewport) and appends clicks to `out`.
void drawRomOverlay(ImVec2 viewport, const std::string& status, std::vector<UiAction>& out);

}  // namespace fnero::ui
