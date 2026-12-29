// The rails (engine/wall_collision.h) against recordings of the cartridge.
#include <doctest/doctest.h>

#include <array>
#include <cmath>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "engine/course.h"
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

PlayerInput input(int mask) {
  PlayerInput in;
  in.gas = mask & gas;
  in.brake = mask & brake;
  in.boost = mask & boost;
  in.left = mask & left;
  in.right = mask & right;
  in.bankLeft = mask & L;
  in.bankRight = mask & R;
  return in;
}

// Snes9x PAL, Mute City I unless stated. Each digest includes every tick,
// $B20, $D60, $BD0, $BE0, $B70.80, $B90.A0, $C9, $C8, $D20, $CC0 | ($D50 & 12), $CD0, $D5, $D7.
std::string frame(const RacerState& r) {
  return jsdigest::JsonArray()
      .num(r.speed).num(r.speedFrac).num(r.heading).num(r.moveAngle).num(r.x).num(r.y)
      .num(toInt32(r.energy) & 0xffff).num(r.invulnFrames).num(r.wallStunFrames).num(r.wallContact)
      .num(r.tileId).num(r.steerAccum & 0xffff).num(r.steerRamp)
      .str();
}

using Blocks = std::vector<std::pair<int, int>>;

// Practice with the rival disabled, one S-Jet, x=2160. The grid target
// stays at y=377 when a scenario sets a different starting position.
// Set $51 to the clock observed after selecting each machine in the menu.
std::string practice(int id, int angle, int speed, const Blocks& blocks, double y = 377, double energy = 2048) {
  RaceSession s = createRaceSession(rom(), 0, id, GameMode::practice, Difficulty::standard, 50, false);
  RacerState& p = *s.player;
  jsdigest::JsonArray frames;
  p.y = y;
  p.speed = speed;
  p.heading = angle;
  p.moveAngle = angle;
  p.energy = energy;
  p.boostCharges = 1;
  p.course.gridY = 377;
  p.course.clock = std::array<int, 4>{187, 225, 206, 244}[id];
  for (const auto& [duration, mask] : blocks) {
    const PlayerInput held = input(mask);
    for (int i = 0; i < duration; i++) {
      std::vector<RaceEvent> events;
      stepPlayerPhysics(p, held, rom(), *s.track, s.detonatedMines, events, 1.0 / 50);
      frames.raw(frame(p));
    }
  }
  return frames.str();
}

struct Scenario {
  const char* name;
  int angle, speed;
  Blocks blocks;
  double y, energy;
  std::array<const char*, 4> expected;
};

