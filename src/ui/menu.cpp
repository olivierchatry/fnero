#include "ui/menu.h"

#include <algorithm>
#include <array>
#include <cstdio>

#include "engine/fzero_physics.h"

namespace fnero::ui {

namespace {

// Text styles of styles.css.
const TextStyle kSectionLabel{Family::display, 11, 800, css::textDim, 0.14f};
const TextStyle kChip{Family::mono, 11, 700, css::textMain, 0.06f};
const TextStyle kRomBadge{Family::mono, 11, 400, css::accentGreen, 0.06f};
const TextStyle kTab{Family::display, 13, 800, css::textDim, 0.1f, true};
const TextStyle kLeagueName{Family::display, 14, 700, css::textMain, 0.08f, true};
const TextStyle kLeagueSpan{Family::mono, 9.5f, 400, css::textDim};
const TextStyle kGpItem{Family::mono, 12, 400, css::textMain};
const TextStyle kGpVenue{Family::mono, 10.5f, 400, css::textDim};
const TextStyle kTrackChip{Family::mono, 10.5f, 700, css::textMain};
const TextStyle kThumbTitle{Family::display, 15, 900, css::accentCyan, 0, true};
const TextStyle kThumbMeta{Family::mono, 10.5f, 400, css::textDim};
const TextStyle kThumbBest{Family::mono, 11, 400, css::accentGold};
const TextStyle kDiff{Family::mono, 10.5f, 700, css::textDim};
const TextStyle kMachineBtn{Family::display, 11.5f, 800, css::textDim, 0, true};
const TextStyle kPilotNum{Family::display, 19, 900, css::accentGold, 0, true};
const TextStyle kPilotMachine{Family::display, 12, 800, css::textMain, 0.06f};
const TextStyle kPilotSub{Family::mono, 10, 400, css::textDim};
const TextStyle kStat{Family::mono, 11, 400, css::textMain};
const TextStyle kLegend{Family::mono, 11, 400, css::textDim};
const TextStyle kLegendKey{Family::mono, 11, 700, css::accentCyan};

constexpr std::array<const char*, 3> kLeagueNames{"KNIGHT", "QUEEN", "KING"};
constexpr std::array<const char*, 3> kLeagueSpans{"MUTE CITY I \u2192 SILENCE", "MUTE CITY II \u2192 WHITE LAND II",
                                                  "MUTE CITY III \u2192 FIRE FIELD"};
constexpr std::array<const char*, 4> kDiffLabels{"BEGINNER", "STANDARD", "EXPERT", "MASTER"};
constexpr std::array<const char*, 4> kMachineLabels{"BLUE FALCON", "WILD GOOSE", "GOLDEN FOX", "FIRE STINGRAY"};
constexpr std::array<std::pair<const char*, const char*>, 8> kLegendItems{{
    {"W / \u2191", "GAS"},
    {"S / \u2193", "BRAKE / AIR GLIDE"},
    {"A D / \u2190 \u2192", "STEER"},
    {"Q / E", "L/R BANK & STRAFE"},
    {"SPACE / SHIFT", "S-JET BOOST"},
    {"C", "CAMERA"},
    {"R", "RESTART"},
    {"M", "MUTE"},
}};

// A one-line label centred in a box.
void centeredText(ImDrawList* dl, ImVec2 a, ImVec2 b, const TextStyle& s, std::string_view t) {
  const ImVec2 ts = textSize(s, t);
  text(dl, {(a.x + b.x - ts.x) * 0.5f, (a.y + b.y - ts.y) * 0.5f}, s, t);
}

// Text whose line box is vertically centred on the box, at left x.
void leftText(ImDrawList* dl, float x, ImVec2 a, ImVec2 b, const TextStyle& s, std::string_view t) {
  text(dl, {x, (a.y + b.y - lineHeight(s)) * 0.5f}, s, t);
}

// Greedy word wrap (CSS white-space: normal) of `s` into lines no wider than maxW.
std::vector<std::string> wrapWords(const TextStyle& style, std::string_view s, float maxW) {
  std::vector<std::string> lines;
  std::string line;
  size_t pos = 0;
  while (pos <= s.size()) {
    size_t end = s.find(' ', pos);
    if (end == std::string_view::npos) end = s.size();
    const std::string word(s.substr(pos, end - pos));
    const std::string candidate = line.empty() ? word : line + " " + word;
    if (!line.empty() && textSize(style, candidate).x > maxW) {
      lines.push_back(line);
      line = word;
    } else {
      line = candidate;
    }
    pos = end + 1;
  }
  if (!line.empty()) lines.push_back(line);
  return lines;
}

float buttonH(const TextStyle& s, float padY, float border) { return lineHeight(s) + 2 * padY + 2 * border; }

// .chip-btn (hover: cyan border, cyan tint)
bool chipButton(const char* id, ImDrawList* dl, ImVec2 a, ImVec2 b, std::string_view label) {
  bool hov = false;
  const bool clicked = hitArea(id, a, b, &hov);
  box(dl, a, b, hov ? rgba(34, 230, 255, 0.16f) : rgba(255, 255, 255, 0.07f),
      hov ? css::accentCyan : rgba(138, 163, 200, 0.35f), 6, 1);
  centeredText(dl, a, b, kChip, label);
  return clicked;
}
float chipWidth(std::string_view label) { return textSize(kChip, label).x + 22 + 2; }

// Footer legend items, flex-wrap rows (gap 10 18) centred.
struct LegendRow {
  int begin, end;
  float width;
};
float legendItemW(int i) {
  return textSize(kLegendKey, kLegendItems[size_t(i)].first).x + 4 + textSize(kLegend, std::string(" ") + kLegendItems[size_t(i)].second).x;
}
std::vector<LegendRow> legendRows(float width) {
  std::vector<LegendRow> rows;
  for (int i = 0; i < int(kLegendItems.size()); i++) {
    const float w = legendItemW(i);
    if (rows.empty() || rows.back().width + 18 + w > width) rows.push_back({i, i + 1, w});
    else rows.back().end = i + 1, rows.back().width += 18 + w;
  }
  return rows;
}

}  // namespace

void drawMenuOverlay(ImVec2 viewport, const MenuView& v, std::vector<UiAction>& out) {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  overlayBackdrop(dl, viewport);
  if (!v.rom) return;
  const FZeroRomData& rom = *v.rom;
  const bool gp = v.mode == GameMode::grand_prix;

  // ---- Layout (heights of the CSS boxes) ----
  const float shellW = std::min(1040.0f, viewport.x * 0.96f);
  const float innerW = shellW - 2 * 22 - 3;
  const float logoH = 30, badgeH = lineHeight(kRomBadge);
  const float headerH = logoH + 6 + badgeH + 12 + 1;

  const float colGap = 16;
  // @media (max-width: 820px) { .menu-grid { grid-template-columns: 1fr } }: stack the two panels.
  const bool stacked = viewport.x <= 820;
  const float leftW = stacked ? innerW : (innerW - colGap) * 1.08f / 2.0f;
  const float tabH = buttonH(kTab, 10, 1.5f);
  const float labelH = lineHeight(kSectionLabel);
  // .league-btn span text wraps at spaces inside the 1fr column (min-content is one word).
  const float leagueW = (leftW - 2 - 28 - 16) / 3;
  std::array<std::vector<std::string>, 3> spanLines;
  size_t maxLines = 1;
  for (size_t i = 0; i < 3; i++) {
    spanLines[i] = wrapWords(kLeagueSpan, kLeagueSpans[i], leagueW - 23);
    maxLines = std::max(maxLines, spanLines[i].size());
  }
  const float leagueH = 3 + 20 + lineHeight(kLeagueName) + 4 + float(maxLines) * lineHeight(kLeagueSpan);
  const float gpItemH = buttonH(kGpItem, 7, 0);
  const float chipH = buttonH(kTrackChip, 7, 1);
  const float thumbBarH = 92 + 2 + 16 + 2;
  const float diffH = buttonH(kDiff, 7, 1);
  const float subPanelH = gp ? labelH + 6 + leagueH + 10 + 5 * gpItemH + 4 * 5
                             : labelH + 6 + 5 * chipH + 4 * 5 + 8 + thumbBarH;
  const float leftH = 28 + 2 + tabH + 10 + subPanelH + 10 + 12 + labelH + 10 + diffH;
  const float machineBtnH = buttonH(kMachineBtn, 8, 1.5f);
  const float statRowH = lineHeight(kStat);
  const float rightH = 28 + 2 + labelH + 10 + 2 * machineBtnH + 6 + 10 + 175 + 10 + 5 * statRowH + 4 * 6 + 10 + kStartBtnHeight;
  const float gridH = stacked ? leftH + colGap + rightH : std::max(leftH, rightH);
  const std::vector<LegendRow> rows = legendRows(innerW);
  const float legendLineH = lineHeight(kLegend);
  const float footerH = 1 + 8 + float(rows.size()) * legendLineH + float(rows.size() - 1) * 10;
  const float shellH = 1.5f + 18 + headerH + 14 + gridH + 14 + footerH + 14 + 1.5f;

  // .overlay centres the shell. C++ only (codex final review, finding 11): a shell taller than the
  // window scrolls (mouse wheel / trackpad), like the CSS overflow-y: auto. Every drawing and hit
  // area below is placed from the scrolled origin; the Dummy at the end gives the window its height.
  const float scrollY = ImGui::GetScrollY();
  const ImVec2 s0{(viewport.x - shellW) * 0.5f, std::max(16.0f, (viewport.y - shellH) * 0.5f) - scrollY};
  cardFrame(dl, s0, {s0.x + shellW, s0.y + shellH}, true);
  const float x0 = s0.x + 1.5f + 22, x1 = x0 + innerW;
  float y = s0.y + 1.5f + 18;

  // ---- .menu-header ----
  {
    logoMark(dl, {x0, y}, "VOXEL");
    text(dl, {x0, y + logoH + 6}, kRomBadge, v.romBadge);
    const float contentH = logoH + 6 + badgeH;
    const float chipH2 = buttonH(kChip, 7, 1);
    const float cy = y + (contentH - chipH2) * 0.5f;
    const std::array<std::string_view, 3> labels{v.hzLabel, v.muteLabel, "LOAD ROM"};
    float total = -8;
    for (auto l : labels) total += chipWidth(l) + 8;
    float cx = x1 - total;
    const std::array<UiAction::Kind, 3> kinds{UiAction::toggleHz, UiAction::toggleMute, UiAction::browseRom};
    const std::array<const char*, 3> ids{"##hz", "##mute", "##loadrom"};
    for (size_t i = 0; i < 3; i++) {
      const float w = chipWidth(labels[i]);
      if (chipButton(ids[i], dl, {cx, cy}, {cx + w, cy + chipH2}, labels[i])) out.push_back({kinds[i]});
      cx += w + 8;
    }
    y += contentH + 12;
    dl->AddRectFilled({x0, y}, {x1, y + 1}, rgba(255, 255, 255, 0.1f));
    y += 1 + 14;
  }

  // ---- .menu-grid: left .panel ----
  const float gridTop = y;
  {
    const ImVec2 pa{x0, gridTop}, pb{x0 + leftW, gridTop + (stacked ? leftH : gridH)};
    box(dl, pa, pb, rgba(12, 20, 42, 0.65f), rgba(110, 170, 255, 0.22f), 10, 1);
    const float l = pa.x + 15, r = pb.x - 15, w = r - l;
    float py = pa.y + 15;

    // .mode-tabs
    const float tabW = (w - 8) * 0.5f;
    for (int i = 0; i < 2; i++) {
      const ImVec2 a{l + i * (tabW + 8), py}, b{a.x + tabW, py + tabH};
      const bool active = (i == 0) == gp;
      if (hitArea(i == 0 ? "##tabgp" : "##tabpr", a, b)) out.push_back({i == 0 ? UiAction::tabGp : UiAction::tabPractice});
      TextStyle s = kTab;
      if (active) {
        boxShadow(dl, a, b, 7, {0, 0}, 18, rgba(34, 230, 255, 0.22f));
        gradientRect(dl, a, b, 7, 135, {{0, rgba(34, 230, 255, 0.22f)}, {1, rgba(20, 100, 240, 0.28f)}});
        borderRect(dl, a, b, css::accentCyan, 7, 1.5f);
        s.color = css::white;
      } else {
        box(dl, a, b, rgba(255, 255, 255, 0.05f), rgba(255, 255, 255, 0.12f), 7, 1.5f);
      }
      centeredText(dl, a, b, s, i == 0 ? "GRAND PRIX" : "PRACTICE");
    }
    py += tabH + 10;

    if (gp) {
      text(dl, {l, py}, kSectionLabel, "SELECT LEAGUE (5 RACES)");
      py += labelH + 6;
      const float lw = (w - 16) / 3;
      for (int i = 0; i < 3; i++) {
        const ImVec2 a{l + i * (lw + 8), py}, b{a.x + lw, py + leagueH};
        char id[16];
        std::snprintf(id, sizeof id, "##league%d", i);
        if (hitArea(id, a, b)) out.push_back({UiAction::league, i});
        const bool active = i == v.league;
        box(dl, a, b, active ? rgba(255, 212, 59, 0.14f) : rgba(255, 255, 255, 0.04f),
            active ? css::accentGold : rgba(255, 255, 255, 0.12f), 8, 1.5f);
        dl->PushClipRect({a.x + 1.5f, a.y}, {b.x - 1.5f, b.y}, true);
        text(dl, {a.x + 11.5f, a.y + 11.5f}, kLeagueName, kLeagueNames[size_t(i)]);
        float ly = a.y + 11.5f + lineHeight(kLeagueName) + 4;
        for (const std::string& line : spanLines[size_t(i)]) {
          text(dl, {a.x + 11.5f, ly}, kLeagueSpan, line);
          ly += lineHeight(kLeagueSpan);
        }
        dl->PopClipRect();
      }
      py += leagueH + 10;
      for (int i = 0; i < 5; i++) {
        const TrackMetadata& t = rom.trackList[size_t(v.league * 5 + i)];
        const ImVec2 a{l, py}, b{r, py + gpItemH};
        fillRect(dl, a, b, rgba(255, 255, 255, 0.04f), 4);
        dl->AddRectFilled(a, {a.x + 3, b.y}, css::accentCyan, 4, ImDrawFlags_RoundCornersLeft);
        leftText(dl, a.x + 13, a, b, kGpItem, std::to_string(i + 1) + ". " + t.name);
        std::string venue = t.venueName;
        std::transform(venue.begin(), venue.end(), venue.begin(), [](unsigned char c) { return char(std::toupper(c)); });
        leftText(dl, b.x - 10 - textSize(kGpVenue, venue).x, a, b, kGpVenue, venue);
        py += gpItemH + 5;
      }
      py -= 5;
    } else {
      text(dl, {l, py}, kSectionLabel, "SELECT ANY OF 15 ROM TRACKS");
      py += labelH + 6;
      const float cw = (w - 10) / 3;
      for (const TrackMetadata& t : rom.trackList) {
        const int col = t.index % 3, row = t.index / 3;
        const ImVec2 a{l + col * (cw + 5), py + row * (chipH + 5)}, b{a.x + cw, a.y + chipH};
        char id[16];
        std::snprintf(id, sizeof id, "##track%d", t.index);
        bool hov = false;
        if (hitArea(id, a, b, &hov)) out.push_back({UiAction::track, t.index});
        const bool active = t.index == v.track;
        box(dl, a, b, active ? rgba(34, 230, 255, 0.22f) : rgba(255, 255, 255, 0.045f),
            active || hov ? css::accentCyan : rgba(255, 255, 255, 0.12f), 5, 1);
        TextStyle s = kTrackChip;
        if (active) s.color = css::white;
        dl->PushClipRect({a.x + 7, a.y}, {b.x - 7, b.y}, true);  // overflow: hidden
        leftText(dl, a.x + 7, a, b, s, t.name);
        dl->PopClipRect();
      }
      py += 5 * chipH + 4 * 5 + 8;

      // .track-thumb-bar
      const ImVec2 ta{l, py}, tb{r, py + thumbBarH};
      box(dl, ta, tb, rgba(5, 10, 22, 0.72f), rgba(34, 230, 255, 0.22f), 8, 1);
      const ImVec2 ca{ta.x + 9, ta.y + 9}, cb{ca.x + 162, ca.y + 94};
      box(dl, ca, cb, rgba(0, 0, 0, 0.45f), rgba(255, 255, 255, 0.08f), 6, 1);
      if (v.thumbnail) {
        dl->PushClipRect({ca.x + 1, ca.y + 1}, {cb.x - 1, cb.y - 1}, true);
        drawRects(dl, {ca.x + 1, ca.y + 1}, *v.thumbnail);
        dl->PopClipRect();
      }
      const TrackMetadata& t = rom.trackList[size_t(v.track)];
      const float infoH = lineHeight(kThumbTitle) + 3 + lineHeight(kThumbMeta) + 6 + lineHeight(kThumbBest);
      float iy = (ta.y + tb.y - infoH) * 0.5f;
      const float ix = cb.x + 12;
      text(dl, {ix, iy}, kThumbTitle, t.name);
      iy += lineHeight(kThumbTitle) + 3;
      text(dl, {ix, iy}, kThumbMeta, v.thumbMeta);
      iy += lineHeight(kThumbMeta) + 6;
      text(dl, {ix, iy}, kThumbBest, v.thumbBest);
      py += thumbBarH;
    }
    py += 10 + 12;
    text(dl, {l, py}, kSectionLabel, "DIFFICULTY");
    py += labelH + 10;
    const float dw = (w - 18) / 4;
    for (int i = 0; i < 4; i++) {
      const ImVec2 a{l + i * (dw + 6), py}, b{a.x + dw, py + diffH};
      char id[16];
      std::snprintf(id, sizeof id, "##diff%d", i);
      if (hitArea(id, a, b)) out.push_back({UiAction::difficulty, i});
      const bool active = i == int(v.difficulty);
      box(dl, a, b, active ? rgba(255, 62, 157, 0.2f) : rgba(255, 255, 255, 0.04f),
          active ? css::accentPink : rgba(255, 255, 255, 0.12f), 6, 1);
      TextStyle s = kDiff;
      if (active) s.color = css::white;
      centeredText(dl, a, b, s, kDiffLabels[size_t(i)]);
    }
  }

  // ---- right .panel.machine-panel ----
  {
    const ImVec2 pa = stacked ? ImVec2{x0, gridTop + leftH + colGap} : ImVec2{x0 + leftW + colGap, gridTop};
    const ImVec2 pb{x1, gridTop + gridH};
    box(dl, pa, pb, rgba(12, 20, 42, 0.65f), rgba(110, 170, 255, 0.22f), 10, 1);
    const float l = pa.x + 15, r = pb.x - 15, w = r - l;
    float py = pa.y + 15;
    text(dl, {l, py}, kSectionLabel, "SELECT MACHINE (EXACT ROM SPECS)");
    py += labelH + 10;
    const float mw = (w - 6) * 0.5f;
    for (int i = 0; i < 4; i++) {
      const ImVec2 a{l + (i % 2) * (mw + 6), py + (i / 2) * (machineBtnH + 6)}, b{a.x + mw, a.y + machineBtnH};
      char id[16];
      std::snprintf(id, sizeof id, "##machine%d", i);
      if (hitArea(id, a, b)) out.push_back({UiAction::machine, i});
      const bool active = i == v.machine;
      box(dl, a, b, active ? rgba(34, 230, 255, 0.18f) : rgba(255, 255, 255, 0.045f),
          active ? css::accentCyan : rgba(255, 255, 255, 0.12f), 7, 1.5f);
      TextStyle s = kMachineBtn;
      if (active) s.color = css::white;
      centeredText(dl, a, b, s, kMachineLabels[size_t(i)]);
    }
    py += 2 * machineBtnH + 6 + 10;

    // .showroom-wrap with the turntable canvas (300x175 CSS) and the pilot tag
    const ImVec2 sa{l, py}, sb{r, py + 175};
    radialRect(dl, sa, sb, 10, rgba(25, 60, 120, 0.42f), rgba(6, 10, 24, 0.85f));
    borderRect(dl, sa, sb, rgba(80, 180, 255, 0.24f), 10, 1);
    if (v.showroom) {
      const float cx = (sa.x + sb.x) * 0.5f;
      dl->PushClipRect({sa.x + 1, sa.y + 1}, {sb.x - 1, sb.y - 1}, true);
      dl->AddImage(ImTextureRef(ImTextureID(intptr_t(v.showroom))), {cx - 150, sa.y}, {cx + 150, sb.y});
      dl->PopClipRect();
    }
    {
      const MachinePhysics& m = rom.machines[size_t(v.machine)];
      const std::string num = "#" + m.number;
      const float nameW = std::max(textSize(kPilotMachine, m.name).x, textSize(kPilotSub, m.pilot).x);
      const float innerH = std::max(lineHeight(kPilotNum), lineHeight(kPilotMachine) + lineHeight(kPilotSub));
      const float tagW = 1 + 10 + textSize(kPilotNum, num).x + 8 + nameW + 10 + 1;
      const float tagH = 1 + 5 + innerH + 5 + 1;
      const ImVec2 ta{sa.x + 1 + 10, sb.y - 1 - 8 - tagH}, tb{ta.x + tagW, sb.y - 1 - 8};
      box(dl, ta, tb, rgba(5, 10, 24, 0.72f), rgba(255, 255, 255, 0.12f), 6, 1);
      const float cy = (ta.y + tb.y) * 0.5f;
      const float nx = text(dl, {ta.x + 11, cy - lineHeight(kPilotNum) * 0.5f}, kPilotNum, num) + 8;
      const float stackH = lineHeight(kPilotMachine) + lineHeight(kPilotSub);
      text(dl, {nx, cy - stackH * 0.5f}, kPilotMachine, m.name);
      text(dl, {nx, cy - stackH * 0.5f + lineHeight(kPilotMachine)}, kPilotSub, m.pilot);
    }
    py += 175 + 10;

    // .stats-grid (refreshMenuUI statDefs)
    const MachinePhysics& m = rom.machines[size_t(v.machine)];
    const int32_t kmh = speedToKmh(m.topSpeed);
    struct Stat {
      const char* label;
      double pct;
      std::string val;
      uint32_t col;
    };
    const std::array<Stat, 5> stats{{
        {"TOP SPEED", (double(kmh) - 410) / 80 * 100, std::to_string(kmh) + " KM/H", 0x22e6ff},
        {"ACCEL", double(m.accelCurve[0]) / 0x64 * 100, m.grades.boost, 0xffd43b},
        {"GRIP", double(m.gripNormal) / 0x26 * 100, m.grades.grip, 0x2cf58a},
        {"BODY ARMOR", (10.0 - m.damageRailScrape) / 8 * 100, m.grades.body, 0xff55aa},
        {"PIT CHARGE", double(m.pitRechargeRate) / 8 * 100, std::to_string(m.pitRechargeRate) + "\u00d7", 0xaa77ff},
    }};
    for (const Stat& s : stats) {
      const ImVec2 a{l, py}, b{r, py + statRowH};
      leftText(dl, l, a, b, kStat, s.label);
      const float barL = l + 98 + 8, barR = r - 56 - 8;
      const float cy = py + statRowH * 0.5f;
      fillRect(dl, {barL, cy - 4}, {barR, cy + 4}, rgba(255, 255, 255, 0.1f), 4);
      const float pct = float(std::max(18.0, std::min(100.0, s.pct)));
      fillRect(dl, {barL, cy - 4}, {barL + (barR - barL) * pct / 100, cy + 4}, hex(s.col), 4);
      TextStyle vs = kStat;
      vs.color = hex(s.col);
      leftText(dl, r - textSize(vs, s.val).x, a, b, vs, s.val);
      py += statRowH + 6;
    }
    // .start-btn: margin-top auto (bottom of the panel)
    const ImVec2 ba{l, pb.y - 15 - kStartBtnHeight}, bb{r, pb.y - 15};
    if (startButton("##start", ba, bb, "START RACE")) out.push_back({UiAction::startRace});
  }
  y = gridTop + gridH + 14;

  // ---- footer.controls-legend ----
  dl->AddRectFilled({x0, y}, {x1, y + 1}, rgba(255, 255, 255, 0.09f));
  y += 1 + 8;
  for (const LegendRow& row : rows) {
    float x = (x0 + x1 - row.width) * 0.5f;
    for (int i = row.begin; i < row.end; i++) {
      x = text(dl, {x, y}, kLegendKey, kLegendItems[size_t(i)].first) + 4;
      x = text(dl, {x, y}, kLegend, std::string(" ") + kLegendItems[size_t(i)].second) + 18;
    }
    y += legendLineH + 10;
  }
  // The scrollable extent: the shell plus the overlay's 16 px padding.
  ImGui::SetCursorScreenPos({0, s0.y + shellH});
  ImGui::Dummy({1, 16});
}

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
