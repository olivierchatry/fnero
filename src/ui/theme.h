#pragma once
// styles.css in ImGui: the :root custom properties, the two font families, and the small set of CSS
// drawing primitives the HTML layout uses (rounded boxes with inside borders, linear / radial
// gradients, box-shadow, letter-spacing, synthetic italic, gradient text).
//
// Contract:
// - loadFonts() once after ImGui::CreateContext(): Orbitron (display) and JetBrains Mono (mono) are
//   embedded TTFs (CMake FetchContent, SIL OFL). Display faces fall back to JetBrains Mono for the
//   glyphs Orbitron lacks (◄ ► → ...), as a browser falls back along font-family. Glyphs neither face
//   has (❄ 🔥 💨) are skipped when drawing.
// - applyStyle() builds ImGui's style from the CSS variables (colours, radii, spacing).
// - All sizes are CSS px = ImGui logical units (SDL window points). Colours are CSS sRGB values,
//   blended in sRGB like the browser (the UI renders into a UNORM target).
// - Drawing helpers take an ImDrawList and absolute screen rectangles; layout is done by the caller.
#include <imgui.h>

#include <cstdint>
#include <initializer_list>
#include <string>
#include <string_view>

namespace fnero::ui {

// CSS colour helpers. ImU32 is ImGui's packed RGBA (IM_COL32 order).
constexpr ImU32 rgba(int r, int g, int b, float a = 1.0f) {
  return IM_COL32(r, g, b, int(a * 255.0f + 0.5f));
}
constexpr ImU32 hex(uint32_t rgb, float a = 1.0f) {
  return rgba(int(rgb >> 16 & 0xff), int(rgb >> 8 & 0xff), int(rgb & 0xff), a);
}
ImU32 withAlpha(ImU32 col, float alphaScale);

// :root custom properties.
namespace css {
inline constexpr ImU32 bgDeep = hex(0x070b18);
inline constexpr ImU32 panelBg = rgba(9, 15, 32, 0.82f);
inline constexpr ImU32 panelBorder = rgba(88, 180, 255, 0.34f);
inline constexpr ImU32 accentCyan = hex(0x22e6ff);
inline constexpr ImU32 accentGold = hex(0xffd43b);
inline constexpr ImU32 accentPink = hex(0xff3e9d);
inline constexpr ImU32 accentGreen = hex(0x2cf58a);
inline constexpr ImU32 accentRed = hex(0xff3855);
inline constexpr ImU32 textMain = hex(0xf0f6ff);
inline constexpr ImU32 textDim = hex(0x8aa3c8);
inline constexpr ImU32 white = hex(0xffffff);
}  // namespace css

enum class Family { display, mono };
// CSS font-weight -> the closest embedded face (display: 500/700/900, mono: 400/700/800).
ImFont* font(Family family, int weight);
void loadFonts();
void applyStyle();

struct TextStyle {
  Family family = Family::display;
  float size = 16;
  int weight = 400;
  ImU32 color = css::textMain;
  float letterSpacing = 0;  // em, CSS letter-spacing
  bool italic = false;      // font-style: italic (synthesized oblique, like the browser for Orbitron)
};

// CSS `line-height: normal` for the family at that size (also the drawn glyph box height).
float lineHeight(const TextStyle& style);
// Baseline offset below the top of that line box (hhea ascender).
float ascent(const TextStyle& style);
ImVec2 textSize(const TextStyle& style, std::string_view text);
// Draws one line with its line box's top-left at `pos` (text vertically centred in the line box).
// Returns the end x. A gradient (gradientStops != nullptr) colours the glyphs left to right like
// `background-clip: text` over the text's own box.
struct GradientStop {
  float t;
  ImU32 color;
};
float text(ImDrawList* dl, ImVec2 pos, const TextStyle& style, std::string_view s,
           std::initializer_list<GradientStop> gradient = {});
// text-shadow: 0 0 blur color (a soft halo built from offset copies), then the text.
float glowText(ImDrawList* dl, ImVec2 pos, const TextStyle& style, std::string_view s, ImU32 glow, float blur,
               ImVec2 offset = {0, 0});

// Boxes. Borders are drawn inside the rectangle (box-sizing: border-box).
void fillRect(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 col, float radius);
void borderRect(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 col, float radius, float width);
void dashedBorderRect(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 col, float radius, float width, float dash);
void box(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 bg, ImU32 border, float radius, float borderWidth);
// linear-gradient(angle, stops) filling a rounded rect. angleDeg follows CSS (90 = left to right,
// 135 = top-left to bottom-right, 180 = top to bottom).
void gradientRect(ImDrawList* dl, ImVec2 a, ImVec2 b, float radius, float angleDeg,
                  std::initializer_list<GradientStop> stops);
// radial-gradient(circle at center, inner, outer) over a rounded rect (farthest-corner extent).
void radialRect(ImDrawList* dl, ImVec2 a, ImVec2 b, float radius, ImU32 inner, ImU32 outer);
// box-shadow: offset blur color, approximated by stacked soft rounded rects.
void boxShadow(ImDrawList* dl, ImVec2 a, ImVec2 b, float radius, ImVec2 offset, float blur, ImU32 col);

// A clickable area at an absolute rectangle (ImGui::InvisibleButton). Returns true on click.
bool hitArea(const char* id, ImVec2 a, ImVec2 b, bool* hovered = nullptr);

// CSS `animation: pulseFast <period> infinite alternate` opacity (1 -> 0.35 -> 1 ...).
float pulseOpacity(double timeSec, double halfPeriodSec);

// A click on an overlay control, handled by the game flow (main.ts's event listeners).
struct UiAction {
  enum Kind {
    // ROM overlay / menu header
    browseRom, switchRom, toggleHz, toggleMute,
    // menu
    tabGp, tabPractice, league, track, difficulty, machine, rival, startRace,
    // pause / results
    resume, pauseRetry, pauseCam, pauseMenu, resultPrimary, resultRetry, resultMenu,
  } kind;
  int value = 0;
};

// --- Shared CSS components ---------------------------------------------------------------------
// .overlay backdrop over the whole viewport (radial gradient; backdrop-filter blur is not drawn).
void overlayBackdrop(ImDrawList* dl, ImVec2 size);
// .card / .menu-shell frame: box-shadow, panel background, 1.5px panel border, radius 14.
void cardFrame(ImDrawList* dl, ImVec2 a, ImVec2 b, bool menuShell = false);
// .logo-mark ("F-NERO" + boxed tag); `x` is the left edge, `y` the line top. Returns the width.
float logoWidth(std::string_view tag);
void logoMark(ImDrawList* dl, ImVec2 pos, std::string_view tag);
inline constexpr float kStartBtnHeight = 42;  // .start-btn: padding 13, Orbitron 16
inline constexpr float kSecBtnHeight = 38;    // .sec-btn: padding 11, border 1.5, Orbitron 13
// .start-btn (gradient, shadow, hover lift) and .sec-btn (.danger variant) at a rectangle.
bool startButton(const char* id, ImVec2 a, ImVec2 b, std::string_view label);
bool secButton(const char* id, ImVec2 a, ImVec2 b, std::string_view label, bool danger = false);
float startButtonWidth(std::string_view label);
float secButtonWidth(std::string_view label);

}  // namespace fnero::ui