const std::vector<Scenario> scenarios = {
    {"north rail spin and recovery", 0, 0x8c0, {{240, gas}}, 377, 2048,
     {"a5c4897b10218f89", "d49fcfadfbd0bf60", "d57e48ebd3d4b469", "feac49210325544e"}},
    {"south rail", 0x6000, 0x810, {{65, gas}}, 377, 2048,
     {"9a5eaeef3ee0ffeb", "b8213d33a3c52ec9", "752c322af81b81d5", "69b0a90455abb848"}},
    {"shallow scrape", 0x2600, 0x860, {{55, gas}, {9, gas | right}, {21, gas}}, 377, 2048,
     {"0224eb385988b3ac", "8c4c722a5a9f5fcb", "d4ea7c76aa58b8a8", "a6b2bf8388e58955"}},
    {"coasting at the penalty threshold", 0x4800, 0x401, {{90, 0}}, 440, 2048,
     {"007d2d64d45ad3b3", "995948f8b7441351", "c919b99bdb0a99a9", "609597445b81f3e5"}},
    {"steering after a hit", 0x1000, 0x8c0, {{18, gas}, {12, gas | right}, {24, gas}}, 377, 2048,
     {"134e9ce32f76315d", "e9d1f515ce15290f", "50b8399c2ecda943", "502a813cd5b2d7de"}},
    {"braking", 0x5000, 0x8c0, {{12, gas}, {23, brake}, {15, gas}}, 377, 2048,
     {"948d1144bb272644", "465bd79b58989f29", "587f5dd0df391858", "0dffea6cf9f1dc3b"}},
    {"right drift", 0x3000, 0x850, {{28, gas | right}, {15, gas | left}, {170, gas}}, 377, 2048,
     {"b72c9ae4f126e5e1", "c8d8cf44b6aa7956", "37ecfb87c3912f69", "5bee160890f1d922"}},
    {"left drift", 0x3000, 0x820, {{35, gas | left}, {17, gas | right}, {20, gas}}, 377, 2048,
     {"0c4a294a48dd5999", "f002a8c9b545e13c", "11cc8c53065c0589", "6885e29a78828b18"}},
    {"low power", 0x5200, 0x83a, {{60, gas}}, 427, 500,
     {"77e231c88425800e", "4b9d145fa5aa892b", "08c412bb9b3745fe", "a629902f371fb4b5"}},
    {"boost", 0x1a00, 0x820, {{2, gas | boost}, {240, gas}}, 377, 2048,
     {"af8cc33155ad9f72", "b3aace8a90a6e61b", "cbf9fd4afb9ad524", "804329b101ba47e7"}},
    {"first bend", 0x3000, 0x850, {{750, gas}}, 377, 2048,
     {"93ed9d6ee19c816c", "5b2fca09ed17de7c", "9526c0c8eae528a4", "23158cf4ab2c4508"}},
    {"beyond the rail", 0x800, 0x250, {{22, gas}}, 261, 2048,
     {"d9818c07da8ce847", "4815fdc7db94ab9f", "25d5b9288bc15daf", "4be497d5290079fb"}},
    {"in reverse", 0x8000, 0x710, {{58, gas}}, 377, 2048,
     {"39021295d83a625c", "b810799bfd3d7d47", "2dadac230c5059b9", "21cc61da8634e955"}},
    {"near standstill", 0, 0x40, {{80, gas}}, 270, 2048,
     {"e31bb9ce3cb4a9cd", "4382712fc0ad9cc0", "07adfc08fea691c0", "a822f61f727bf170"}},
    {"repeated hits", 0x5400, 0x860, {{24, gas}, {32, gas | left}, {70, gas | right}, {90, gas}}, 377, 2048,
     {"18d3aa07ad633dbc", "1ee3f014b531c341", "d91a3e0099ea22fd", "78993e03192cc080"}},
    {"countersteering", 0x400, 0x8c0, {{50, gas | left}, {25, gas}, {28, gas | right}, {100, gas}}, 377, 2048,
     {"614be11eed0466fa", "8aa1a73a9042f26f", "1c1670a7db0b8b7e", "6e922ff67c850a79"}},
    {"return to the grid", 0xb400, 0x890, {{55, gas | right}, {28, gas | left}, {144, gas}}, 377, 2048,
     {"bb41e9c99fed69be", "d12edf8a7fe6df29", "85ecd94aedc73a73", "27436582afd91b2a"}},
    {"cornering", 0x3000, 0x8c0, {{330, gas}, {27, gas | right}, {200, gas}}, 377, 2048,
     {"6edd235e368692f3", "14602cc6bdc772dc", "8566ee9a4c0d9e24", "8b7f00874d87ae8d"}},
    {"negative spin", 0x5c00, 0x8c0, {{200, gas | left}}, 476, 2048,
     {"7110eb3eafe71705", "d1484d21f2487593", "c60a9d15fcdd7970", "30c1b51512ed219b"}},
    {"positive spin", 0x100, 0x8c0, {{200, gas | right}}, 255, 2048,
     {"1a2c5832cf25174c", "3d7fd1b9cd1be4cf", "30d7836fbcc51741", "6ebe0ae9527e641e"}},
};
}  // namespace

