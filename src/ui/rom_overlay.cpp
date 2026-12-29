#include "ui/rom_overlay.h"

#include <algorithm>
#include <cmath>
#include <span>

#include "fonts/font_jbmono_regular.h"
#include "fonts/font_orbitron_black.h"
#include "fonts/font_orbitron_bold.h"
#include "fonts/font_orbitron_medium.h"

namespace fnero::ui {

namespace {

constexpr ImU32 kCyan = IM_COL32(34, 230, 255, 255), kText = IM_COL32(240, 246, 255, 255);

struct Face {
  ImFont* font = nullptr;
  float size;  // ImGui's size is the line's height: 1 em of Orbitron, 1.32 em of JetBrains Mono
};
Face mono{nullptr, 13 * 1.32f}, medium{nullptr, 16}, bold{nullptr, 16}, logo{nullptr, 30}, tag{nullptr, 13};

float width(const Face& f, const char* s) { return f.font->CalcTextSizeA(f.size, FLT_MAX, 0, s).x; }

void centred(ImDrawList* dl, const Face& f, float cx, float y, ImU32 color, const char* s) {
  dl->AddText(f.font, f.size, {cx - width(f, s) * 0.5f, y}, color, s);
}

// Slanted, letter-spaced capitals, coloured from white over cyan to gold when `rainbow`. Returns the end x.
float slanted(ImDrawList* dl, const Face& f, ImVec2 at, float spacing, const char* s, bool rainbow = false) {
  const int first = dl->VtxBuffer.Size;
  float x = at.x;
  for (; *s; s++) {
    const char c[2] = {*s, 0};
    dl->AddText(f.font, f.size, {x, at.y}, kCyan, c);
    x += width(f, c) + spacing;
  }
  constexpr ImVec4 stops[] = {{1, 1, 1, 1}, {0.235f, 0.91f, 1, 1}, {1, 0.83f, 0.23f, 1}};
  for (ImDrawVert& v : std::span(dl->VtxBuffer.Data + first, dl->VtxBuffer.Data + dl->VtxBuffer.Size)) {
    if (rainbow) {
      const float t = std::clamp((v.pos.x - at.x) / (x - at.x) * 2, 0.0f, 2.0f), k = t < 1 ? t : t - 1;
      const ImVec4 &a = stops[t < 1 ? 0 : 1], &b = stops[t < 1 ? 1 : 2];
      v.col = ImGui::ColorConvertFloat4ToU32({a.x + (b.x - a.x) * k, a.y + (b.y - a.y) * k, a.z + (b.z - a.z) * k, 1});
    }
    v.pos.x += (at.y + f.size * 0.75f - v.pos.y) * 0.25f;
  }
  return x;
}

void dashedRect(ImDrawList* dl, ImVec2 a, ImVec2 b, float radius) {
  dl->PathRect(a, b, radius);
  const std::vector<ImVec2> path(dl->_Path.begin(), dl->_Path.end());
  dl->PathClear();
  float walked = 0;
  for (size_t i = 0; i < path.size(); i++) {
    const ImVec2 p = path[i], q = path[(i + 1) % path.size()];
    const float len = std::hypot(q.x - p.x, q.y - p.y);
    const auto point = [&](float d) { return ImVec2(p.x + (q.x - p.x) * d / len, p.y + (q.y - p.y) * d / len); };
    for (float d = 0; d < len;) {  // 6 on, 6 off
      const float end = std::min(len, d + std::max(0.01f, 6 - std::fmod(walked + d, 6.0f)));
      if (std::fmod(walked + d, 12.0f) < 6) dl->AddLine(point(d), point(end), kCyan, 2);
      d = end;
    }
    walked += len;
  }
}

}  // namespace

void loadFonts() {
  ImFontConfig cfg;
  cfg.FontDataOwnedByAtlas = false;  // static embedded data
  const auto add = [&](const unsigned char* ttf, size_t size) {
    return ImGui::GetIO().Fonts->AddFontFromMemoryTTF(const_cast<unsigned char*>(ttf), int(size), 16, &cfg);
  };
  mono.font = add(font_jbmono_regular_ttf, sizeof font_jbmono_regular_ttf);
  medium.font = add(font_orbitron_medium_ttf, sizeof font_orbitron_medium_ttf);
  bold.font = add(font_orbitron_bold_ttf, sizeof font_orbitron_bold_ttf);
  logo.font = tag.font = add(font_orbitron_black_ttf, sizeof font_orbitron_black_ttf);
}

void drawRomOverlay(ImVec2 viewport, const std::string& status, std::vector<UiAction>& out) {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float cx = viewport.x * 0.5f, cy = viewport.y * 0.5f;
  constexpr ImU32 middle = IM_COL32(6, 12, 28, 122), edge = IM_COL32(5, 9, 21, 178), corner = IM_COL32(4, 7, 16, 214);
  dl->AddRectFilledMultiColor({0, 0}, {cx, cy}, corner, edge, middle, edge);
  dl->AddRectFilledMultiColor({cx, 0}, {viewport.x, cy}, edge, corner, edge, middle);
  dl->AddRectFilledMultiColor({cx, cy}, viewport, middle, edge, corner, edge);
  dl->AddRectFilledMultiColor({0, cy}, {cx, viewport.y}, edge, middle, edge, corner);

  const float w = std::min(460.0f, viewport.x * 0.92f), h = 222;
  const ImVec2 a{cx - w * 0.5f, cy - h * 0.5f}, b{a.x + w, a.y + h};
  for (float grow = 40; grow > 0; grow -= 4)  // a soft shadow below the card
    dl->AddRectFilled({a.x - grow, a.y + 20 - grow}, {b.x + grow, b.y + 20 + grow}, IM_COL32(0, 0, 0, 13), 14 + grow);
  dl->AddRectFilled(a, b, IM_COL32(9, 15, 32, 209), 14);
  dl->AddRect(a, b, IM_COL32(88, 180, 255, 87), 14, 0, 1.5f);

  float x = slanted(dl, logo, {cx - 140, a.y + 26}, 3, "F-NERO", true) + 6;
  const float right = slanted(dl, tag, {x + 9, a.y + 34}, 2.9f, "3D VOXEL") + 9;
  dl->AddRect({x, a.y + 30}, {right, a.y + 51}, IM_COL32(34, 230, 255, 153), 4);
  Face line = mono;
  line.size *= std::min(1.0f, (w - 40) / width(line, status.c_str()));  // long errors shrink to the card
  centred(dl, line, cx, a.y + 71, IM_COL32(138, 163, 200, 255), status.c_str());

  const ImVec2 da{a.x + 29, a.y + 102}, db{b.x - 29, b.y - 27};
  ImGui::SetCursorScreenPos(da);
  if (ImGui::InvisibleButton("##dropzone", {db.x - da.x, db.y - da.y})) out.push_back({UiAction::browseRom});
  if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
  dl->AddRectFilled(da, db, IM_COL32(34, 230, 255, 18), 10);
  dashedRect(dl, {da.x + 1, da.y + 1}, {db.x - 1, db.y - 1}, 9);
  centred(dl, bold, cx, da.y + 28, kText, "Drop F-Zero SNES ROM (.sfc / .smc)");
  centred(dl, medium, cx, da.y + 50, kText, "or click to browse");
}

}  // namespace fnero::ui
