#include "ui/snes_hud.h"

#include <algorithm>
#include <array>
#include <cmath>

#include "ui/snes_menu.h"

namespace fnero::ui {

namespace {

constexpr size_t kHudSheet = 0x64000;      // BG3 2bpp: digits, km/h, POWER bar, labels
constexpr size_t kHudPalettes = 0x75de0;   // BG3 palettes of 4 colours
constexpr size_t kObjPalettes = 0x7cd00;   // race sprite palettes
constexpr size_t kBigDigitTop = 0x78aa0;   // 8x16 time / rank digits, 2bpp
constexpr size_t kBigDigitBottom = 0x78ba0;
constexpr size_t kMinuteMark = 0x78d20, kSecondMark = 0x642ac;
constexpr size_t kSJet = 0x78842;          // 3bpp + mask
constexpr size_t kCursor = 0x78904;        // the ▶ cursor, 3bpp + mask
constexpr size_t kSpareIcon = 0x46aa0;     // 16x16 per machine bank
constexpr size_t kBestLabel = 0x64270, kGhostLabel = 0x6b400;  // Satellaview practice, 2bpp
constexpr int kSafeCutoffs[] = {3, 5, 7, 10, 15};

// The READY and GO!! signs: 3bpp tiles whose fourth plane is the outline mask, row by row.
// 0 = empty, raw4 marks the two plain 4bpp tiles at the top of the exclamation marks.
constexpr size_t raw4 = size_t(1) << 31;
constexpr std::array<std::array<size_t, 10>, 2> kReady{{
    {0x7ae28, 0x7ae40, 0x7ae58, 0x7ae70, 0x7ae88, 0x7aea0, 0x7b09e, 0x7b0b6, 0x7b0ce, 0x7b0e6},
    {0x7af4c, 0x7af64, 0x7af7c, 0x7af94, 0x7afac, 0x7afc4, 0x7b1c0, 0x7b1d8, 0x7b1f0, 0x7b208},
}};
constexpr std::array<std::array<size_t, 8>, 4> kGo{{
    {0x7ad96, 0x7adae, 0x7adc6, 0, 0, 0, raw4 | 0x7b223, raw4 | 0x7b223},
    {0x7aeba, 0x7aed2, 0x7aeea, 0x7af02, 0x7af1a, 0x7af32, raw4 | 0x7b265, raw4 | 0x7b265},
    {0x7afde, 0x7aff6, 0x7b00e, 0x7b026, 0x7b03e, 0x7b056, 0x7b06e, 0x7b06e},
    {0x7b100, 0x7b118, 0x7b130, 0x7b148, 0x7b160, 0x7b178, 0x7b190, 0x7b190},
}};
// How far left GO, then !!, have flown at each frame after the green light (sprite table captures).
// Past the end they keep their last speed, 16 pixels a frame.
constexpr int kGoShift[] = {0, 0, 0, 0, 0, 0, 0, 1, 2, 5, 9, 14, 20, 27, 35, 44, 54, 65, 77, 90, 104, 120, 136};
constexpr int kBangShift[] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0,  0,  0,  1,  1,
                              2, 2, 3, 4, 5, 6, 8, 12, 18, 26, 36, 48, 62, 78};

int signShift(std::span<const int> shifts, int frame) {
  const int last = int(shifts.size()) - 1;
  return shifts[size_t(std::min(frame, last))] + std::max(0, frame - last) * 16;
}

SnesPalette hudPalette(std::span<const uint8_t> rom, int p) {
  SnesPalette pal = romPalette(rom, kHudPalettes + size_t(p) * 8);
  for (size_t i = 4; i < pal.size(); i++) pal[i] = 0;
  return pal;
}

// 3bpp tile with an outline plane: every opaque pixel gets bit 3 (colours 8-15).
Tile maskedTile(std::span<const uint8_t> rom, size_t entry) {
  if (entry & raw4) return decodeTile(rom, entry & ~raw4, TileFormat::bpp4);
  Tile t = decodeTile(rom, entry, TileFormat::bpp3);
  for (uint8_t& p : t)
    if (p) p |= 8;
  return t;
}

// BG tiles show one line higher than sprites: the console never displays scanline 0.
void hudTile(SnesCanvas& c, std::span<const uint8_t> rom, int x, int y, int tile, const SnesPalette& p, bool v = false) {
  c.romTile(x, y - 1, rom, kHudSheet + size_t(tile) * 16, TileFormat::bpp2, p, false, v);
}

void bigDigit(SnesCanvas& c, std::span<const uint8_t> rom, int x, int y, int d, const SnesPalette& p) {
  c.romTile(x, y, rom, kBigDigitTop + size_t(d) * 16, TileFormat::bpp2, p);
  c.romTile(x, y + 8, rom, kBigDigitBottom + size_t(d) * 16, TileFormat::bpp2, p);
}

// The course in a 32x64 box: its checkpoint line in white on a black rim, turned a quarter like the
// cartridge's (world east points up), and the dots of the ghost and the player.
void minimap(SnesCanvas& c, int x, int y, const DecodedTrack& tr, std::span<const RacerState> racers) {
  constexpr int W = 32, H = 64;
  if (tr.checkpoints.empty()) return;
  std::array<uint8_t, W * H> mask{};  // 0 empty, 1 line, 2 rim
  double minX = 1e9, minY = 1e9, maxX = -1e9, maxY = -1e9;
  for (const auto* cps : {&tr.checkpoints, &tr.altCheckpoints})
    for (const Checkpoint& p : *cps)
      minX = std::min(minX, double(p.x)), maxX = std::max(maxX, double(p.x)), minY = std::min(minY, double(p.y)), maxY = std::max(maxY, double(p.y));
  const double sc = std::min((W - 5) / std::max(1.0, maxY - minY), (H - 5) / std::max(1.0, maxX - minX));
  const double ox = (W - 1 - (maxY - minY) * sc) / 2, oy = (H - 1 - (maxX - minX) * sc) / 2;
  const auto to = [&](double wx, double wy) { return std::pair<int, int>{int(ox + (wy - minY) * sc), int(oy + (maxX - wx) * sc)}; };
  const auto set = [&](int px, int py, uint8_t m) {
    if (px >= 0 && py >= 0 && px < W && py < H && mask[size_t(py * W + px)] < m) mask[size_t(py * W + px)] = m;
  };
  for (const auto* cps : {&tr.checkpoints, &tr.altCheckpoints})
    for (size_t i = 0; i < cps->size(); i++) {
      const Checkpoint &p = (*cps)[i], &q = (*cps)[(i + 1) % cps->size()];
      if (cps == &tr.altCheckpoints && i + 1 == cps->size()) break;  // a branch, not a loop
      const auto [ax, ay] = to(p.x, p.y);
      const auto [bx, by] = to(q.x, q.y);
      const int n = std::max({std::abs(bx - ax), std::abs(by - ay), 1});
      for (int k = 0; k <= n; k++) set(ax + (bx - ax) * k / n, ay + (by - ay) * k / n, 1);
    }
  for (int py = 0; py < H; py++)
    for (int px = 0; px < W; px++)
      if (mask[size_t(py * W + px)] == 1)
        for (int dy = -1; dy <= 1; dy++)
          for (int dx = -1; dx <= 1; dx++)
            if (px + dx >= 0 && py + dy >= 0 && px + dx < W && py + dy < H && !mask[size_t((py + dy) * W + px + dx)])
              mask[size_t((py + dy) * W + px + dx)] = 2;
  for (int py = 0; py < H; py++)
    for (int px = 0; px < W; px++)
      if (const uint8_t m = mask[size_t(py * W + px)]) c.pixel(x + px, y + py, m == 1 ? 0xffffffffu : 0xff000000u);
  for (const bool player : {false, true})
    for (const RacerState& r : racers) {
      if (player ? !r.isPlayer : !r.isGhost) continue;
      const auto [px, py] = to(r.x, r.y);
      c.fill(x + px - 1, y + py - 2, 2, 4, 0xff000000u);
      c.fill(x + px - 2, y + py - 1, 4, 2, 0xff000000u);
      c.fill(x + px - 1, y + py - 1, 2, 2, snesColor(player ? 0x7e8c : 0x5ad6));
    }
}

std::array<SnesPalette, 4> hudPalettes(std::span<const uint8_t> rom) {
  std::array<SnesPalette, 4> hp;
  for (int i = 0; i < 4; i++) hp[size_t(i)] = hudPalette(rom, i);
  return hp;
}
std::array<SnesPalette, 8> objPalettes(std::span<const uint8_t> rom) {
  std::array<SnesPalette, 8> op;
  for (int i = 0; i < 8; i++) op[size_t(i)] = romPalette(rom, kObjPalettes + size_t(i) * 32);
  return op;
}

void drawScore(SnesCanvas& c, std::span<const uint8_t> rom, int score, const SnesPalette& p) {
  score = std::clamp(score, 0, 99999);
  for (int i = 0; i < 5; i++) hudTile(c, rom, (2 + i) * 8, 24, (score / int(std::pow(10, 4 - i))) % 10, p);
}

// Score, RANK, SAFE
void drawStanding(SnesCanvas& c, std::span<const uint8_t> rom, const SnesHudView& v, const std::array<SnesPalette, 4>& hp,
                  const std::array<SnesPalette, 8>& op) {
  drawScore(c, rom, v.score, hp[2]);
  for (int i = 0; i < 3; i++) hudTile(c, rom, (2 + i) * 8, 40, 0x2c + i, hp[1]);
  const int rank = std::clamp(v.rank, 1, 99);
  if (rank >= 10) bigDigit(c, rom, 20, 48, rank / 10, op[0]);
  bigDigit(c, rom, 28, 48, rank % 10, op[0]);
  if (const int* k = std::find(std::begin(kSafeCutoffs), std::end(kSafeCutoffs), v.safeCutoff); k != std::end(kSafeCutoffs)) {
    hudTile(c, rom, 48, 32, 0x2f, hp[3]);
    hudTile(c, rom, 56, 32, 0x30, hp[3]);
    hudTile(c, rom, 48, 40, 0x31, hp[3]);
    hudTile(c, rom, 56, 40, 0x32 + int(k - std::begin(kSafeCutoffs)), hp[3]);
  }
}

void drawSpares(SnesCanvas& c, std::span<const uint8_t> rom, int spares, int machine) {
  const int rx = c.width() - 256, by = c.height() - 224;
  const size_t icon = kSpareIcon + size_t(machine) * 0x8000;
  const SnesPalette mp = romPalette(rom, kObjPalettes + size_t(4 + std::clamp(machine, 0, 3)) * 32);
  c.romTile(rx + 208, by + 190, rom, icon, TileFormat::bpp4, mp);
  c.romTile(rx + 216, by + 190, rom, icon + 32, TileFormat::bpp4, mp);
  c.romTile(rx + 208, by + 198, rom, icon + 64, TileFormat::bpp4, mp);
  c.romTile(rx + 216, by + 198, rom, icon + 96, TileFormat::bpp4, mp);
  hudTile(c, rom, rx + 232, by + 198, std::clamp(spares, 0, 9), romPalette(rom, kObjPalettes + 2 * 32));
}

// The race sprite font: three rows of 8x16 glyphs, top halves then bottom halves.
constexpr size_t kFontTop[3] = {0x7891e, 0x78aa0, 0x78ca0}, kFontBottom[3] = {0x789e0, 0x78ba0, 0x78d62};
constexpr std::string_view kFontRows[3] = {"ABCDEFGH  KL", "0123456789MNOPIR", "STUVWY  '?(."};

void lapTime(SnesCanvas& c, std::span<const uint8_t> rom, int x, int y, double sec, const SnesPalette& p) {
  sec = std::max(0.0, sec);
  const int cs = int(std::lround(sec * 100)), m = std::min(9, cs / 6000), s = cs / 100 % 60, f = cs % 100;
  raceText(c, rom, x, y, std::to_string(m) + "'" + char('0' + s / 10) + char('0' + s % 10) + '"' + char('0' + f / 10) +
                             char('0' + f % 10), p);
}

// Glyphs the cartridge never needed, drawn in its stroke style (2 light edge, 3 body, 1 shadow):
// rows 2..13 of the 8x16 cell.
struct ExtraGlyph {
  char ch;
  std::array<const char*, 12> rows;
};
constexpr ExtraGlyph kExtraGlyphs[] = {
    {'J', {"....2331", "....2331", "....2331", "....2331", "....2331", "....2331", "....2331", "23312331", "23312331",
           "23312331", "12333311", ".111111."}},
    {'Q', {".233331.", "23312331", "23312331", "23312331", "23312331", "23312331", "23312331", "23312331", "23312331",
           "23332331", "12333331", ".1111111"}},
    {'X', {"23312331", "23312331", "12312311", ".123311.", "..2331..", "..2331..", ".233331.", "23312331", "23312331",
           "23312331", "23312331", "11111111"}},
    {'Z', {"23333331", "11112331", "...23311", "...2331.", "..23311.", "..2331..", ".23311..", ".2331...", "23311...",
           "2331....", "23333331", "11111111"}},
    {'-', {"........", "........", "........", "........", ".233331.", ".111111.", "........", "........", "........",
           "........", "........", "........"}},
    {'!', {"..2331..", "..2331..", "..2331..", "..2331..", "..2331..", "..2331..", "..2331..", "..1111..", "........",
           "..2331..", "..2331..", "..1111.."}},
};

bool extraGlyph(SnesCanvas& c, int x, int y, char ch, const SnesPalette& p) {
  for (const ExtraGlyph& g : kExtraGlyphs) {
    if (g.ch != ch) continue;
    for (int half = 0; half < 2; half++) {
      Tile t{};
      for (int r = 0; r < 8; r++) {
        const int row = half * 8 + r - 2;
        if (row < 0 || row >= 12) continue;
        for (int col = 0; col < 8; col++) {
          const char k = g.rows[size_t(row)][col];
          t[size_t(r * 8 + col)] = uint8_t(k == '.' ? 0 : k - '0');
        }
      }
      c.tile(x, y + half * 8, t, p);
    }
    return true;
  }
  return false;
}

}  // namespace