TEST_CASE("matches the first corner through the fatal impact without position overrides") {
  RaceSession s = createRaceSession(rom(), 0, 0, GameMode::grand_prix, Difficulty::beginner);
  const PlayerInput held = input(gas);
  RacerState& p = *s.player;
  jsdigest::JsonArray frames;
  while (!s.raceStarted) stepRaceSession(s, held);
  struct Hit {
    int speed;
    double moveAngle, energy;
    int invulnFrames, wallStunFrames, wallContact;
    std::optional<RaceEventType> type;
    bool operator==(const Hit&) const = default;
  };
  std::vector<Hit> hits;
  for (int tick = 1; tick <= 1089; tick++) {
    const std::vector<RaceEvent> events = stepRaceSession(s, held);
    frames.raw(frame(p));
    if (tick >= 481 && tick <= 486) {
      std::optional<RaceEventType> type;
      for (const RaceEvent& e : events) {
        if (e.type == RaceEventType::wall_slam || e.type == RaceEventType::rail_scrape) {
          type = e.type;
          break;
        }
      }
      hits.push_back({p.speed, p.moveAngle, p.energy, p.invulnFrames, p.wallStunFrames, p.wallContact, type});
    }
    if (p.exploded) {
      CHECK(tick == 1089);
      bool exploded = false;
      for (const RaceEvent& e : events) exploded = exploded || e.type == RaceEventType::machine_explode;
      CHECK(exploded);
    }
  }
  const std::vector<Hit> expected{
      {1907, 0x3000, 2043, 1, 0, 0x010, RaceEventType::rail_scrape},
      {1893, 0x3000, 2043, 0, 0, 0x010, std::nullopt},
      {1877, 0x6a00, 1947, 8, 4, 0x120, RaceEventType::wall_slam},
      {1861, 0x6700, 1947, 7, 4, 0x220, std::nullopt},
      {1845, 0x6500, 1947, 6, 4, 0x340, std::nullopt},
      {1825, 0x6500, 1947, 5, 3, 0x010, std::nullopt},
  };
  CHECK(hits == expected);
  CHECK(p.exploded);
  CHECK(jsdigest::digest16(frames.str()) == "564216ef7e2724e0");
}

TEST_CASE("matches a CPU scrape, reflection and four-tick lockout on the starting straight") {
  RaceSession s = createRaceSession(rom(), 0, 0, GameMode::grand_prix, Difficulty::beginner);
  const PlayerInput held = input(gas);
  RacerState& r = s.racers[0];
  jsdigest::JsonArray frames;
  while (!s.raceStarted) stepRaceSession(s, held);
  for (int i = 0; i < 100; i++) stepRaceSession(s, held);
  // Same WRAM edits on CPU slot 1 in the emulator at racing tick 100.
  r.y = 457;
  r.speed = 0x810;
  r.heading = 0x5800;
  r.moveAngle = 0x5800;
  for (int i = 0; i < 20; i++) {
    stepRaceSession(s, held);
    frames.raw(jsdigest::JsonArray()
                   .num(r.x).num(r.y).num(r.speed).num(r.heading).num(r.moveAngle).num(r.wallContact)
                   .num(r.wallStunFrames).num(r.speedFrac).num(r.tileId)
                   .str());
  }
  CHECK(jsdigest::digest16(frames.str()) == "1cbef8ec58bea39b");
}

TEST_CASE("matches PAL wall contact during every scenario") {
  int ticks = 0;
  for (const Scenario& sc : scenarios) {
    for (int id = 0; id < 4; id++) {
      CAPTURE(sc.name);
      CAPTURE(rom().machines[id].name);
      CHECK(jsdigest::digest16(practice(id, sc.angle, sc.speed, sc.blocks, sc.y, sc.energy)) == sc.expected[id]);
    }
    for (const auto& [duration, mask] : sc.blocks) ticks += 4 * duration;
  }
  MESSAGE("scenario ticks compared: " << ticks);
}

TEST_CASE("matches 90 recorded steering, braking and shoulder-button sequences per machine") {
  const std::array<const char*, 4> expected{"75beedee8e6c8d3c", "83fd9e5b9907787d", "b968d80d063d35b7",
                                            "0ec8bb8b10e97353"};
  const std::array<int, 14> keys{gas, gas, gas, gas, gas, gas, 0, brake, gas | right, gas | left,
                                 gas | left | L, gas | right | R, gas | L, gas | R};
  int ticks = 0;
  for (int id = 0; id < 4; id++) {
    uint32_t seed = 321;
    const auto next = [&](uint32_t n) {
      seed = seed * 1664525u + 1013904223u;
      return static_cast<int>((seed >> 8) % n);
    };
    jsdigest::Sha256 hash;
    for (int i = 0; i < 90; i++) {
      const int angle = next(0xc000), speed = 0x210 + next(0x700);
      Blocks blocks;
      for (int b = 0; b < 6; b++) {
        const int duration = 6 + next(12);
        const int key = keys[next(keys.size())];
        blocks.push_back({duration, key});
        ticks += duration;
      }
      hash.update(practice(id, angle, speed, blocks));
    }
    CHECK_MESSAGE(hash.hex().substr(0, 16) == expected[id], rom().machines[id].name);
  }
  MESSAGE("sequence ticks compared: " << ticks);
}

