#include "ui/theme.h"

#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

#include "fonts/font_jbmono_bold.h"
#include "fonts/font_jbmono_extrabold.h"
#include "fonts/font_jbmono_regular.h"
#include "fonts/font_orbitron_black.h"
#include "fonts/font_orbitron_bold.h"
#include "fonts/font_orbitron_medium.h"

namespace fnero::ui {

namespace {

struct Faces {
  ImFont* display500 = nullptr;
  ImFont* display700 = nullptr;
  ImFont* display900 = nullptr;
  ImFont* mono400 = nullptr;
  ImFont* mono700 = nullptr;
  ImFont* mono800 = nullptr;
} faces;

// stb_truetype scales the hhea ascent - descent to the pixel size; CSS sizes the em. Orbitron's
// hhea box is exactly 1 em (750 + 250), JetBrains Mono's is 1.32 em (1020 + 300). CSS
// `line-height: normal` uses the same hhea box, so the ImGui pixel size is also the line height.
float emScale(Family f) { return f == Family::mono ? 1.32f : 1.0f; }

ImFont* addFont(const unsigned char* data, size_t size, const unsigned char* fallback, size_t fallbackSize) {
  ImGuiIO& io = ImGui::GetIO();
  ImFontConfig cfg;
  cfg.FontDataOwnedByAtlas = false;  // static embedded data
  ImFont* f = io.Fonts->AddFontFromMemoryTTF(const_cast<unsigned char*>(data), int(size), 16.0f, &cfg);
  if (fallback) {  // font-family fallback: glyphs missing from the first face come from this one
    ImFontConfig merge = cfg;
    merge.MergeMode = true;
    merge.DstFont = f;
    io.Fonts->AddFontFromMemoryTTF(const_cast<unsigned char*>(fallback), int(fallbackSize), 16.0f, &merge);
  }
  return f;
}

ImU32 lerpColor(ImU32 a, ImU32 b, float t) {
  t = std::clamp(t, 0.0f, 1.0f);
  auto ch = [&](int shift) {
    const float x = float(a >> shift & 0xff), y = float(b >> shift & 0xff);
    return ImU32(std::lround(x + (y - x) * t)) << shift;
  };
  return ch(IM_COL32_R_SHIFT) | ch(IM_COL32_G_SHIFT) | ch(IM_COL32_B_SHIFT) | ch(IM_COL32_A_SHIFT);
}

ImU32 sampleStops(std::initializer_list<GradientStop> stops, float t) {
  const GradientStop* s = stops.begin();
  const size_t n = stops.size();
  if (t <= s[0].t) return s[0].color;
  for (size_t i = 1; i < n; i++)
    if (t <= s[i].t) return lerpColor(s[i - 1].color, s[i].color, (t - s[i - 1].t) / std::max(1e-6f, s[i].t - s[i - 1].t));
  return s[n - 1].color;
}

// Recolour vertices [v0, v1) from a gradient along p0 -> p1, multiplying by each vertex's own
// alpha (ImGui's anti-aliasing fringe is alpha 0 on the outer ring).
void shade(ImDrawList* dl, int v0, int v1, ImVec2 p0, ImVec2 p1, std::initializer_list<GradientStop> stops) {
  const ImVec2 d{p1.x - p0.x, p1.y - p0.y};
  const float len2 = std::max(1e-6f, d.x * d.x + d.y * d.y);
  for (int i = v0; i < v1; i++) {
    ImDrawVert& v = dl->VtxBuffer[i];
    const float t = ((v.pos.x - p0.x) * d.x + (v.pos.y - p0.y) * d.y) / len2;
    const ImU32 c = sampleStops(stops, t);
    const float a = float(c >> IM_COL32_A_SHIFT & 0xff) * float(v.col >> IM_COL32_A_SHIFT & 0xff) / 255.0f;
    v.col = (c & ~IM_COL32_A_MASK) | ImU32(std::lround(a)) << IM_COL32_A_SHIFT;
  }
}

// Rounded rectangle outline as a closed point list, long edges subdivided so that per-vertex
// colours interpolate smoothly over a fan.
void roundedPath(std::vector<ImVec2>& out, ImVec2 a, ImVec2 b, float r, float maxEdge) {
  out.clear();
  r = std::min({r, (b.x - a.x) * 0.5f, (b.y - a.y) * 0.5f});
  const float pi = std::numbers::pi_v<float>;
  const ImVec2 centers[4] = {{b.x - r, a.y + r}, {b.x - r, b.y - r}, {a.x + r, b.y - r}, {a.x + r, a.y + r}};
  const float start[4] = {-pi / 2, 0, pi / 2, pi};
  const int arcSegs = r > 0 ? std::max(2, int(r / 2)) : 0;
  for (int c = 0; c < 4; c++) {
    for (int k = 0; k <= arcSegs; k++) {
      const float ang = start[c] + (pi / 2) * (arcSegs ? float(k) / arcSegs : 0.0f);
      out.push_back({centers[c].x + std::cos(ang) * r, centers[c].y + std::sin(ang) * r});
    }
    // edge to the next corner
    const ImVec2 from = out.back();
    const int nc = (c + 1) % 4;
    const ImVec2 to{centers[nc].x + std::cos(start[nc]) * r, centers[nc].y + std::sin(start[nc]) * r};
    const float len = std::hypot(to.x - from.x, to.y - from.y);
    const int steps = std::max(1, int(std::ceil(len / maxEdge)));
    for (int k = 1; k < steps; k++)
      out.push_back({from.x + (to.x - from.x) * k / steps, from.y + (to.y - from.y) * k / steps});
  }
}

float sdRoundRect(ImVec2 p, ImVec2 a, ImVec2 b, float r) {
  const float cx = (a.x + b.x) * 0.5f, cy = (a.y + b.y) * 0.5f;
  const float hx = (b.x - a.x) * 0.5f - r, hy = (b.y - a.y) * 0.5f - r;
  const float qx = std::abs(p.x - cx) - hx, qy = std::abs(p.y - cy) - hy;
  const float ox = std::max(qx, 0.0f), oy = std::max(qy, 0.0f);
  return std::sqrt(ox * ox + oy * oy) + std::min(std::max(qx, qy), 0.0f) - r;
}

}  // namespace

ImU32 withAlpha(ImU32 col, float alphaScale) {
  const float a = float(col >> IM_COL32_A_SHIFT & 0xff) * std::clamp(alphaScale, 0.0f, 1.0f);
  return (col & ~IM_COL32_A_MASK) | ImU32(std::lround(a)) << IM_COL32_A_SHIFT;
}

ImFont* font(Family family, int weight) {
  if (family == Family::display) return weight >= 800 ? faces.display900 : weight >= 600 ? faces.display700 : faces.display500;
  return weight >= 800 ? faces.mono800 : weight >= 600 ? faces.mono700 : faces.mono400;
}

void loadFonts() {
  faces.mono400 = addFont(font_jbmono_regular_ttf, sizeof font_jbmono_regular_ttf, nullptr, 0);
  faces.mono700 = addFont(font_jbmono_bold_ttf, sizeof font_jbmono_bold_ttf, nullptr, 0);
  faces.mono800 = addFont(font_jbmono_extrabold_ttf, sizeof font_jbmono_extrabold_ttf, nullptr, 0);
  faces.display500 = addFont(font_orbitron_medium_ttf, sizeof font_orbitron_medium_ttf, font_jbmono_regular_ttf,
                             sizeof font_jbmono_regular_ttf);
  faces.display700 = addFont(font_orbitron_bold_ttf, sizeof font_orbitron_bold_ttf, font_jbmono_bold_ttf,
                             sizeof font_jbmono_bold_ttf);
  faces.display900 = addFont(font_orbitron_black_ttf, sizeof font_orbitron_black_ttf, font_jbmono_extrabold_ttf,
                             sizeof font_jbmono_extrabold_ttf);
  ImGui::GetIO().FontDefault = faces.mono400;
}

void applyStyle() {
  ImGuiStyle& s = ImGui::GetStyle();
  ImGui::StyleColorsDark(&s);
  auto v4 = [](ImU32 c) { return ImGui::ColorConvertU32ToFloat4(c); };
  s.WindowPadding = {0, 0};
  s.WindowBorderSize = 0;
  s.WindowRounding = 14;  // .menu-shell / .card border-radius
  s.ChildRounding = 10;   // .panel
  s.FrameRounding = 6;    // .chip-btn
  s.FramePadding = {11, 7};
  s.ItemSpacing = {8, 8};
  s.ScrollbarSize = 8;
  s.ScrollbarRounding = 4;
  s.FontSizeBase = 13 * emScale(Family::mono);
  s.Colors[ImGuiCol_Text] = v4(css::textMain);
  s.Colors[ImGuiCol_TextDisabled] = v4(css::textDim);
  s.Colors[ImGuiCol_WindowBg] = v4(css::panelBg);
  s.Colors[ImGuiCol_ChildBg] = v4(rgba(12, 20, 42, 0.65f));
  s.Colors[ImGuiCol_Border] = v4(css::panelBorder);
  s.Colors[ImGuiCol_Button] = v4(rgba(255, 255, 255, 0.07f));
  s.Colors[ImGuiCol_ButtonHovered] = v4(rgba(34, 230, 255, 0.16f));
  s.Colors[ImGuiCol_ButtonActive] = v4(rgba(34, 230, 255, 0.22f));
  s.Colors[ImGuiCol_ScrollbarBg] = v4(rgba(0, 0, 0, 0));
  s.Colors[ImGuiCol_ScrollbarGrab] = v4(css::panelBorder);
  s.Colors[ImGuiCol_ScrollbarGrabHovered] = v4(css::accentCyan);
  s.Colors[ImGuiCol_ScrollbarGrabActive] = v4(css::accentCyan);
}

float lineHeight(const TextStyle& style) { return style.size * emScale(style.family); }
float ascent(const TextStyle& style) { return style.size * (style.family == Family::mono ? 1.02f : 0.75f); }

ImVec2 textSize(const TextStyle& style, std::string_view s) {
  ImFont* f = font(style.family, style.weight);
  const float px = lineHeight(style);
  ImFontBaked* baked = f->GetFontBaked(px);
  float w = 0;
  const char* p = s.data();
  const char* end = p + s.size();
  while (p < end) {
    unsigned int c = 0;
    p += ImTextCharFromUtf8(&c, p, end);
    if (c == IM_UNICODE_CODEPOINT_INVALID || c > IM_UNICODE_CODEPOINT_MAX) continue;  // astral (emoji): no face has it
    const ImFontGlyph* g = baked->FindGlyphNoFallback(ImWchar(c));
    if (!g) continue;
    w += g->AdvanceX + style.letterSpacing * style.size;
  }
  return {w, px};
}

float text(ImDrawList* dl, ImVec2 pos, const TextStyle& style, std::string_view s,
           std::initializer_list<GradientStop> gradient) {
  ImFont* f = font(style.family, style.weight);
  const float px = lineHeight(style);
  ImFontBaked* baked = f->GetFontBaked(px);
  const int v0 = dl->VtxBuffer.Size;
  float x = pos.x;
  const char* p = s.data();
  const char* end = p + s.size();
  while (p < end) {
    unsigned int c = 0;
    p += ImTextCharFromUtf8(&c, p, end);
    if (c == IM_UNICODE_CODEPOINT_INVALID || c > IM_UNICODE_CODEPOINT_MAX) continue;  // astral (emoji): no face has it
    const ImFontGlyph* g = baked->FindGlyphNoFallback(ImWchar(c));
    if (!g) continue;  // no face has it (colour emoji): the browser would use an emoji font
    if (g->Visible) f->RenderChar(dl, px, ImVec2(x, pos.y), style.color, ImWchar(c));
    x += g->AdvanceX + style.letterSpacing * style.size;
  }
  const int v1 = dl->VtxBuffer.Size;
  if (gradient.size() >= 2) shade(dl, v0, v1, pos, ImVec2(x, pos.y), gradient);
  if (style.italic) {  // synthetic oblique: skew x by 1/4 of the height above the baseline
    const float baseline = pos.y + baked->Ascent;
    for (int i = v0; i < v1; i++) dl->VtxBuffer[i].pos.x += (baseline - dl->VtxBuffer[i].pos.y) * 0.25f;
  }
  return x;
}

float glowText(ImDrawList* dl, ImVec2 pos, const TextStyle& style, std::string_view s, ImU32 glow, float blur,
               ImVec2 offset) {
  // A gaussian halo of radius `blur` approximated by rings of faint copies.
  TextStyle g = style;
  const int rings = 3, spokes = 12;
  const float a = float(glow >> IM_COL32_A_SHIFT & 0xff) / 255.0f;
  for (int r = rings; r >= 1; r--) {
    const float rad = blur * 0.5f * float(r) / rings;
    g.color =(glow & ~IM_COL32_A_MASK) | ImU32(std::lround(255.0f * a * 1.6f / spokes)) << IM_COL32_A_SHIFT;
    for (int k = 0; k < spokes; k++) {
      const float ang = 2 * std::numbers::pi_v<float> * k / spokes;
      text(dl, {pos.x + offset.x + std::cos(ang) * rad, pos.y + offset.y + std::sin(ang) * rad}, g, s);
    }
  }
  return text(dl, pos, style, s);
}

void fillRect(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 col, float radius) {
  if ((col >> IM_COL32_A_SHIFT & 0xff) == 0) return;
  dl->AddRectFilled(a, b, col, radius);
}

void borderRect(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 col, float radius, float width) {
  if ((col >> IM_COL32_A_SHIFT & 0xff) == 0 || width <= 0) return;
  const float h = width * 0.5f;
  dl->AddRect({a.x + h, a.y + h}, {b.x - h, b.y - h}, col, std::max(0.0f, radius - h), 0, width);
}

void dashedBorderRect(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 col, float radius, float width, float dash) {
  const float h = width * 0.5f;
  std::vector<ImVec2> path;
  roundedPath(path, {a.x + h, a.y + h}, {b.x - h, b.y - h}, std::max(0.0f, radius - h), 1.0f);
  // Walk the outline, drawing every other `dash` length.
  float acc = 0;
  bool on = true;
  for (size_t i = 0; i < path.size(); i++) {
    const ImVec2 p = path[i], q = path[(i + 1) % path.size()];
    if (on) dl->AddLine(p, q, col, width);
    acc += std::hypot(q.x - p.x, q.y - p.y);
    if (acc >= dash) {
      acc = 0;
      on = !on;
    }
  }
}

void box(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 bg, ImU32 border, float radius, float borderWidth) {
  fillRect(dl, a, b, bg, radius);
  borderRect(dl, a, b, border, radius, borderWidth);
}

void gradientRect(ImDrawList* dl, ImVec2 a, ImVec2 b, float radius, float angleDeg,
                  std::initializer_list<GradientStop> stops) {
  // CSS gradient line: through the centre along (sin θ, -cos θ), long enough that the corners
  // perpendicular to it get the end colours.
  const float th = angleDeg * std::numbers::pi_v<float> / 180.0f;
  const ImVec2 dir{std::sin(th), -std::cos(th)};
  const float w = b.x - a.x, h = b.y - a.y;
  const float len = std::abs(w * dir.x) + std::abs(h * dir.y);
  const ImVec2 c{(a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f};
  const ImVec2 p0{c.x - dir.x * len * 0.5f, c.y - dir.y * len * 0.5f}, p1{c.x + dir.x * len * 0.5f, c.y + dir.y * len * 0.5f};
  if (stops.size() <= 2) {
    const int v0 = dl->VtxBuffer.Size;
    dl->AddRectFilled(a, b, IM_COL32_WHITE, radius);
    shade(dl, v0, dl->VtxBuffer.Size, p0, p1, stops);
    return;
  }
  // More than two stops: perimeter vertices would interpolate linearly across a middle stop, so the
  // fill is cut into one convex slab per stop interval (each vertex then lies inside its interval).
  // Slabs are drawn without anti-aliasing (no seams); a gradient 1px anti-aliased outline smooths the
  // outer edge.
  std::vector<ImVec2> path, piece, next;
  roundedPath(path, a, b, radius, 4.0f);
  const ImVec2 d{p1.x - p0.x, p1.y - p0.y};
  const float len2 = std::max(1e-6f, d.x * d.x + d.y * d.y);
  auto tOf = [&](ImVec2 p) { return ((p.x - p0.x) * d.x + (p.y - p0.y) * d.y) / len2; };
  // Sutherland-Hodgman against t >= bound (sign 1) or t <= bound (sign -1).
  auto clip = [&](float bound, float sign) {
    next.clear();
    for (size_t i = 0; i < piece.size(); i++) {
      const ImVec2 u = piece[i], v = piece[(i + 1) % piece.size()];
      const float fu = sign * (tOf(u) - bound), fv = sign * (tOf(v) - bound);
      if (fu >= 0) next.push_back(u);
      if ((fu >= 0) != (fv >= 0)) {
        const float k = fu / (fu - fv);
        next.push_back({u.x + (v.x - u.x) * k, u.y + (v.y - u.y) * k});
      }
    }
    piece.swap(next);
  };
  const ImDrawListFlags flags = dl->Flags;
  dl->Flags &= ~ImDrawListFlags_AntiAliasedFill;
  const GradientStop* s = stops.begin();
  for (size_t i = 1; i < stops.size(); i++) {
    piece = path;
    if (i > 1) clip(s[i - 1].t, 1);
    if (i + 1 < stops.size()) clip(s[i].t, -1);
    if (piece.size() < 3) continue;
    const int v0 = dl->VtxBuffer.Size;
    dl->AddConvexPolyFilled(piece.data(), int(piece.size()), IM_COL32_WHITE);
    const ImVec2 q0{p0.x + d.x * s[i - 1].t, p0.y + d.y * s[i - 1].t};
    const ImVec2 q1{p0.x + d.x * s[i].t, p0.y + d.y * s[i].t};
    shade(dl, v0, dl->VtxBuffer.Size, q0, q1, {{0, s[i - 1].color}, {1, s[i].color}});
  }
  dl->Flags = flags;
  const int v0 = dl->VtxBuffer.Size;
  dl->AddPolyline(path.data(), int(path.size()), IM_COL32_WHITE, ImDrawFlags_Closed, 1.0f);
  shade(dl, v0, dl->VtxBuffer.Size, p0, p1, stops);
}

void radialRect(ImDrawList* dl, ImVec2 a, ImVec2 b, float radius, ImU32 inner, ImU32 outer) {
  std::vector<ImVec2> path;
  roundedPath(path, a, b, radius, 24.0f);
  const ImVec2 c{(a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f};
  const float R = std::hypot((b.x - a.x) * 0.5f, (b.y - a.y) * 0.5f);  // farthest-corner
  // Fan from the centre: colour is exact along each spoke (distance grows linearly), and the
  // subdivided outline keeps the spokes close together. Two rings keep the falloff round.
  const int rings = 4;
  const int n = int(path.size());
  const ImVec2 uv = dl->_Data->TexUvWhitePixel;
  dl->PrimReserve(n * 3 * (2 * rings - 1), n * rings + 1);
  const ImDrawIdx base = ImDrawIdx(dl->_VtxCurrentIdx);
  dl->PrimWriteVtx(c, uv, inner);
  for (int r = 1; r <= rings; r++) {
    const float f = float(r) / rings;
    for (int i = 0; i < n; i++) {
      const ImVec2 p{c.x + (path[i].x - c.x) * f, c.y + (path[i].y - c.y) * f};
      dl->PrimWriteVtx(p, uv, lerpColor(inner, outer, std::hypot(p.x - c.x, p.y - c.y) / R));
    }
  }
  auto ring = [&](int r, int i) { return ImDrawIdx(base + 1 + (r - 1) * n + (i % n)); };
  for (int i = 0; i < n; i++) dl->PrimWriteIdx(base), dl->PrimWriteIdx(ring(1, i)), dl->PrimWriteIdx(ring(1, i + 1));
  for (int r = 2; r <= rings; r++)
    for (int i = 0; i < n; i++) {
      dl->PrimWriteIdx(ring(r - 1, i)), dl->PrimWriteIdx(ring(r, i)), dl->PrimWriteIdx(ring(r, i + 1));
      dl->PrimWriteIdx(ring(r - 1, i)), dl->PrimWriteIdx(ring(r, i + 1)), dl->PrimWriteIdx(ring(r - 1, i + 1));
    }
}

void boxShadow(ImDrawList* dl, ImVec2 a, ImVec2 b, float radius, ImVec2 offset, float blur, ImU32 col) {
  // CSS paints an outer shadow only outside the border box: a gaussian (sigma = blur / 2) of the
  // offset box, sampled on a grid around the element. Grid lines run along the box edges and the
  // corner arcs' extents, so no cell straddles the box (the box backgrounds are translucent);
  // cells in the corner squares are split into 0.5px cells and kept when outside the rounded shape.
  const float sigma = std::max(0.5f, blur * 0.5f);
  radius = std::min({radius, (b.x - a.x) * 0.5f, (b.y - a.y) * 0.5f});
  const ImVec2 sa{a.x + offset.x, a.y + offset.y}, sb{b.x + offset.x, b.y + offset.y};
  const float reach = blur * 1.5f;
  const ImVec2 ga{std::min(a.x, sa.x - reach), std::min(a.y, sa.y - reach)};
  const ImVec2 gb{std::max(b.x, sb.x + reach), std::max(b.y, sb.y + reach)};
  const float cell = std::clamp(blur / 3.0f, 4.0f, 24.0f);
  auto lines = [&](float g0, float g1, float e0, float e1) {
    std::vector<float> v;
    for (float x = g0; x < g1; x += cell) v.push_back(x);
    v.push_back(g1);
    for (float x : {e0, e0 + radius, e1 - radius, e1})
      if (x > g0 && x < g1) v.push_back(x);
    std::sort(v.begin(), v.end());
    v.erase(std::unique(v.begin(), v.end(), [](float p, float q) { return q - p < 0.01f; }), v.end());
    return v;
  };
  const std::vector<float> xs = lines(ga.x, gb.x, a.x, b.x), ys = lines(ga.y, gb.y, a.y, b.y);
  const float alpha = float(col >> IM_COL32_A_SHIFT & 0xff);
  auto at = [&](float x, float y) {
    const float d = sdRoundRect({x, y}, sa, sb, radius);
    return 0.5f * std::erfc(d / (sigma * std::numbers::sqrt2_v<float>));
  };
  const ImVec2 uv = dl->_Data->TexUvWhitePixel;
  auto quad = [&](float x0, float y0, float x1, float y1) {
    const ImVec2 q[4] = {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}};
    float f[4], maxF = 0;
    for (int k = 0; k < 4; k++) maxF = std::max(maxF, f[k] = at(q[k].x, q[k].y));
    if (maxF * alpha < 0.5f) return;
    dl->PrimReserve(6, 4);
    const ImDrawIdx base = ImDrawIdx(dl->_VtxCurrentIdx);
    for (int k = 0; k < 4; k++)
      dl->PrimWriteVtx(q[k], uv, (col & ~IM_COL32_A_MASK) | ImU32(std::lround(alpha * f[k])) << IM_COL32_A_SHIFT);
    dl->PrimWriteIdx(base), dl->PrimWriteIdx(ImDrawIdx(base + 1)), dl->PrimWriteIdx(ImDrawIdx(base + 2));
    dl->PrimWriteIdx(base), dl->PrimWriteIdx(ImDrawIdx(base + 2)), dl->PrimWriteIdx(ImDrawIdx(base + 3));
  };
  for (size_t j = 0; j + 1 < ys.size(); j++) {
    const float y0 = ys[j], y1 = ys[j + 1], cy = (y0 + y1) * 0.5f;
    for (size_t i = 0; i + 1 < xs.size(); i++) {
      const float x0 = xs[i], x1 = xs[i + 1], cx = (x0 + x1) * 0.5f;
      const bool inRect = cx > a.x && cx < b.x && cy > a.y && cy < b.y;
      if (!inRect) {
        quad(x0, y0, x1, y1);
        continue;
      }
      const bool corner = (cx < a.x + radius || cx > b.x - radius) && (cy < a.y + radius || cy > b.y - radius);
      if (!corner) continue;  // under the box
      // Half-pixel cells, kept up to the arc's anti-aliased edge (no dark seam between the two).
      for (float py = y0; py < y1; py += 0.5f)
        for (float px = x0; px < x1; px += 0.5f) {
          const float qx = std::min(x1, px + 0.5f), qy = std::min(y1, py + 0.5f);
          if (sdRoundRect({(px + qx) * 0.5f, (py + qy) * 0.5f}, a, b, radius) > -0.4f) quad(px, py, qx, qy);
        }
    }
  }
}

bool hitArea(const char* id, ImVec2 a, ImVec2 b, bool* hovered) {
  ImGui::SetCursorScreenPos(a);
  const bool clicked = ImGui::InvisibleButton(id, {std::max(1.0f, b.x - a.x), std::max(1.0f, b.y - a.y)});
  const bool hov = ImGui::IsItemHovered();
  if (hov) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);  // cursor: pointer
  if (hovered) *hovered = hov;
  return clicked;
}

float pulseOpacity(double timeSec, double halfPeriodSec) {
  double p = std::fmod(timeSec, 2 * halfPeriodSec) / halfPeriodSec;
  if (p > 1) p = 2 - p;
  const double e = p * p * (3 - 2 * p);  // CSS `ease` is close to smoothstep
  return float(1 - 0.65 * e);
}

}  // namespace fnero::ui

