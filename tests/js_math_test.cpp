// JS-exact trig (rom/js_math.cpp) against values produced by Node, and the hull-contact golden
// from the final review (codex finding 6) where libm sin made the C++ simulation diverge.
#include <doctest/doctest.h>

#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <numbers>
#include <string>

#include "engine/fzero_race.h"
#include "js_math_golden.h"
#include "rom/fzero_rom_parser.h"
#include "rom/js_math.h"
#include "test_rom.h"

using namespace fnero;

namespace {
uint64_t bits(double v) { return std::bit_cast<uint64_t>(v); }

uint64_t hexAt(const char* row, int field) {
  return std::stoull(std::string(row + field * 16, 16), nullptr, 16);
}

const FZeroRomData& rom() {
  static const FZeroRomData data = parseFZeroRom(testRomBytes());
  return data;
}
}  // namespace

// The golden rows were generated once from Node with the same input formulas, by
// tests/golden/trig_golden.mjs (`node tests/golden/trig_golden.mjs > tests/js_math_golden.h`
// from the repo root, Node v26.15.1, darwin arm64):
//   x  = [i * (2 * Math.PI / N), (i - 1536) * 0.000390625 * 3.7,
//         (i - 1536) * 1234.56789, (i - 1536) * 98765432.1][i % 4]
//   ay = (i % 97 - 48) * 0.37 + (i % 3) * 0.001,  ax = (i % 89 - 44) * 0.53
//   row = hex(Math.sin(x)) + hex(Math.cos(x)) + hex(Math.atan2(ay, ax))
// The inputs cover the kernel path (|x| < pi/4), the medium and large (__kernel_rem_pio2)
// argument reductions, and atan2 in all four quadrants plus the axes.
TEST_CASE("jsSin, jsCos and jsAtan2 match V8 bit for bit") {
  constexpr int N = JS_TRIG_GOLDEN_COUNT;
  int sinBad = 0, cosBad = 0, atanBad = 0;
  for (int i = 0; i < N; i++) {
    const int k = i % 4;
    const double x = k == 0   ? i * (2 * std::numbers::pi / N)
                     : k == 1 ? (i - 1536) * 0.000390625 * 3.7
                     : k == 2 ? (i - 1536) * 1234.56789
                              : (i - 1536) * 98765432.1;
    const double ay = (i % 97 - 48) * 0.37 + (i % 3) * 0.001, ax = (i % 89 - 44) * 0.53;
    const char* row = JS_TRIG_GOLDEN[i];
    if (bits(jsSin(x)) != hexAt(row, 0)) sinBad++;
    if (bits(jsCos(x)) != hexAt(row, 1)) cosBad++;
    if (bits(jsAtan2(ay, ax)) != hexAt(row, 2)) atanBad++;
  }
  CHECK(sinBad == 0);
  CHECK(cosBad == 0);
  CHECK(atanBad == 0);
}

TEST_CASE("jsSin, jsCos and jsAtan2 keep the ECMAScript special cases") {
  const double inf = std::numeric_limits<double>::infinity();
  CHECK(std::isnan(jsSin(inf)));
  CHECK(std::isnan(jsCos(-inf)));
  CHECK(std::isnan(jsSin(std::nan(""))));
  CHECK(bits(jsSin(-0.0)) == bits(-0.0));
  CHECK(jsCos(0.0) == 1.0);
  CHECK(bits(jsAtan2(-0.0, 1.0)) == bits(-0.0));
  CHECK(jsAtan2(0.0, -1.0) == std::numbers::pi);
  CHECK(jsAtan2(1.0, 0.0) == std::numbers::pi / 2);
  CHECK(jsAtan2(inf, inf) == std::numbers::pi / 4);
  CHECK(std::isnan(jsAtan2(std::nan(""), 1.0)));
  // Codex finding 6: Apple's libm sin differs from V8 in the last ulp here.
  CHECK(bits(jsSin(5.660261275565692)) == bits(-0.5834124795710705));
}

// Codex finding 6 (final review): Mute City I, Blue Falcon, Practice, Standard, 50 Hz with the
// rival. The Falcon stays at (2160, 377), the Fox goes to (2169, 387) and only the player's
// heading changes, to 44279. Expected values produced once by the original TS engine (since removed):
// createRaceSession(rom, 0, 0, 'practice', 'standard', 50, true), the positions and heading above,
// then resolveCarCollisionsForTest, with the doubles printed as hex. With std::sin the C++ result was 371.07495846528491 / 392.92504153471509.
TEST_CASE("hull contact at heading 44279 matches the TS engine bit for bit") {
  RaceSession s = createRaceSession(rom(), 0, 0, GameMode::practice, Difficulty::standard, 50, true);
  RacerState& p = s.racers[0];
  RacerState& rival = s.racers[1];
  p.x = 2160;
  p.y = 377;
  rival.x = 2169;
  rival.y = 387;
  p.heading = 44279;
  const std::vector<RaceEvent> events = resolveCarCollisionsForTest(s);
  REQUIRE(events.size() == 1);
  CHECK(events[0].type == RaceEventType::car_bump);
  CHECK(bits(p.x) == 0x40a0d77cd9deca2cull);      // 2155.7438497182648
  CHECK(bits(p.y) == 0x4077313307a5cf40ull);      // 371.074958465284
  CHECK(bits(rival.x) == 0x40a0fa83262135d4ull);  // 2173.2561502817352
  CHECK(bits(rival.y) == 0x40788eccf85a30c0ull);  // 392.925041534716
  CHECK(p.energy == 2024);
  CHECK(rival.energy == 2048);
}
