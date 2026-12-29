#pragma once
// The cartridge's own menus, drawn from its graphics: title (F-ZERO logo, GRAND PRIX / PRACTICE),
// car select with the four machines down the left, the machine's spec window (YES / NO), then the
// SELECT window (Grand Prix: league and class; Practice: league and course). BS F-Zero Grand Prix 2
// has one league, and its practice asks for the rival and then for the course, over the course itself.
//
// Contract:
// - Layouts and ROM locations come from Snes9x captures of both cartridges (VRAM, CGRAM and OAM at
//   each screen). Everything drawn is read from the loaded ROM at those locations.
// - update() turns one key press into navigation and appends the same UiActions the mouse menu
//   used (tabGp / tabPractice / machine / rival / league / track / difficulty / startRace, plus
//   toggleHz, toggleMute, switchRom and browseRom on the title screen), so the app keeps one code
//   path for selections.
// - draw() paints the 256x224 screen at (ox, oy) of the canvas. The title and course screens leave the
//   canvas transparent so the live 3D track shows through (showsTrack()); the other screens are on
//   black, as on the SNES.
#include <span>
#include <string_view>
#include <vector>

#include "engine/fzero_race.h"
#include "rom/fzero_rom_parser.h"
#include "ui/snes_gfx.h"
#include "ui/theme.h"

namespace fnero::ui {

struct SnesMenuInput {
  bool up = false, down = false, left = false, right = false, confirm = false, back = false;
  bool hz = false, mute = false, loadRom = false, switchRom = false;
  bool operator==(const SnesMenuInput&) const = default;
};

inline constexpr int kNoRival = GHOST_RIVAL + 1;

struct SnesMenuState {  // the app's current selections
  GameMode mode = GameMode::grand_prix;
  int league = 0, track = 0, machine = 0;
  Difficulty difficulty = Difficulty::standard;
  int tickRateHz = 60;
  bool muted = false;
  bool satellaview = false;    // the loaded game is BS F-Zero Grand Prix 2
  bool otherRoms = false;      // there is another game to switch to
  int rival = 0;               // Satellaview practice: a machine, GHOST_RIVAL or kNoRival
};

class SnesMenu {
 public:
  enum class Screen { title, car, spec, select, rival, course };
  void reset() { screen_ = Screen::title, cursor_ = 0, yes_ = true; }
  Screen screen() const { return screen_; }
  bool showsTrack() const { return screen_ == Screen::title || screen_ == Screen::course; }
  void update(const SnesMenuInput& in, const SnesMenuState& s, std::vector<UiAction>& out);
  void draw(SnesCanvas& c, int ox, int oy, const FZeroRomData& rom, const SnesMenuState& s, double nowSec) const;

 private:
  Screen screen_ = Screen::title;
  int cursor_ = 0;  // title: 0 GP / 1 practice; car: slot; select: row
  bool yes_ = true;
};

// Shared with the HUD: the cartridge's menu tile sheet and its text helpers.
namespace snes {
inline constexpr size_t kMenuSheet = 0x76800;     // 3bpp, 256 tiles
inline constexpr size_t kMenuPalettes = 0x76100;  // 8 BG palettes of 16 colours
// The 8x16 menu font (A-Z), 8 px per character; other characters leave a gap.
void bigText(SnesCanvas& c, std::span<const uint8_t> rom, int x, int y, std::string_view s, const SnesPalette& p);
// The 8x8 menu font (A-Z).
void smallText(SnesCanvas& c, std::span<const uint8_t> rom, int x, int y, std::string_view s, const SnesPalette& p);
void menuTile(SnesCanvas& c, std::span<const uint8_t> rom, int x, int y, int tile, const SnesPalette& p,
              bool hflip = false, bool vflip = false);
SnesPalette menuPalette(std::span<const uint8_t> rom, int index);
}  // namespace snes

}  // namespace fnero::ui