void raceText(SnesCanvas& c, std::span<const uint8_t> rom, int x, int y, std::string_view s, const SnesPalette& p) {
  for (const char ch : s) {
    if (ch == ')') {  // the mirror of '(' sits in the bottom-half slot, drawn twice like '('
      c.romTile(x, y, rom, kFontBottom[2] + 10 * 16, TileFormat::bpp2, p);
      c.romTile(x, y + 8, rom, kFontBottom[2] + 10 * 16, TileFormat::bpp2, p, false, true);
    } else if (ch == '"') {
      c.romTile(x, y, rom, kFontBottom[2] + 8 * 16, TileFormat::bpp2, p);
    } else if (ch == '^') {  // the small cutoff triangle
      c.romTile(x, y + 8, rom, kFontBottom[2] + 11 * 16, TileFormat::bpp2, p);
    } else if (ch != ' ' && !extraGlyph(c, x, y, ch, p)) {
      for (size_t r = 0; r < 3; r++)
        if (const size_t i = kFontRows[r].find(ch); i != std::string_view::npos) {
          const size_t top = kFontTop[r] + i * 16;
          if (ch == '.') c.romTile(x, y + 8, rom, top, TileFormat::bpp2, p);
          else if (ch == '\'') c.romTile(x, y, rom, top, TileFormat::bpp2, p);
          else if (ch == '(') {
            c.romTile(x, y, rom, top, TileFormat::bpp2, p);
            c.romTile(x, y + 8, rom, top, TileFormat::bpp2, p, false, true);
          } else {
            c.romTile(x, y, rom, top, TileFormat::bpp2, p);
            c.romTile(x, y + 8, rom, kFontBottom[r] + i * 16, TileFormat::bpp2, p);
          }
          break;
        }
    }
    x += 8;
  }
}