// 442 impacts recorded on the cartridge across all 15 courses. Starting
// at gate 3, sample both sides of every fifth main-route segment. Place
// Falcon eight pixels inside the outer rail and hold B for twelve ticks.
// Both simulations start each probe with an intact track and full power.
TEST_CASE("matches PAL rail impacts around every course") {
  const std::array<const char*, 15> courseDigests{
      "96c8a34780f34197", "8a1a01b43359b4a5", "6a31e0165a0d26c9", "24356b5750c0e443", "0a3717ac2fe5c19a",
      "fb2512fd67f48a84", "385bb744b7b28342", "90b8d0d92d6958ff", "e3384417e296cf52", "d9167d212e51c203",
      "3a4a545ead4d4616", "44ae97781af8d9e1", "a03b01c403652a90", "ee197c1f60a3f1bf", "43d4017a512d6c82",
  };
  int impacts = 0;
  for (const TrackMetadata& meta : rom().trackList) {
    const int index = meta.index;
    CAPTURE(meta.name);
    const DecodedTrack& track = rom().decodeTrack(index);
    const auto& points = track.checkpoints;
    const int n = static_cast<int>(points.size());
    const PlayerInput held = input(gas);
    jsdigest::JsonArray frames;
    for (int gate = 3; gate < n - 2; gate += 5) {
      const Checkpoint& a = points[gate - 1];
      const Checkpoint& b = points[gate];
      if ((a.flags | b.flags) & 0x20) continue;
      const int dx = b.x - a.x, dy = b.y - a.y;
      const double len = jsHypot(dx, dy);
      const int angle = courseHeading(rom(), dx, dy);
      for (const int side : {-1, 1}) {
        const auto position = [&](int d) {
          return std::pair<double, double>{std::floor((a.x + b.x) / 2.0 - d * dy / len * side),
                                           std::floor((a.y + b.y) / 2.0 + d * dx / len * side)};
        };
        bool inner = false;
        for (int d = 0; d < 190; d++) {
          const auto [px, py] = position(d);
          // Outside the map every comparison is false.
          const int64_t key = int64_t(toInt32(py) >> 3) * 1024 + (toInt32(px) >> 3);
          const double tile = key >= 0 && key < int64_t(track.tiles.size()) ? track.tiles[key]
                                                                             : std::numeric_limits<double>::quiet_NaN();
          if (tile < 0x69) inner = true;
          if (!inner || tile < 0x69 || tile >= 0x82) continue;
          RaceSession s = createRaceSession(rom(), index, 0, GameMode::grand_prix, Difficulty::beginner);
          RacerState& p = *s.player;
          const auto [x, y] = position(d - 8);
          const int heading = ((angle + side * 35 + 192) % 192) << 8;
          p.x = x;
          p.y = y;
          p.heading = heading;
          p.moveAngle = heading;
          p.speed = 0x830;
          p.throttleHeld = true;
          p.checkpointIndex = gate - 1;
          p.lastPassedHalfway = gate > n / 2.0;
          p.course.gate = gate;
          p.course.fieldAngle = angle;
          p.course.nearStart = false;
          p.course.aim = courseHeading(rom(), b.x - static_cast<int>(x), b.y - static_cast<int>(y));
          for (int tick = 0; tick < 12; tick++) {
            std::vector<RaceEvent> events;
            stepPlayerPhysics(p, held, rom(), track, s.detonatedMines, events, 1.0 / 50);
            frames.raw(frame(p));
          }
          impacts++;
          break;
        }
      }
    }
    CHECK(jsdigest::digest16(frames.str()) == courseDigests[index]);
  }
  MESSAGE("rail impacts compared: " << impacts);
}