namespace fnero::ui {

void overlayBackdrop(ImDrawList* dl, ImVec2 size) {
  // radial-gradient(circle at center, rgba(6, 12, 28, 0.48), rgba(4, 7, 16, 0.84))
  radialRect(dl, {0, 0}, size, 0, rgba(6, 12, 28, 0.48f), rgba(4, 7, 16, 0.84f));
}

void cardFrame(ImDrawList* dl, ImVec2 a, ImVec2 b, bool menuShell) {
  if (menuShell) {  // 0 20px 60px rgba(0,0,0,0.65), 0 0 40px rgba(34,230,255,0.14)
    boxShadow(dl, a, b, 14, {0, 20}, 60, rgba(0, 0, 0, 0.65f));
    boxShadow(dl, a, b, 14, {0, 0}, 40, rgba(34, 230, 255, 0.14f));
  } else {  // 0 20px 60px rgba(0,0,0,0.7)
    boxShadow(dl, a, b, 14, {0, 20}, 60, rgba(0, 0, 0, 0.7f));
  }
  box(dl, a, b, css::panelBg, css::panelBorder, 14, 1.5f);
}

namespace {
const TextStyle kLogo{Family::display, 30, 900, css::white, 0.1f, true};
const TextStyle kLogoTag{Family::display, 13, 900, css::accentCyan, 0.22f, true};
}  // namespace

float logoWidth(std::string_view tag) {
  return textSize(kLogo, "F-NERO").x + 6 + textSize(kLogoTag, tag).x + 16 + 2;
}

void logoMark(ImDrawList* dl, ImVec2 pos, std::string_view tag) {
  // linear-gradient(90deg, #fff 0%, #3ce8ff 48%, #ffd43b 100%) clipped to the text.
  const float x = text(dl, pos, kLogo, "F-NERO", {{0, hex(0xffffff)}, {0.48f, hex(0x3ce8ff)}, {1, hex(0xffd43b)}});
  // span: margin-left 6, padding 3/8, 1px border rgba(34,230,255,0.6), radius 4, vertical-align middle.
  const ImVec2 ts = textSize(kLogoTag, tag);
  const float h = ts.y + 6 + 2;
  const ImVec2 a{x + 6, pos.y + 15 - h * 0.5f};
  borderRect(dl, a, {a.x + ts.x + 16 + 2, a.y + h}, rgba(34, 230, 255, 0.6f), 4, 1);
  text(dl, {a.x + 9, a.y + 4}, kLogoTag, tag);
}

float startButtonWidth(std::string_view label) {
  return textSize({Family::display, 16, 900, css::white, 0.14f, true}, label).x + 40;
}
float secButtonWidth(std::string_view label) {
  return textSize({Family::display, 13, 800, css::textMain, 0.1f}, label).x + 32 + 3;
}

bool startButton(const char* id, ImVec2 a, ImVec2 b, std::string_view label) {
  bool hov = false;
  const bool clicked = hitArea(id, a, b, &hov);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  if (hov) a.y -= 1, b.y -= 1;  // transform: translateY(-1px)
  boxShadow(dl, a, b, 8, {0, 8}, 28, rgba(0, 140, 255, 0.42f));
  // filter: brightness(1.12) on hover
  auto bright = [&](uint32_t c) {
    if (!hov) return hex(c);
    auto ch = [&](int s) { return std::min(255, int(std::lround(float(c >> s & 0xff) * 1.12f))); };
    return rgba(ch(16), ch(8), ch(0));
  };
  gradientRect(dl, a, b, 8, 90, {{0, bright(0x00c6ff)}, {0.55f, bright(0x0072ff)}, {1, bright(0xff2e93)}});
  const TextStyle st{Family::display, 16, 900, css::white, 0.14f, true};
  const ImVec2 ts = textSize(st, label);
  text(dl, {(a.x + b.x - ts.x) * 0.5f, (a.y + b.y - ts.y) * 0.5f}, st, label);
  return clicked;
}

bool secButton(const char* id, ImVec2 a, ImVec2 b, std::string_view label, bool danger) {
  bool hov = false;
  const bool clicked = hitArea(id, a, b, &hov);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  ImU32 bg = rgba(255, 255, 255, 0.07f), border = rgba(140, 180, 255, 0.35f);
  if (hov) {
    bg = danger ? rgba(255, 56, 85, 0.2f) : rgba(34, 230, 255, 0.15f);
    border = danger ? css::accentRed : css::accentCyan;
  }
  box(dl, a, b, bg, border, 8, 1.5f);
  const TextStyle st{Family::display, 13, 800, css::textMain, 0.1f};
  const ImVec2 ts = textSize(st, label);
  text(dl, {(a.x + b.x - ts.x) * 0.5f, (a.y + b.y - ts.y) * 0.5f}, st, label);
  return clicked;
}

}  // namespace fnero::ui