void drawSnesHud(SnesCanvas& c, const FZeroRomData& data, const SnesHudView& v, const RaceSession& s) {
  const std::span<const uint8_t> rom = data.rawRom;
  const int lx = 0, rx = c.width() - 256, by = c.height() - 224;
  const int cx = (c.width() - 256) / 2, cy = (c.height() - 224) / 2;
  const auto hp = hudPalettes(rom);
  const auto op = objPalettes(rom);

  if (data.satellaview && s.mode == GameMode::practice) {  // BEST or GHOST, and its time
    const size_t label = s.ghost ? kGhostLabel : kBestLabel;
    for (int i = 0; i < 3; i++) c.romTile((4 + i) * 8, 23, rom, label + size_t(i) * 16, TileFormat::bpp2, hp[0]);
    const int cs = std::min(int(v.recordSec * 100 + 1e-6), 59999);
    const int line[] = {cs / 6000, 0x2a, cs / 1000 % 6, cs / 100 % 10, 0x2b, cs / 10 % 10, cs % 10};
    for (int i = 0; i < 7; i++) hudTile(c, rom, (2 + i) * 8, 32, line[i], hp[2]);
  } else {
    drawStanding(c, rom, v, hp, op);
  }

  // POWER bar: 8 tiles of 8 px, each showing 8 - (tile - 0x10) px of energy, mirrored below. The
  // cartridge lights the inside of the filled part with a colour add; a flat pink stands in for it.
  const int filled = int(std::lround(std::clamp(v.energy, 0.0, 1.0) * 64));
  c.fill(rx + 176, 21, filled, 4, snesColor(0x7edf));
  for (int row = 0; row < 2; row++) {
    for (int i = 0; i < 4; i++) hudTile(c, rom, rx + (18 + i) * 8, (2 + row) * 8, (row ? 0x1f : 0x1b) + i, hp[2]);
    for (int i = 0; i < 8; i++) {
      const int px = std::clamp(filled - i * 8, 0, 8);
      hudTile(c, rom, rx + (22 + i) * 8, (2 + row) * 8, 0x18 - px, hp[0], row == 1);
    }
    hudTile(c, rom, rx + 30 * 8, (2 + row) * 8, 0x1a, hp[0], row == 1);
  }
  // SPEED 000 km/h and its underline
  for (int i = 0; i < 4; i++) hudTile(c, rom, rx + (20 + i) * 8, 32, 0x23 + i, hp[2]);
  const int kmh = std::clamp(v.speedKmh, 0, 999);
  for (int i = 0; i < 3; i++) hudTile(c, rom, rx + (24 + i) * 8, 32, (kmh / int(std::pow(10, 2 - i))) % 10, hp[3]);
  for (int i = 0; i < 3; i++) hudTile(c, rom, rx + (27 + i) * 8, 32, 0x0a + i, hp[0]);
  hudTile(c, rom, rx + 20 * 8, 40, 0x0d, hp[2]);
  for (int i = 0; i < 8; i++) hudTile(c, rom, rx + (21 + i) * 8, 40, 0x0e, hp[2]);
  hudTile(c, rom, rx + 29 * 8, 40, 0x0f, hp[2]);

  // Time M'SS"CC
  const int total = int(std::max(0.0, v.raceTimeSec) * 100 + 1e-6);
  const int mins = std::min(9, total / 6000), secs = total / 100 % 60, cs = total % 100;
  bigDigit(c, rom, rx + 184, 48, mins, op[2]);
  c.romTile(rx + 192, 48, rom, kMinuteMark, TileFormat::bpp2, op[2]);
  bigDigit(c, rom, rx + 200, 48, secs / 10, op[2]);
  bigDigit(c, rom, rx + 208, 48, secs % 10, op[2]);
  c.romTile(rx + 216, 48, rom, kSecondMark, TileFormat::bpp2, op[2]);
  bigDigit(c, rom, rx + 224, 48, cs / 10, op[2]);
  bigDigit(c, rom, rx + 232, 48, cs % 10, op[2]);

  minimap(c, lx + 16, by + 152, *s.track, s.racers);

  // Spare machines and S-jet reserves
  if (v.spares >= 0) drawSpares(c, rom, v.spares, v.machine);
  for (int i = 0; i < 3; i++)
    c.tile(rx + 208 + i * 8, by + 208, maskedTile(rom, kSJet), op[i < v.boostCharges ? 3 : 2]);

  // Signs and announcements. The pause question takes the place of GO!!
  const int goFrame = int(std::lround(s.player->raceTime * s.tickRateHz / s.rom->clockRate));
  const int goX = cx + 96 - signShift(kGoShift, goFrame), bangX = cx + 144 - signShift(kBangShift, goFrame);
  if (!s.raceStarted && s.frameCount > 0) {
    for (int row = 0; row < 2; row++)
      for (int col = 0; col < 10; col++)
        c.tile(cx + 88 + col * 8, cy + 83 + row * 8, maskedTile(rom, kReady[size_t(row)][size_t(col)]), op[3]);
  } else if (s.raceStarted && !s.paused && bangX >= 0) {  // hidden as soon as it reaches the edge
    for (int row = 0; row < 4; row++)
      for (int col = 0; col < 8; col++)
        if (const size_t e = kGo[size_t(row)][size_t(col)])
          c.tile((col < 6 ? goX + col * 8 : bangX + (col - 6) * 8), cy + 72 + row * 8, maskedTile(rom, e), op[0]);
  } else if (!v.banner.empty()) {
    raceText(c, rom, cx + 128 - int(v.banner.size()) * 4, cy + 83, v.banner, op[0]);  // as "2. BIG BLUE"
  }
}

