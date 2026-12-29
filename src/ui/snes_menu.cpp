#include "ui/snes_menu.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <string>
#include <map>

#include "rom/machine_sprites.h"
#include "ui/snes_hud.h"

namespace fnero::ui {

namespace {

constexpr size_t kMenuSheet = 0x76800;     // 3bpp, 256 tiles
constexpr size_t kMenuPalettes = 0x76100;  // 8 BG palettes of 16 colours
// Title screen OBJ sheet (4bpp, 16 tiles = 0x200 bytes per row) and its palettes.
constexpr size_t kTitleSheet = 0x66c00;
constexpr size_t kTitleFont = 0x67800;       // 8x16 letters: top tile, bottom tile 0x200 later
constexpr size_t kTitlePalettes = 0x7c2e0;  // OBJ palettes 0 (logo) and 1 (menu words)
// Car select icons: 5x3 tiles per machine, one per sprite bank, BG palette 4 + machine.
constexpr size_t kCarIcon = 0x455e0;
constexpr std::array<int, 15> kIconTiles{0, 1, 2, 3, 4, 8, 9, 10, 11, 12, 5, 6, 7, 13, 14};
// The cartridge lists the machines Falcon, Fox, Goose, Stingray (our indices 0, 2, 1, 3).
constexpr std::array<int, 4> kSlotMachine{0, 2, 1, 3};
constexpr std::array<const char*, 4> kLeagues{"KNIGHT LEAGUE", "QUEEN LEAGUE", "KING LEAGUE", "ACE LEAGUE"};
constexpr std::array<const char*, 4> kClasses{"BEGINNER", "STANDARD", "EXPERT", "MASTER"};

// Satellaview: the title picture (4bpp tiles, a 32x32 map, 8 palettes), the window colours of each
// machine (entries 3-5 of palette 0) and the rival icons (3x2 tiles per machine bank).
constexpr size_t kBsTitleTiles = 0xd0000, kBsTitleMap = 0x6aa00, kBsTitlePalettes = 0x6b200;
constexpr size_t kBsFrameColors = 0x188aa;
constexpr size_t kBsRivalIcon = 0x46860;

// A run of menu tiles on the 8x8 grid of the 256x224 screen: n tiles from `tile`, stepping by inc.
struct Run {
  int col, row, tile, n = 1, inc = 1, pal = 1;
  bool turned = false;  // flipped both ways
};

// Spec window rows that differ per machine (our machine order), captured from the cartridge.
const std::array<std::vector<Run>, 4> kSpecValues{{
    {{22, 7, 0x46, 4}, {26, 7, 0x4d}, {27, 7, 0x79}, {22, 9, 0x54, 4}, {22, 11, 0x5b, 2}, {22, 13, 0x5d, 2}},
    {{22, 7, 0xbb, 4, 1, 0}, {26, 7, 0x4d}, {27, 7, 0x78}, {22, 9, 0x6c}, {23, 9, 0x74}, {24, 9, 0x56, 2},
     {22, 11, 0x62, 2}, {22, 13, 0x6d, 2}},
    {{22, 7, 0xc0, 4, 1, 0}, {26, 7, 0x4d}, {27, 7, 0x79}, {22, 9, 0x75, 2, 1, 0}, {24, 9, 0x56, 2},
     {22, 11, 0x64, 2}, {22, 13, 0x6a, 2}},
    {{22, 7, 0xb7, 4, 1, 0}, {26, 7, 0x4d}, {27, 7, 0x77}, {22, 9, 0x5f}, {23, 9, 0x6f}, {24, 9, 0x56, 2},
     {22, 11, 0x60, 2}, {22, 13, 0x70, 2}},
}};
// Their acceleration curves (palette 0).
const std::array<std::vector<Run>, 4> kSpecCurves{{
    {{20, 17, 0x86, 2, 1, 0}, {22, 17, 0x88, 6, 0, 0}, {17, 18, 0x83, 3, 1, 0}, {16, 19, 0x82, 1, 1, 0},
     {15, 20, 0x81, 1, 1, 0}, {15, 21, 0x80, 1, 1, 0}},
    {{23, 17, 0x9d, 2, 1, 0}, {25, 17, 0x9f, 3, 0, 0}, {18, 18, 0x97, 6, 1, 0}, {16, 19, 0x94, 3, 1, 0},
     {15, 20, 0x92, 2, 1, 0}, {15, 21, 0x91, 1, 1, 0}},
    {{17, 17, 0x8f, 1, 1, 0}, {18, 17, 0x90, 10, 0, 0}, {16, 18, 0x8d, 2, 1, 0}, {15, 19, 0x8b, 2, 1, 0},
     {15, 20, 0x8a, 1, 1, 0}, {15, 21, 0x89, 1, 1, 0}},
    {{24, 17, 0xac, 2, 1, 0}, {26, 17, 0xaa, 2, 1, 0}, {20, 18, 0xa8, 4, 1, 0}, {17, 19, 0xa4, 4, 1, 0},
     {15, 20, 0xa1, 3, 1, 0}, {15, 21, 0xa0, 1, 1, 0}},
}};
// The same for the Satellaview machines.
const std::array<std::vector<Run>, 4> kBsSpecValues{{
    {{22, 7, 0x46, 4}, {26, 7, 0x4d}, {27, 7, 0x77, 1, 1, 0}, {22, 9, 0x54, 4}, {22, 11, 0x5b, 2}, {22, 13, 0x5d, 2}},
    {{22, 7, 0xbb, 3, 1, 0}, {25, 7, 0x4d, 1, 1, 0}, {26, 7, 0xbe, 1, 1, 0}, {22, 9, 0x6c}, {23, 9, 0x74},
     {24, 9, 0x56, 2}, {22, 11, 0x62, 2}, {22, 13, 0x6d, 2}},
    {{22, 7, 0xc0, 4, 1, 0}, {26, 7, 0x4d}, {27, 7, 0x79}, {22, 9, 0x75, 2, 1, 0}, {24, 9, 0x56, 2},
     {22, 11, 0x64, 2}, {22, 13, 0x6a, 2}},
    {{22, 7, 0xb7, 4, 1, 0}, {26, 7, 0x7c, 1, 1, 0}, {27, 7, 0x4d}, {28, 7, 0x79, 1, 1, 0}, {22, 9, 0x5f},
     {23, 9, 0x6e, 1, 1, 0}, {24, 9, 0x7a, 1, 1, 0}, {25, 9, 0x57}, {22, 11, 0xa0, 2, 1, 0}, {22, 13, 0x70, 2},
     {24, 13, 0x7b, 1, 1, 0}, {25, 13, 0x73}},
}};
const std::array<std::vector<Run>, 4> kBsSpecCurves{{
    {{17, 17, 0x80, 3, 1, 0}, {20, 17, 0x82, 8, 0, 0}, {16, 18, 0x83, 2, 1, 0}, {16, 19, 0x85, 1, 1, 0},
     {15, 20, 0x86, 2, 1, 0}, {15, 21, 0x88, 1, 1, 0}},
    {{17, 17, 0x95, 2, 1, 0}, {19, 17, 0x96, 9, 0, 0}, {16, 18, 0x97, 1, 1, 0}, {19, 18, 0x98, 1, 1, 0},
     {16, 19, 0x97, 1, 1, 0, true}, {15, 20, 0x97, 1, 1, 0}, {15, 21, 0x97, 1, 1, 0, true}},
    {{21, 17, 0x89, 5, 1, 0}, {26, 17, 0x8d, 2, 0, 0}, {18, 18, 0x8a, 2, 1, 0}, {20, 18, 0x8e, 2, 1, 0},
     {16, 19, 0x90, 2, 1, 0}, {15, 20, 0x92, 2, 1, 0}, {15, 21, 0x94, 1, 1, 0}},
    {{24, 17, 0x6f, 1, 1, 0}, {25, 17, 0x7d, 1, 1, 0}, {26, 17, 0x82, 2, 0, 0}, {20, 18, 0xaa, 4, 1, 0},
     {17, 19, 0xa6, 4, 1, 0}, {15, 20, 0xa3, 3, 1, 0}, {15, 21, 0xa2, 1, 1, 0}},
}};
// Labels, axes and the ACCELERATION caption shared by every spec window.
const std::vector<Run> kSpecStatic{
    {15, 7, 0x40, 6},  {21, 7, 0x4a},  {15, 9, 0x4e, 6},  {21, 9, 0x4a},   {15, 11, 0x4e, 2}, {17, 11, 0x58, 3},
    {21, 11, 0x4a},    {15, 13, 0x66, 4}, {21, 13, 0x4a}, {18, 15, 0xb0, 7}, {14, 16, 0x4b, 2}, {16, 16, 0x3f},
    {24, 11, 0x4b, 2}, {26, 11, 0x3f}, {24, 13, 0x72, 2}, {14, 17, 0x7e},     {14, 18, 0x7e},    {14, 19, 0x7e},   {14, 20, 0x7e},   {14, 21, 0x7e}, {14, 22, 0xae}, {15, 22, 0x7f, 13, 0},
};

int slotOf(int machine) {
  for (int i = 0; i < 4; i++)
    if (kSlotMachine[size_t(i)] == machine) return i;
  return 0;
}

int bigTile(char ch) {
  if (ch >= 'A' && ch <= 'P') return ch - 'A';
  if (ch >= 'Q' && ch <= 'Z') return 0x20 + (ch - 'Q');
  return -1;
}

int smallTile(char ch) {
  static constexpr std::array<uint8_t, 26> t{0xaf, 0xbf, 0xc4, 0xc5, 0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xcb, 0xcc, 0xcd, 0xcf,
                                             0xce, 0xd0, 0xd1, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6, 0xd7, 0xd8, 0xd9, 0xda, 0xdb};
  return ch >= 'A' && ch <= 'Z' ? t[size_t(ch - 'A')] : -1;
}

SnesPalette menuPalette(std::span<const uint8_t> rom, int index) { return romPalette(rom, kMenuPalettes + size_t(index) * 32); }

void menuTile(SnesCanvas& c, std::span<const uint8_t> rom, int x, int y, int tile, const SnesPalette& p, bool hflip = false,
              bool vflip = false) {
  c.romTile(x, y, rom, kMenuSheet + size_t(tile) * 24, TileFormat::bpp3, p, hflip, vflip);
}

// The 8x16 menu font (A-Z), 8 px per character; other characters leave a gap.
void bigText(SnesCanvas& c, std::span<const uint8_t> rom, int x, int y, std::string_view s, const SnesPalette& p) {
  for (char ch : s) {
    if (const int t = bigTile(ch); t >= 0) {
      menuTile(c, rom, x, y, t, p);
      menuTile(c, rom, x, y + 8, t + 0x10, p);
    }
    x += 8;
  }
}

// The 8x8 menu font (A-Z).
void smallText(SnesCanvas& c, std::span<const uint8_t> rom, int x, int y, std::string_view s, const SnesPalette& p) {
  for (char ch : s) {
    if (const int t = smallTile(ch); t >= 0) menuTile(c, rom, x, y, t, p);
    x += 8;
  }
}

// Title menu words: column / row pair of each letter in the title OBJ font.
void titleWord(SnesCanvas& c, std::span<const uint8_t> rom, int x, int y, std::string_view s, const SnesPalette& p) {
  static const std::map<char, std::pair<int, int>> glyph{
      {'G', {0, 0}}, {'R', {1, 0}}, {'A', {2, 0}},  {'N', {3, 0}},  {'D', {4, 0}}, {'P', {6, 0}}, {'I', {8, 0}},
      {'X', {9, 0}}, {'E', {11, 0}}, {'C', {12, 0}}, {'O', {13, 0}}, {'T', {2, 1}}, {'S', {6, 1}}};
  for (char ch : s) {
    if (auto it = glyph.find(ch); it != glyph.end()) {
      const size_t top = kTitleFont + size_t(it->second.second) * 0x400 + size_t(it->second.first) * 32;
      c.romTile(x, y, rom, top, TileFormat::bpp4, p);
      c.romTile(x, y + 8, rom, top + 0x200, TileFormat::bpp4, p);
    }
    x += 8;
  }
}

// What a decoded picture was read from.
struct RomKey {
  const FZeroRomData* rom = nullptr;
  int checksum = 0;  // the next ROM may land at the address of the last
  bool changed(const FZeroRomData& now) {
    if (rom == &now && checksum == now.checksum) return false;
    rom = &now, checksum = now.checksum;
    return true;
  }
};

// The Satellaview title is one full-screen picture. Its plaque (the logo on black) and copyright line are
// taken from it; the live track shows through the rest.
void satellaviewTitle(SnesCanvas& c, const FZeroRomData& data, int ox, int oy) {
  static SnesCanvas pic;
  static RomKey decoded;
  if (decoded.changed(data)) {
    const std::span<const uint8_t> rom = data.rawRom;
    pic.resize(256, 256);  // and clears it
    for (int i = 0; i < 1024; i++) {
      const size_t a = kBsTitleMap + size_t(i) * 2;
      const int e = rom[a] | rom[a + 1] << 8;
      pic.romTile(i % 32 * 8, i / 32 * 8, rom, kBsTitleTiles + size_t(e & 0x3ff) * 32, TileFormat::bpp4,
                  romPalette(rom, kBsTitlePalettes + size_t(e >> 10 & 7) * 32), e & 0x4000, e & 0x8000);
    }
  }
  oy -= 1;  // the background starts one line down
  for (const auto& [y0, y1, x0, x1] : {std::array{10, 19, 28, 227}, {19, 88, 21, 236}, {88, 97, 27, 229}})
    for (int y = y0; y < y1; y++)
      for (int x = x0; x < x1; x++) c.pixel(ox + x, oy + y, pic.data()[y * 256 + x] | 0xff000000u);
  for (const bool ink : {false, true})  // a black outline first, then the white letters
    for (int y = 192; y < 205; y++)
      for (int x = 72; x < 173; x++) {
        const uint32_t p = pic.data()[y * 256 + x];
        if (std::min({p & 255, p >> 8 & 255, p >> 16 & 255}) <= 170) continue;
        if (ink) c.pixel(ox + x, oy + y, p);
        else c.fill(ox + x - 1, oy + y - 1, 3, 3, 0xff000000u);
      }
}

void runs(SnesCanvas& c, std::span<const uint8_t> rom, int ox, int oy, const std::vector<Run>& rs,
          const std::array<SnesPalette, 8>& pal) {
  for (const Run& r : rs)
    for (int i = 0; i < r.n; i++) {
      const int x = ox + (r.col + i) * 8, y = oy + r.row * 8;
      c.fill(x, y, 8, 8, 0xff000000u);  // a later run replaces the tile under it, as in the console's map
      menuTile(c, rom, x, y, r.tile + i * r.inc, pal[size_t(r.pal)], r.turned, r.turned);
    }
}

// The double-line window with a big-font title cut into its top edge. `gap` leaves the bottom edge open
// between those columns (the spec window's YES / NO), `versus` the left edge (the rival window's VS).
void window(SnesCanvas& c, std::span<const uint8_t> rom, int ox, int oy, int col0, int row0, int col1, int row1,
            std::string_view title, const SnesPalette& titlePal, const SnesPalette& frame, int gap0 = 99, int gap1 = -1, bool versus = false) {
  const int inner = col1 - col0 - 1, len = int(title.size()), tx = col0 + 1 + (inner - len) / 2;
  auto at = [&](int col, int row, int t, bool h = false, bool v = false) {
    menuTile(c, rom, ox + col * 8, oy + row * 8, t, frame, h, v);
  };
  const int top = row0 + 1;
  at(col0, top, 0x3e, false, true);
  at(col1, top, 0x3e, true, true);
  at(col0, row1, 0x3e);
  at(col1, row1, 0x3e, true);
  for (int col = col0 + 1; col < col1; col++) {
    if (col < tx - 1 || col > tx + len) at(col, top, 0x3d);
    if (col < gap0 || col > gap1) at(col, row1, 0x3d, false, true);
  }
  for (int row = top + 1; row < row1; row++) {
    if (!versus || row < 13 || row > 16) at(col0, row, 0x3c);
    at(col1, row, 0x3c, true);
  }
  bigText(c, rom, ox + tx * 8, oy + row0 * 8, title, titlePal);
}

uint32_t rgba(const RGB& p) { return uint32_t(p.r) | uint32_t(p.g) << 8 | uint32_t(p.b) << 16 | 0xff000000u; }

// The selected machine turning on the spot. The cartridge keeps it still; the ROM has 24 views per turn
// (13 drawn, the far side mirrored), so the turn steps through all of them, 24 a second.
void drawMachineSprite(SnesCanvas& c, const FZeroRomData& rom, int machine, int x, int y, double nowSec) {
  static std::array<std::vector<SpriteFrame>, 4> cache;
  static RomKey decoded;
  if (decoded.changed(rom))
    for (int m = 0; m < 4; m++) cache[size_t(m)] = decodeMachineSprites(rom.rawRom, m);
  const auto& views = cache[size_t(machine)];
  if (views.size() < 13) return;
  const int step = (int(std::floor(nowSec * 24)) + SIDE) % 24;
  const int view = step <= 12 ? step : 24 - step;
  const bool mirror = step > 12;
  const auto& pal = rom.machines[size_t(machine)].spritePalette;
  const SpriteFrame& f = views[size_t(view)];
  for (int py = 0; py < FRAME_HEIGHT; py++)
    for (int px = 0; px < FRAME_WIDTH; px++) {
      const uint8_t i = f[size_t(py * FRAME_WIDTH + (mirror ? FRAME_WIDTH - 1 - px : px))];
      if (i) c.pixel(x + px, y + py, rgba(pal[i]));
    }
}

}  // namespace

void SnesMenu::update(const SnesMenuInput& in, const SnesMenuState& s, std::vector<UiAction>& out) {
  const bool gp = s.mode == GameMode::grand_prix;
  switch (screen_) {
    case Screen::title:
      if (in.up || in.down) {
        cursor_ ^= 1;
        out.push_back({cursor_ == 0 ? UiAction::tabGp : UiAction::tabPractice});
      }
      if (in.hz) out.push_back({UiAction::toggleHz});
      if (in.mute) out.push_back({UiAction::toggleMute});
      if (in.loadRom) out.push_back({UiAction::browseRom});
      if (in.switchRom && s.otherRoms) out.push_back({UiAction::switchRom});
      if (in.confirm) {
        out.push_back({cursor_ == 0 ? UiAction::tabGp : UiAction::tabPractice});
        screen_ = Screen::car;
        cursor_ = slotOf(s.machine);
      }
      break;
    case Screen::car:
      if (in.up || in.down) {
        cursor_ = (cursor_ + (in.up ? 3 : 1)) % 4;
        out.push_back({UiAction::machine, kSlotMachine[size_t(cursor_)]});
      }
      if (in.confirm) screen_ = Screen::spec, yes_ = true, out.push_back({UiAction::machine, kSlotMachine[size_t(cursor_)]});
      if (in.back) screen_ = Screen::title, cursor_ = gp ? 0 : 1;
      break;
    case Screen::spec:
      if (in.left || in.right || in.up || in.down) yes_ = !yes_, out.push_back({UiAction::machine, s.machine});
      if (in.back || (in.confirm && !yes_)) screen_ = Screen::car, cursor_ = slotOf(s.machine);
      else if (in.confirm && s.satellaview && !gp) screen_ = Screen::rival;
      else if (in.confirm) screen_ = Screen::select, cursor_ = gp ? s.league : s.track % 5;
      break;
    case Screen::select:
      if (gp) {  // the leagues, then the class
        const int classRow = s.satellaview ? 1 : 3;
        if (in.up || in.down) {
          cursor_ = (cursor_ + (in.up ? classRow : 1)) % (classRow + 1);
          if (cursor_ < classRow) out.push_back({UiAction::league, cursor_});
        }
        if (cursor_ == classRow && (in.left || in.right))
          out.push_back({UiAction::difficulty, (int(s.difficulty) + (in.left ? 3 : 1)) % 4});
      } else {  // five courses of the league; left / right changes league
        if (in.up || in.down) {
          cursor_ = (cursor_ + (in.up ? 4 : 1)) % 5;
          out.push_back({UiAction::track, s.league * 5 + cursor_});
        }
        if (in.left || in.right) {
          const int league = (s.league + (in.left ? 2 : 1)) % 3;
          out.push_back({UiAction::league, league});
          out.push_back({UiAction::track, league * 5 + cursor_});
        }
      }
      if (in.confirm) out.push_back({UiAction::startRace});
      if (in.back) screen_ = Screen::spec, yes_ = true;
      break;
    case Screen::rival: {  // two rows of two machines, NO RIVAL, GHOST
      int r = s.rival;
      if ((in.left || in.right) && r < 4) r ^= 1;
      if (in.down) r = r < 2 ? r + 2 : r < 4 ? kNoRival : GHOST_RIVAL;
      if (in.up) r = r == GHOST_RIVAL ? kNoRival : r == kNoRival ? 2 : r & 1;
      if (r != s.rival) out.push_back({UiAction::rival, r});
      if (in.confirm) screen_ = Screen::course, out.push_back({UiAction::track, s.track});
      if (in.back) screen_ = Screen::spec, yes_ = true;
      break;
    }
    case Screen::course:
      if (in.up || in.down || in.left || in.right) out.push_back({UiAction::track, (s.track + (in.up || in.left ? 4 : 1)) % 5});
      if (in.confirm) out.push_back({UiAction::startRace});
      if (in.back) screen_ = Screen::rival;
      break;
  }
}

void SnesMenu::draw(SnesCanvas& c, int ox, int oy, const FZeroRomData& data, const SnesMenuState& s, double t) const {
  const std::span<const uint8_t> rom = data.rawRom;
  std::array<SnesPalette, 8> pal;
  for (int i = 0; i < 8; i++) pal[size_t(i)] = menuPalette(rom, i);

  if (screen_ == Screen::title) {
    const SnesPalette logo = romPalette(rom, kTitlePalettes), words = romPalette(rom, kTitlePalettes + 32);
    titleWord(c, rom, ox + 84, oy + 104, "GRAND PRIX", words);
    titleWord(c, rom, ox + 84, oy + 128, "PRACTICE", words);
    const int cy = oy + (cursor_ == 0 ? 104 : 128);
    c.romTile(ox + 68, cy, rom, kTitleFont + 5 * 32, TileFormat::bpp4, logo);  // the lightning cursor
    c.romTile(ox + 68, cy + 8, rom, kTitleFont + 5 * 32 + 0x200, TileFormat::bpp4, logo);
    if (data.satellaview) {
      satellaviewTitle(c, data, ox, oy);
    } else {
      for (int ty = 0; ty < 6; ty++)
        for (int tx = 0; tx < 16; tx++)
          c.romTile(ox + 60 + tx * 8, oy + 32 + ty * 8, rom, kTitleSheet + size_t(ty) * 0x200 + size_t(tx) * 32,
                    TileFormat::bpp4, logo);
      c.romTile(ox + 188, oy + 32, rom, 0x67d00, TileFormat::bpp4, logo);  // TM
      c.romTile(ox + 196, oy + 32, rom, 0x67d20, TileFormat::bpp4, logo);
      // (c) 1990, 1991 Nintendo
      static constexpr std::array<int, 13> line{7, 8, 9, 10, 8, 6, 11, 0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b};
      for (size_t i = 0; i < line.size(); i++)
        c.romTile(ox + 72 + int(i) * 8, oy + 192, rom, 0x67d40 + size_t((line[i] & 15) - 6) * 32 + size_t(line[i] >> 4) * 0x200,
                  TileFormat::bpp4, logo);
    }
    // Not on the cartridge: the app's own settings, each key on a small yellow key cap.
    using Key = std::pair<std::string, std::string>;
    const auto keyLine = [&](int y, const std::vector<Key>& keys) {
      const auto labelWidth = [](std::string_view l) { return int(l.size()) * 8 - int(std::count(l.begin(), l.end(), ' ')) * 4; };
      int width = -14;
      for (const auto& [k, label] : keys) width += int(k.size()) * 8 + 5 + labelWidth(label) + 14;
      int x = ox + (256 - width) / 2;
      c.fill(x - 8, y - 5, width + 16, 18, 0xb0180808u);  // a dark see-through strip keeps it legible on the road
      SnesPalette shadow;
      shadow.fill(0xff000000u);
      for (const auto& [k, label] : keys) {
        const int cap = int(k.size()) * 8;
        c.fill(x - 1, y - 2, cap + 3, 12, snesColor(0x6318));  // the cap: light rim, dark face
        c.fill(x, y - 1, cap + 1, 10, snesColor(0x0c63));
        smallText(c, rom, x + 1, y, k, pal[1]);
        x += cap + 5;
        for (const char ch : label) {  // half-width spaces keep the line inside the screen
          if (ch == ' ') {
            x += 4;
            continue;
          }
          smallText(c, rom, x + 1, y + 1, {&ch, 1}, shadow);
          smallText(c, rom, x, y, {&ch, 1}, pal[2]);
          x += 8;
        }
        x += 14;
      }
    };
    if (s.otherRoms) keyLine(oy + 168, {{"TAB", "CHANGE GAME"}});
    keyLine(oy + 208, {{"L", "LOAD ROM"}, {"H", s.tickRateHz == 50 ? "PAL" : "NTSC"}, {"M", s.muted ? "SOUND OFF" : "SOUND ON"}});
    return;
  }

  if (screen_ == Screen::course) {
    drawSnesCourseSelect(c, data, s.track, t);
    return;
  }

  c.clear(0xff000000u);
  if (data.satellaview) {  // the cursor and the windows wear the machine's colours
    const SnesPalette own = romPalette(rom, kBsFrameColors + size_t(s.machine) * 6);
    std::copy_n(own.begin(), 3, pal[0].begin() + 3);
  }
  // The four machines down the left; the selected one turns as its larger race sprite.
  const int selSlot = screen_ == Screen::car ? cursor_ : slotOf(s.machine);
  for (int slot = 0; slot < 4; slot++) {
    const int m = kSlotMachine[size_t(slot)], y = oy + 48 + slot * 40;
    if (slot == selSlot) {
      drawMachineSprite(c, data, m, ox + 28, y - 4, t);
      continue;
    }
    for (size_t i = 0; i < kIconTiles.size(); i++)
      c.romTile(ox + 32 + int(i % 5) * 8, y + int(i / 5) * 8, rom, kCarIcon + size_t(m) * 0x8000 + size_t(kIconTiles[i]) * 32,
                TileFormat::bpp4, pal[size_t(4 + m)]);
  }
  menuTile(c, rom, ox + 16, oy + 56 + selSlot * 40, 0x3a, pal[0]);
  menuTile(c, rom, ox + 16, oy + 64 + selSlot * 40, 0x3b, pal[0]);

  const bool gp = s.mode == GameMode::grand_prix;
  if (screen_ == Screen::car) {
    bigText(c, rom, ox + 112, oy + 88, gp ? "GRAND PRIX MODE" : "PRACTICE MODE", pal[1]);
    bigText(c, rom, ox + 112, oy + 128, "SELECT YOUR CAR", pal[2]);
    return;
  }
  if (screen_ == Screen::spec) {
    const int m = s.machine;
    window(c, rom, ox, oy, 13, 4, 29, 23, data.machines[size_t(m)].name, pal[0], pal[0], 17, 25);
    runs(c, rom, ox, oy, kSpecStatic, pal);
    runs(c, rom, ox, oy, (data.satellaview ? kBsSpecValues : kSpecValues)[size_t(m)], pal);
    runs(c, rom, ox, oy, (data.satellaview ? kBsSpecCurves : kSpecCurves)[size_t(m)], pal);
    // YES / NO with the cursor after the choice
    for (int i = 0; i < 3; i++) menuTile(c, rom, ox + (18 + i) * 8, oy + 23 * 8, 0x2a + i, pal[yes_ ? 2 : 3]);
    for (int i = 0; i < 2; i++) menuTile(c, rom, ox + (23 + i) * 8, oy + 23 * 8, 0x2d + i, pal[yes_ ? 3 : 2]);
    if (int(t * 4) % 2 == 0) menuTile(c, rom, ox + (yes_ ? 21 : 25) * 8, oy + 23 * 8, 0x2f, pal[2]);
    return;
  }
  if (screen_ == Screen::rival) {
    window(c, rom, ox, oy, 13, 4, 29, 23, "SELECT", pal[1], pal[0], 99, -1, true);
    bigText(c, rom, ox + 13 * 8, oy + 14 * 8, "VS", pal[2]);
    smallText(c, rom, ox + 17 * 8, oy + 8 * 8, "RIVAL CAR", pal[1]);
    for (int m = 0; m < 4; m++) {
      SnesPalette p = pal[size_t(4 + m)];
      if (m == s.rival)
        for (size_t i = 0; i < p.size(); i++) p[i] = rgba(data.machines[size_t(m)].spritePalette[i]);
      for (int i = 0; i < 6; i++)
        c.romTile(ox + (17 + m % 2 * 6 + i % 3) * 8, oy + (11 + m / 2 * 4 + i / 3) * 8, rom,
                  kBsRivalIcon + size_t(m) * 0x8000 + size_t(i) * 32, TileFormat::bpp4, p);
    }
    smallText(c, rom, ox + 17 * 8, oy + 19 * 8, "NO RIVAL", pal[s.rival == kNoRival ? 2 : 3]);
    smallText(c, rom, ox + 17 * 8, oy + 21 * 8, "GHOST", pal[s.rival == GHOST_RIVAL ? 2 : 3]);
    const int y = s.rival < 4 ? 93 + s.rival / 2 * 32 : s.rival == kNoRival ? 153 : 169;
    if (int(t * 4) % 2 == 0) menuTile(c, rom, ox + (s.rival < 4 ? 120 + s.rival % 2 * 48 : 120), oy + y, 0x2f, pal[1], true);
    return;
  }
  window(c, rom, ox, oy, 13, 4, 29, 23, "SELECT", pal[1], pal[0]);
  const auto cursorAt = [&](int row) {
    if (int(t * 4) % 2 == 0) menuTile(c, rom, ox + (data.satellaview ? 14 : 15) * 8, oy + row * 8, 0x2f, pal[1], true);
  };
  if (gp) {
    smallText(c, rom, ox + 15 * 8, oy + 8 * 8, "LEAGUE", pal[1]);
    const int leagues = data.satellaview ? 1 : 3;
    for (int i = 0; i < leagues; i++)
      smallText(c, rom, ox + 16 * 8, oy + (11 + i * 2) * 8, kLeagues[size_t(data.satellaview ? 3 : i)], pal[i == s.league ? 2 : 3]);
    smallText(c, rom, ox + 15 * 8, oy + 18 * 8, "CLASS", pal[1]);
    smallText(c, rom, ox + 16 * 8, oy + 21 * 8, kClasses[size_t(s.difficulty)], pal[cursor_ == leagues ? 2 : 3]);
    if (cursor_ == leagues) {  // left / right arrows around the class
      menuTile(c, rom, ox + 15 * 8, oy + 21 * 8, 0x2f, pal[1]);
      menuTile(c, rom, ox + (16 + int(std::string_view(kClasses[size_t(s.difficulty)]).size())) * 8, oy + 21 * 8,
                     0x2f, pal[1], true);
    } else {
      cursorAt(11 + cursor_ * 2);
    }
  } else {
    menuTile(c, rom, ox + 14 * 8, oy + 8 * 8, 0x2f, pal[1]);
    smallText(c, rom, ox + 15 * 8, oy + 8 * 8, kLeagues[size_t(s.league)], pal[1]);
    menuTile(c, rom, ox + (15 + int(std::string_view(kLeagues[size_t(s.league)]).size())) * 8, oy + 8 * 8, 0x2f,
                   pal[1], true);
    for (int i = 0; i < 5; i++) {
      const TrackMetadata& tr = data.trackList[size_t(s.league * 5 + i)];
      std::string name = tr.name;
      for (char& ch : name) ch = char(std::toupper(static_cast<unsigned char>(ch)));
      smallText(c, rom, ox + 16 * 8, oy + (11 + i * 2) * 8, name, pal[s.league * 5 + i == s.track ? 2 : 3]);
    }
    cursorAt(11 + (s.track % 5) * 2);
  }
}

}  // namespace fnero::ui
