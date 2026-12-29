// The player's machine, frame by frame against Snes9x recordings.
#include <doctest/doctest.h>

#include <array>
#include <string>
#include <utility>
#include <vector>

#include "engine/fzero_physics.h"
#include "engine/fzero_race.h"
#include "js_digest.h"
#include "rom/fzero_rom_parser.h"
#include "test_rom.h"

using namespace fnero;

namespace {
const FZeroRomData& rom() {
  static const FZeroRomData data = parseFZeroRom(testRomBytes());
  return data;
}

constexpr int gas = 1, left = 64, right = 128, boost = 256, brake = 512, L = 1024, R = 2048;

// Recorded from the European cartridge in Snes9x. Start each sequence in
// Mute City I practice, disable the rival ($0B02), face east, give one boost.
// Reset position to (2160,377) before each frame to keep the surface constant,
// except in the continuous run. Each block is a duration and libretro joypad mask.
// Each digest covers every frame of one machine (Falcon, Goose, Fox, Stingray).
struct Trace {
  std::string name;
  int speed;
  std::vector<std::pair<int, int>> blocks;
  std::array<const char*, 4> expected;
};

const std::vector<Trace> traces = {
    {"continuous", 0, {{88, gas}, {5, gas | right}, {9, gas}, {5, gas | left}, {18, gas},
      {6, gas | left}, {8, gas}, {6, gas | right}, {8, gas}},
     {"fe47416a98c57208", "224e4f842a3208e6", "517527de124de15c", "db081bb5862c3db6"}},
    {"acceleration", 0, {{2250, gas}},
     {"92e7553cc454d7a7", "a00752d0e7405705", "a2858931e9e2bc7b", "8a710b70681420ed"}},
    {"right", 0x850, {{23, gas | right}, {12, gas}, {9, 0}, {12, gas | left}, {16, gas}},
     {"71b2e341fc5ee6a8", "5b15c1b3114cca2c", "31752e2a8d4f461c", "3713c31764963c6e"}},
    {"left", 0x700, {{16, gas | left}, {10, gas}, {15, gas | right}, {16, gas}},
     {"04f3e7586a7c6947", "821887ee9abc97b5", "ab29f0030a80c3b1", "62559737c5d77ff1"}},
    {"coast and brake", 0x800, {{30, 0}, {18, brake}, {15, gas}, {15, 2}, {12, 0}},
     {"664b844edb93c25c", "6747ad56533283e1", "01fbcf3dd50e932b", "d5bd0dce233136b6"}},
    {"strafe", 0x820, {{18, gas | L}, {15, gas}, {18, gas | R}, {10, gas}},
     {"a61bc9839ee1430e", "f613561d842d3a0b", "8ee660041f5127bb", "fc1ceac7d2df1462"}},
    {"boost", 0x800, {{8, gas | boost}, {50, gas}},
     {"e74d035d39820a14", "f3b21d24ffe323e4", "1e96b63eecff0f30", "44d2e72604890e94"}},
    {"bank and release", 0x820, {{12, gas | right | R}, {25, gas | right}, {20, gas}, {20, gas | left}},
     {"aeb0f801d4fd060b", "13e029d1d7bdbca8", "ebfdd0606f7ef26d", "d02f0457a15f008c"}},
    {"steering reversal", 0x660, {{10, gas | right}, {13, gas | left}, {12, gas}, {6, left}, {6, 0}, {9, left}},
     {"bd53d01f2f77c99d", "cd2949599ddb44c0", "2e25dd1a5a9350ef", "4358335a3dec4461"}},
};
}  // namespace

TEST_CASE("matches the PAL recordings for every machine") {
  int totalFrames = 0;
  for (const Trace& trace : traces) {
    for (int id = 0; id < 4; id++) {
      CAPTURE(trace.name);
      CAPTURE(id);
      RaceSession s = createRaceSession(rom(), 0, id, GameMode::practice, Difficulty::standard, 50, false);
      RacerState& p = *s.player;
      p.speed = trace.speed;
      p.heading = p.moveAngle = 0x3000;
      p.boostCharges = 1;
      jsdigest::JsonArray frames;
      int count = 0;
      for (const auto& [duration, mask] : trace.blocks) {
        PlayerInput input;
        input.gas = mask & gas;
        input.brake = mask & (brake | 2);
        input.boost = mask & boost;
        input.left = mask & left;
        input.right = mask & right;
        input.bankLeft = mask & L;
        input.bankRight = mask & R;
        for (int f = 0; f < duration; f++) {
          if (trace.name != "continuous" || !count) {
            p.x = 2160;
            p.y = 377;
          }
          std::vector<RaceEvent> events;
          stepPlayerPhysics(p, input, rom(), *s.track, s.detonatedMines, events, 1.0 / 50);
          // WRAM $0B20, $0D60, $0BD0, $0BE0, $0B70.80, $0B90.A0, $D5, $D7.
          frames.raw(jsdigest::JsonArray()
                         .num(p.speed).num(p.speedFrac).num(p.heading).num(p.moveAngle)
                         .num(p.x).num(p.y).num(p.steerAccum & 0xffff).num(p.steerRamp)
                         .str());
          count++;
        }
      }
      totalFrames += count;
      CHECK(jsdigest::digest16(frames.str()) == trace.expected[id]);
    }
  }
  MESSAGE("compared frames: " << totalFrames);
}