void drawSnesCourseSelect(SnesCanvas& c, const FZeroRomData& data, int track, double t) {
  const std::span<const uint8_t> rom = data.rawRom;
  const int cx = (c.width() - 256) / 2, cy = (c.height() - 224) / 2;
  const auto op = objPalettes(rom);
  const std::string name = std::to_string(track + 1) + ". " + data.trackList[size_t(track)].name;
  const int x = cx + 128 - int(name.size()) * 4;
  raceText(c, rom, cx + 76, cy + 48, "COURSE SELECT", op[2]);
  raceText(c, rom, x, cy + 83, name, op[0]);
  if (std::fmod(t, 0.5) < 0.25) {  // the cartridge says PUSH SELECT; here left and right change the course
    c.tile(x - 16, cy + 87, maskedTile(rom, kCursor), op[3], true);
    c.tile(x + int(name.size()) * 8 + 8, cy + 87, maskedTile(rom, kCursor), op[3]);
  }
  minimap(c, 16, c.height() - 224 + 152, data.decodeTrack(track), {});
}

void drawSnesPause(SnesCanvas& c, const FZeroRomData& data, bool yes, double t) {
  const std::span<const uint8_t> rom = data.rawRom;
  const int cx = (c.width() - 256) / 2, cy = (c.height() - 224) / 2;
  const auto op = objPalettes(rom);
  raceText(c, rom, cx + 88, cy + 80, "GIVE UP ?", op[0]);
  raceText(c, rom, cx + 80, cy + 112, "YES", op[1]);
  raceText(c, rom, cx + 152, cy + 112, "NO", op[3]);
  if (std::fmod(t, 0.5) < 0.25) {  // the blinking brackets round the choice
    const int x = yes ? cx + 72 : cx + 140;
    raceText(c, rom, x, cy + 112, "(", op[2]);
    raceText(c, rom, x + 28, cy + 112, ")", op[2]);
  }
}

