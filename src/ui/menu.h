#pragma once
// The ROM drop card (#rom-overlay) of index.html, drawn with the styles.css rules. It only draws and
// reports clicks as UiActions; the menus themselves are the cartridge's (ui/snes_menu.h).
#include <imgui.h>

#include <string>
#include <vector>

#include "ui/theme.h"

namespace fnero::ui {

// Draws into the current ImGui window (full viewport) and appends clicks to `out`.
void drawRomOverlay(ImVec2 viewport, const std::string& status, std::vector<UiAction>& out);

}  // namespace fnero::ui
