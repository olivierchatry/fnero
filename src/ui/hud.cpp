#include "ui/hud.h"

#include <algorithm>
#include <cmath>
#include <string_view>

namespace fnero::ui {

namespace {

// .hud-box
void hudBox(ImDrawList* dl, ImVec2 a, ImVec2 b) {
  boxShadow(dl, a, b, 10, {0, 6}, 24, rgba(0, 0, 0, 0.45f));
  box(dl, a, b, rgba(6, 12, 28, 0.72f), rgba(80, 195, 255, 0.34f), 10, 1.5f);
}

const TextStyle kHudLbl{Family::mono, 10.5f, 700, css::textDim, 0.08f};

// Top of a line box of `style` whose baseline sits at `baseline`.
float topFor(const TextStyle& s, float baseline) { return baseline - ascent(s); }
// Top of a line box of `style` centred on `centerY`.
float centered(const TextStyle& s, float centerY) { return centerY - lineHeight(s) * 0.5f; }

// Splits "MACHINE: <b>X</b>" into (text, bold) runs.
std::vector<std::pair<std::string, bool>> boldRuns(std::string_view s) {
  std::vector<std::pair<std::string, bool>> runs;
  bool bold = false;
  while (!s.empty()) {
    const size_t tag = s.find(bold ? "</b>" : "<b>");
    runs.emplace_back(std::string(s.substr(0, tag)), bold);
    if (tag == std::string_view::npos) break;
    s.remove_prefix(tag + (bold ? 4 : 3));
    bold = !bold;
  }
  return runs;
}

}  // namespace

void drawHud(ImDrawList* dl, ImVec2 viewport, const HudView& v, const TrackMinimap& minimap,
             const RaceSession& session, double timeSec) {
  const float W = viewport.x, H = viewport.y;
  const float padX = 18, padY = 14;  // .hud padding
  const float colL = 270, colR = 220, gap = 14;
  const float centerW = std::max(0.0f, W - 2 * padX - colL - colR - 2 * gap);

  // --- Top-Left: Position, Lap, S-Jet Boosts -------------------------------------------------------
  {
    const ImVec2 a{padX, padY};
    const float h = 1.5f + 10 + 32 + 6 + 19.8f + 6 + 22 + 10 + 1.5f;
    const ImVec2 b{a.x + colL, a.y + h};
    hudBox(dl, a, b);
    const float left = a.x + 15.5f, right = b.x - 15.5f;
    float top = a.y + 11.5f;

    // .pos-row (align-items: baseline): rank-big has line-height 1, so its baseline is 0.75em down.
    const float baseline = top + 24;
    const TextStyle rankBig{Family::display, 32, 900, css::accentGold, 0, true};
    float x = text(dl, {left, topFor(rankBig, baseline)}, rankBig, std::to_string(v.rank));
    const TextStyle sup{Family::display, 13, 900, css::accentGold, 0, true};
    x = text(dl, {x + 2, topFor(sup, baseline - (32.0f / 3 + 1))}, sup, v.rankSuffix);  // vertical-align: super
    const TextStyle rankSub{Family::mono, 13, 400, css::textDim};
    text(dl, {x + 6, topFor(rankSub, baseline)}, rankSub, v.rankTotal);
    if (v.safeVisible) {
      const float op = v.safeDanger ? pulseOpacity(timeSec, 0.55) : 1.0f;
      TextStyle badge{Family::mono, 10.5f, 800, v.safeDanger ? hex(0xff7a8f) : css::accentGreen};
      badge.color = withAlpha(badge.color, op);
      const ImVec2 ts = textSize(badge, v.safeText);
      const ImVec2 ba{right - ts.x - 14 - 2, baseline - (1 + 3 + ascent(badge))};
      const ImVec2 bb{right, ba.y + ts.y + 6 + 2};
      box(dl, ba, bb, withAlpha(v.safeDanger ? rgba(255, 56, 85, 0.22f) : rgba(44, 245, 138, 0.16f), op),
          withAlpha(v.safeDanger ? css::accentRed : css::accentGreen, op), 4, 1);
      text(dl, {ba.x + 8, ba.y + 4}, badge, v.safeText);
    }
    top += 32 + 6;

    // .lap-row
    {
      const float cy = top + 19.8f * 0.5f;
      float lx = text(dl, {left, centered(kHudLbl, cy)}, kHudLbl, "LAP");
      const TextStyle val{Family::mono, 15, 800, css::white};
      text(dl, {lx + 8, centered(val, cy)}, val, v.lap);
      const TextStyle tag{Family::mono, 10, 400, css::accentCyan, 0.05f};
      text(dl, {right - textSize(tag, v.trackLabel).x, centered(tag, cy)}, tag, v.trackLabel);
    }
    top += 19.8f + 6;

    // .sjet-row
    {
      const float cy = top + 11;
      float px = text(dl, {left, centered(kHudLbl, cy)}, kHudLbl, "S-JET") + 8;
      for (int i = 0; i < 3; i++) {
        const ImVec2 pa{px, top}, pb{px + 24, top + 22};
        TextStyle s{Family::display, 12, 900, rgba(255, 255, 255, 0.25f), 0, true};
        if (v.pipActive[size_t(i)]) {
          boxShadow(dl, pa, pb, 4, {0, 0}, 18, hex(0xffee44));
          gradientRect(dl, pa, pb, 4, 135, {{0, hex(0xffffff)}, {1, hex(0xffe033)}});
          borderRect(dl, pa, pb, hex(0xffffff), 4, 1);
          s.color = hex(0x111111);
        } else if (v.pipCharged[size_t(i)]) {
          boxShadow(dl, pa, pb, 4, {0, 0}, 12, rgba(0, 229, 255, 0.65f));
          gradientRect(dl, pa, pb, 4, 135, {{0, hex(0x00e5ff)}, {1, hex(0x0077ff)}});
          borderRect(dl, pa, pb, hex(0x99f6ff), 4, 1);
          s.color = css::white;
        } else {
          box(dl, pa, pb, rgba(255, 255, 255, 0.08f), rgba(255, 255, 255, 0.18f), 4, 1);
        }
        const ImVec2 ts = textSize(s, "S");
        text(dl, {px + (24 - ts.x) * 0.5f, top + (22 - ts.y) * 0.5f}, s, "S");
        px += 24 + 6;
      }
    }
  }

  // --- Top-Center: Power / Energy Meter --------------------------------------------------------------
  if (centerW > 0) {
    const float w = std::min(380.0f, centerW);
    const ImVec2 a{padX + colL + gap + (centerW - w) * 0.5f, padY};
    const TextStyle warn{Family::mono, 11, 900, hex(0xff4766)};
    const TextStyle lives{Family::mono, 10.5f, 400, css::accentGold};
    const float headerH = v.powerWarn ? lineHeight(warn) : lineHeight(kHudLbl);
    const float h = 1.5f + 10 + headerH + 5 + 15 + 6 + 13.2f + 10 + 1.5f;
    const ImVec2 b{a.x + w, a.y + h};
    hudBox(dl, a, b);
    const float left = a.x + 15.5f, right = b.x - 15.5f;
    float top = a.y + 11.5f;

    // .power-header: justify-content space-between over the visible items.
    const float cy = top + headerH * 0.5f;
    const float wPower = textSize(kHudLbl, "POWER").x;
    text(dl, {left, centered(kHudLbl, cy)}, kHudLbl, "POWER");
    const float wLives = v.livesVisible ? textSize(lives, v.lives).x : 0;
    if (v.livesVisible) text(dl, {right - wLives, centered(lives, cy)}, lives, v.lives);
    if (v.powerWarn) {
      TextStyle s = warn;
      s.color = withAlpha(s.color, pulseOpacity(timeSec, 0.35));
      const float wWarn = textSize(s, "POWER DOWN!").x;
      const float wx = v.livesVisible ? left + wPower + (right - left - wPower - wWarn - wLives) * 0.5f : right - wWarn;
      text(dl, {wx, centered(s, cy)}, s, "POWER DOWN!");
    }
    top += headerH + 5;

    // .power-bar-track / .power-bar-fill
    const ImVec2 ta{left, top}, tb{right, top + 15};
    box(dl, ta, tb, rgba(255, 255, 255, 0.1f), rgba(255, 255, 255, 0.28f), 5, 1.5f);
    const float cw = (tb.x - ta.x) - 7;
    const float fw = cw * float(std::clamp(v.energyPct, 0.0, 100.0) / 100.0);
    if (fw > 0.5f) {
      const ImVec2 fa{ta.x + 3.5f, ta.y + 3.5f};
      gradientRect(dl, fa, {fa.x + fw, fa.y + 8}, 3, 90,
                   {{0, hex(0xff3855)}, {0.4f, hex(0xffd43b)}, {1, hex(0x2cf58a)}});
    }
    top += 15 + 6;

    // .surface-pill
    const TextStyle pill{Family::mono, 10, 400, css::accentCyan, 0.12f};
    const float sw = textSize(pill, v.surface).x;
    text(dl, {(left + right - sw) * 0.5f, top}, pill, v.surface);
  }

  // --- Top-Right: Speedometer, Timers, Minimap -----------------------------------------------------------
  {
    const float x0 = W - padX - colR;
    const float h = 1.5f + 10 + 36 + 6 + 15.84f * 2 + 2 + 10 + 1.5f;
    hudBox(dl, {x0, padY}, {x0 + colR, padY + h});
    const float right = x0 + colR - 15.5f;
    float top = padY + 11.5f;

    // .speed-readout (justify-content flex-end, align-items baseline). #hud-speed has line-height 1.
    const float baseline = top + 36 * 0.86f;  // 36px line box of a 1.32em-tall face: ascent 1.02em - 0.16em
    const TextStyle unit{Family::mono, 11, 400, css::accentCyan};
    const float wUnit = textSize(unit, "KM/H").x;
    text(dl, {right - wUnit, topFor(unit, baseline)}, unit, "KM/H");
    const TextStyle speed{Family::mono, 36, 900, v.speedBoosting ? hex(0xffe84a) : css::white, 0, true};
    const float wSpeed = textSize(speed, v.speed).x;
    if (v.speedBoosting) glowText(dl, {right - wUnit - 6 - wSpeed, topFor(speed, baseline)}, speed, v.speed, rgba(255, 224, 51, 0.85f), 22);
    else glowText(dl, {right - wUnit - 6 - wSpeed, topFor(speed, baseline)}, speed, v.speed, rgba(34, 230, 255, 0.45f), 18);
    top += 36 + 6;

    // .timer-grid: right-aligned "LABEL value" lines of a 12px mono block.
    const TextStyle val{Family::mono, 12, 400, css::textMain};
    const float space = textSize(val, " ").x;
    auto line = [&](std::string_view label, const std::string& value) {
      const float bl = top + ascent(val);
      const float wv = textSize(val, value).x;
      text(dl, {right - wv, topFor(val, bl)}, val, value);
      text(dl, {right - wv - space - textSize(kHudLbl, label).x, topFor(kHudLbl, bl)}, kHudLbl, label);
      top += lineHeight(val) + 2;
    };
    line("TIME", v.time);
    line("BEST", v.best);

    // .minimap-box
    const float my = padY + h + 10;
    hudBox(dl, {x0, my}, {x0 + colR, my + 125});
    minimap.render(dl, {x0 + (colR - 164) * 0.5f, my + 7.5f}, session);
  }

  // --- Center announcements ---------------------------------------------------------------------------
  if (v.bannerVisible && !v.banner.empty()) {
    const TextStyle s{Family::display, 64, 900, css::white, 0.1f, true};
    const ImVec2 ts = textSize(s, v.banner);
    const ImVec2 p{W * 0.5f - ts.x * 0.5f, H * 0.4f - ts.y * 0.5f};
    // text-shadow: 0 6px 0 rgba(0,20,60,0.9), 0 0 36px rgba(34,230,255,0.95)
    TextStyle under = s;
    under.color = rgba(0, 20, 60, 0.9f);
    glowText(dl, p, under, v.banner, rgba(34, 230, 255, 0.95f), 36, {0, 0});
    text(dl, {p.x, p.y + 6}, under, v.banner);
    text(dl, p, s, v.banner);
  }
  if (v.reverse) {
    TextStyle s{Family::display, 28, 900, css::accentRed};
    const float op = pulseOpacity(timeSec, 0.3);
    s.color = withAlpha(s.color, op);
    const std::string label = "\u25c4 REVERSE! \u25ba";
    const float w = textSize(s, label).x;
    glowText(dl, {W * 0.5f - w * 0.5f, H * 0.26f}, s, label, withAlpha(rgba(255, 56, 85, 0.9f), op), 18);
  }

  // --- Bottom Utility Strip -------------------------------------------------------------------------------
  {
    const TextStyle pill{Family::mono, 10.5f, 400, css::textDim};
    const float h = 4 + lineHeight(pill) + 4 + 2;
    float x = padX;
    const float y = H - padY - h;
    for (const std::string& label : {v.camPill, v.hzPill, v.mutePill, std::string("MENU [ESC] \u2022 RETRY [R]")}) {
      const float w = textSize(pill, label).x + 18 + 2;
      box(dl, {x, y}, {x + w, y + h}, rgba(6, 12, 28, 0.65f), rgba(255, 255, 255, 0.14f), 5, 1);
      text(dl, {x + 10, y + 5}, pill, label);
      x += w + 8;
    }
  }
}

void drawPauseOverlay(ImVec2 viewport, const std::string& subtitle, std::vector<UiAction>& out) {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  overlayBackdrop(dl, viewport);
  const float w = std::min(380.0f, viewport.x * 0.92f);
  const float h = 26 + 19.92f + 24 + 19.92f + 21.12f + 18 + kStartBtnHeight + 3 * (10 + kSecBtnHeight) + 26;
  const ImVec2 a{(viewport.x - w) * 0.5f, (viewport.y - h) * 0.5f}, b{a.x + w, a.y + h};
  cardFrame(dl, a, b);
  float y = a.y + 26 + 19.92f;
  const TextStyle h2{Family::display, 24, 700, css::textMain};
  text(dl, {(a.x + b.x - textSize(h2, "PAUSED").x) * 0.5f, y}, h2, "PAUSED");
  y += 24 + 19.92f;
  const TextStyle sub{Family::mono, 16, 400, css::accentCyan};
  text(dl, {(a.x + b.x - textSize(sub, subtitle).x) * 0.5f, y}, sub, subtitle);
  y += lineHeight(sub) + 18;
  const float l = a.x + 28, r = b.x - 28;
  if (startButton("##resume", {l, y}, {r, y + kStartBtnHeight}, "RESUME")) out.push_back({UiAction::resume});
  y += kStartBtnHeight + 10;
  if (secButton("##pretry", {l, y}, {r, y + kSecBtnHeight}, "RESTART TRACK")) out.push_back({UiAction::pauseRetry});
  y += kSecBtnHeight + 10;
  if (secButton("##pcam", {l, y}, {r, y + kSecBtnHeight}, "CYCLE CAMERA")) out.push_back({UiAction::pauseCam});
  y += kSecBtnHeight + 10;
  if (secButton("##pmenu", {l, y}, {r, y + kSecBtnHeight}, "MAIN MENU", true)) out.push_back({UiAction::pauseMenu});
}

void drawResultOverlay(ImVec2 viewport, const RaceResultView& r, std::vector<UiAction>& out) {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  overlayBackdrop(dl, viewport);
  const TextStyle kicker{Family::mono, 12, 400, css::accentCyan, 0.18f};
  const TextStyle title{Family::display, 34, 700, hex(r.titleColor), 0, true};
  const TextStyle sum{Family::mono, 13, 400, css::textMain};
  TextStyle sumBold = sum;
  sumBold.weight = 700;
  const float sumLine = 13 * 1.7f;
  const float splitH = 6 + 14.52f * 2 + 6 + 2;
  const float w = std::min(520.0f, viewport.x * 0.94f);
  const float h = 26 + lineHeight(kicker) + 6 + 34 + 12 + (24 + sumLine * float(r.summaryLines.size())) + 10 + splitH +
                  18 + kStartBtnHeight + 26;
  const ImVec2 a{(viewport.x - w) * 0.5f, (viewport.y - h) * 0.5f}, b{a.x + w, a.y + h};
  cardFrame(dl, a, b);
  const float l = a.x + 28, rr = b.x - 28, cx = (a.x + b.x) * 0.5f;
  float y = a.y + 26;
  text(dl, {cx - textSize(kicker, r.kicker).x * 0.5f, y}, kicker, r.kicker);
  y += lineHeight(kicker) + 6;
  text(dl, {cx - textSize(title, r.title).x * 0.5f, y}, title, r.title);
  y += 34 + 12;

  // .result-summary (innerHTML lines with <b>)
  const float sh = 24 + sumLine * float(r.summaryLines.size());
  fillRect(dl, {l, y}, {rr, y + sh}, rgba(255, 255, 255, 0.05f), 8);
  float ly = y + 12;
  for (const std::string& lineText : r.summaryLines) {
    const auto runs = boldRuns(lineText);
    float lw = 0;
    for (const auto& [s, bold] : runs) lw += textSize(bold ? sumBold : sum, s).x;
    float x = cx - lw * 0.5f;
    for (const auto& [s, bold] : runs) x = text(dl, {x, ly + (sumLine - lineHeight(sum)) * 0.5f}, bold ? sumBold : sum, s);
    ly += sumLine;
  }
  y += sh + 10;

  // .result-splits
  const float cellW = (rr - l - 4 * 6) / 5;
  const TextStyle lapLbl{Family::mono, 11, 400, css::textDim};
  const TextStyle lapVal{Family::mono, 11, 400, css::textMain};
  for (int i = 0; i < 5; i++) {
    const float x0 = l + i * (cellW + 6);
    box(dl, {x0, y}, {x0 + cellW, y + splitH}, rgba(0, 0, 0, 0.35f), rgba(255, 255, 255, 0.12f), 5, 1);
    const std::string lap = "LAP " + std::to_string(i + 1);
    const std::string t = formatTime(r.splits[size_t(i)]);
    text(dl, {x0 + (cellW - textSize(lapLbl, lap).x) * 0.5f, y + 7}, lapLbl, lap);
    text(dl, {x0 + (cellW - textSize(lapVal, t).x) * 0.5f, y + 7 + 14.52f}, lapVal, t);
  }
  y += splitH + 18;

  // .modal-actions.horizontal: centred row, gap 10, buttons stretched to the tallest.
  std::vector<std::pair<std::string, int>> buttons;
  if (r.primaryVisible) buttons.push_back({r.primaryLabel, 0});
  buttons.push_back({"RETRY", 1});
  buttons.push_back({"MAIN MENU", 2});
  float total = -10;
  for (const auto& [label, kind] : buttons) total += (kind == 0 ? startButtonWidth(label) : secButtonWidth(label)) + 10;
  float x = cx - total * 0.5f;
  for (const auto& [label, kind] : buttons) {
    const float bw = kind == 0 ? startButtonWidth(label) : secButtonWidth(label);
    const ImVec2 ba{x, y}, bb{x + bw, y + kStartBtnHeight};
    if (kind == 0 && startButton("##rprimary", ba, bb, label)) out.push_back({UiAction::resultPrimary});
    if (kind == 1 && secButton("##rretry", ba, bb, label)) out.push_back({UiAction::resultRetry});
    if (kind == 2 && secButton("##rmenu", ba, bb, label)) out.push_back({UiAction::resultMenu});
    x += bw + 10;
  }
}

}  // namespace fnero::ui