void drawSnesResult(SnesCanvas& c, const FZeroRomData& data, const SnesResultView& v, double t) {
  using End = SnesResultView::End;
  const std::span<const uint8_t> rom = data.rawRom;
  const int cx = (c.width() - 256) / 2, cy = (c.height() - 224) / 2;
  const auto op = objPalettes(rom);
  if (v.end != End::finished || v.screen != SnesResultView::Screen::table) c.clear(0xff000000u);  // lost: black
  drawScore(c, rom, v.score, hudPalette(rom, 2));
  if (v.spares >= 0) drawSpares(c, rom, v.spares, v.machine);
  const bool blink = std::fmod(t, 0.5) < 0.25;
  switch (v.screen) {
    case SnesResultView::Screen::lost: raceText(c, rom, cx + 96, cy + 83, "YOU LOST", op[1]); break;
    case SnesResultView::Screen::choice:
      if (v.gameOver) {
        raceText(c, rom, cx + 92, cy + 83, "GAME OVER", op[1]);
        break;
      }
      c.tile(cx + 80, cy + (v.tryAgain ? 92 : 132), maskedTile(rom, kCursor), op[3]);
      raceText(c, rom, cx + 96, cy + 88, "TRY AGAIN", op[v.tryAgain ? 3 : 1]);
      raceText(c, rom, cx + 96, cy + 128, "END GAME", op[v.tryAgain ? 1 : 3]);
      break;
    case SnesResultView::Screen::table: {
      raceText(c, rom, cx + 72, cy + 32, "LAP", op[1]);
      raceText(c, rom, cx + 152, cy + 32, "RANK", op[1]);
      const size_t rows = std::min({v.lapTimes.size(), size_t(5), size_t(std::max(0, v.rowsShown))});
      const auto best = std::min_element(v.lapTimes.begin(), v.lapTimes.end()) - v.lapTimes.begin();
      const bool done = v.end == End::finished && rows == std::min(v.lapTimes.size(), size_t(5));
      for (size_t i = 0; i < rows; i++) {
        const int y = cy + 48 + int(i) * 24;
        const SnesPalette& p = op[i % 2 ? 3 : 0];
        lapTime(c, rom, cx + 72, y, v.lapTimes[i], done && blink && ptrdiff_t(i) == best ? op[1] : p);
        if (i < v.lapRanks.size()) {
          const std::string r = std::to_string(v.lapRanks[i]);
          raceText(c, rom, cx + 184 - int(r.size()) * 8, y, r, p);
          if (v.end == End::rankedOut && i + 1 == v.lapTimes.size() && v.cutoff > 0)
            raceText(c, rom, cx + 184, y, "(^" + std::to_string(v.cutoff) + ")", op[2]);
        }
      }
      if (done) {
        raceText(c, rom, cx + 72, cy + 168, "TOTAL", op[1]);
        lapTime(c, rom, cx + 72, cy + 184, v.total, blink ? op[1] : op[2]);
        const std::string r = std::to_string(v.finalRank);
        raceText(c, rom, cx + 184 - int(r.size()) * 8, cy + 184, r, op[2]);
      }
      if (v.end == End::rankedOut) raceText(c, rom, cx + 92, cy + 192, "RANKED OUT", op[2]);
      if (v.end == End::gaveUp) raceText(c, rom, cx + 104, cy + 192, "GIVE UP", op[2]);
      break;
    }
  }
}

}  // namespace fnero::ui
