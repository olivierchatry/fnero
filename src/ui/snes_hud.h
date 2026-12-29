#pragma once
// The cartridge's race HUD, drawn from its graphics: score, RANK and SAFE at the top left, POWER bar
// and SPEED km/h at the top right, the race time under them, the course outline at the bottom left,
// spare machines and S-jet reserves at the bottom right, and the READY / GO!! signs.
//
// Contract:
// - Positions are the cartridge's (Snes9x captures of the European ROM), on its 256x224 screen.
//   Left-hand items keep their distance from the left edge of the canvas, right-hand items from the
//   right edge, so a wide window spreads the HUD to its corners like a 4:3 screen.
// - Every glyph and colour is read from the loaded ROM. The course outline is drawn from the
//   decoded checkpoints (the cartridge builds its own from data we do not decode).
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "engine/fzero_race.h"
#include "rom/fzero_rom_parser.h"
#include "ui/snes_gfx.h"

namespace fnero::ui {

struct SnesHudView {
  int score = 0;
  int rank = 1;
  int safeCutoff = 0;  // 3, 5, 7, 10 or 15; 0 hides SAFE (practice)
  double energy = 1;   // 0..1
  int speedKmh = 0;
  double raceTimeSec = 0;
  int spares = -1;  // -1 hides the spare machines
  int machine = 0;
  int boostCharges = 0;
  double recordSec = 0;  // Satellaview practice: the best race or the ghost's, in place of score and rank
  std::string banner;  // announcements in the menu font; READY and GO!! come from the session
};

void drawSnesHud(SnesCanvas& c, const FZeroRomData& rom, const SnesHudView& v, const RaceSession& session);

// The race sprite font, 8x16: A-H K-P R-W Y, digits, ' " ( ) ? . - ! and ^ for the small cutoff triangle.
// The cartridge has no J Q X Z - or !: those are drawn in its style (snes_hud.cpp kExtraGlyphs).
void raceText(SnesCanvas& c, std::span<const uint8_t> rom, int x, int y, std::string_view s, const SnesPalette& p);

// BS F-Zero Grand Prix 2's COURSE SELECT, over the course: its name, and its outline at the bottom left.
void drawSnesCourseSelect(SnesCanvas& c, const FZeroRomData& rom, int track, double nowSec);

// The pause question: GIVE UP ? with YES / NO, the brackets blinking round the choice.
void drawSnesPause(SnesCanvas& c, const FZeroRomData& rom, bool yes, double nowSec);

// After the race, as the cartridge: YOU LOST on black when the machine is out, the lap / rank table
// (over the race when finished, on black otherwise), then TRY AGAIN / END GAME.
struct SnesResultView {
  enum class Screen { lost, table, choice } screen = Screen::table;
  enum class End { finished, rankedOut, gaveUp, destroyed } end = End::finished;
  std::vector<double> lapTimes;
  std::vector<int32_t> lapRanks;
  int cutoff = 0;  // the SAFE rank missed on the last lap, shown as (^n)
  double total = 0;
  int finalRank = 1;
  int rowsShown = 5;  // the table fills in a lap at a time
  bool tryAgain = true;
  bool gameOver = false;  // no spare machine left
  int score = 0, spares = -1, machine = 0;
};
void drawSnesResult(SnesCanvas& c, const FZeroRomData& rom, const SnesResultView& v, double nowSec);

}  // namespace fnero::ui
