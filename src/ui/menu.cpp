#include "ui/menu.h"

#include <algorithm>

namespace fnero::ui {

void drawRomOverlay(ImVec2 viewport, const std::string& status, std::vector<UiAction>& out) {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  overlayBackdrop(dl, viewport);
  const TextStyle st{Family::mono, 13, 400, css::textDim};
  const TextStyle strong{Family::display, 16, 700, css::textMain};
  const TextStyle span{Family::display, 16, 400, css::textMain};
  const float w = std::min(460.0f, viewport.x * 0.92f);
  const float dropH = 4 + 52 + lineHeight(strong) + 6 + lineHeight(span);
  const float h = 1.5f + 26 + 30 + 14 + lineHeight(st) + 14 + dropH + 26 + 1.5f;
  const ImVec2 a{(viewport.x - w) * 0.5f, (viewport.y - h) * 0.5f}, b{a.x + w, a.y + h};
  cardFrame(dl, a, b);
  float y = a.y + 1.5f + 26;
  const float cx = (a.x + b.x) * 0.5f;
  logoMark(dl, {cx - logoWidth("3D VOXEL") * 0.5f, y}, "3D VOXEL");
  y += 30 + 14;
  text(dl, {cx - textSize(st, status).x * 0.5f, y}, st, status);
  y += lineHeight(st) + 14;
  const ImVec2 da{a.x + 1.5f + 28, y}, db{b.x - 1.5f - 28, y + dropH};
  if (hitArea("##dropzone", da, db)) out.push_back({UiAction::browseRom});
  fillRect(dl, da, db, rgba(34, 230, 255, 0.07f), 10);
  dashedBorderRect(dl, da, db, css::accentCyan, 10, 2, 6);
  float dy = da.y + 2 + 26;
  const char* l1 = "Drop F-Zero SNES ROM (.sfc / .smc)";
  text(dl, {cx - textSize(strong, l1).x * 0.5f, dy}, strong, l1);
  dy += lineHeight(strong) + 6;
  text(dl, {cx - textSize(span, "or click to browse").x * 0.5f, dy}, span, "or click to browse");
}

}  // namespace fnero::ui
