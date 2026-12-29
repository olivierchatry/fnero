#include <algorithm>
#include <cstdlib>
#include <doctest/doctest.h>
#include "js_digest.h"
#include "rom/fzero_rom_parser.h"
#include "test_rom.h"

using namespace fnero;

namespace {
const FZeroRomData& rom() {
  static const FZeroRomData data = parseFZeroRom(testRomBytes());
  return data;
}
}

TEST_CASE("parses ROM header and metadata accurately") {
  CHECK(rom().isPal == true);
  CHECK(rom().checksum == 0xc2fc);
  CHECK(rom().trackList.size() == 15);
}

TEST_CASE("extracts exact 4-machine physics parameters from ROM tables") {
  REQUIRE(rom().machines.size() == 4);
  const auto& falcon = rom().machines[0];
  const auto& goose = rom().machines[1];
  const auto& fox = rom().machines[2];
  const auto& stingray = rom().machines[3];

  CHECK(falcon.name == "BLUE FALCON");
  CHECK(falcon.topSpeed == 0x08c0);
  CHECK(falcon.gripNormal == 0x19);
  CHECK(falcon.pitRechargeRate == 4);

  CHECK(goose.name == "WILD GOOSE");
  CHECK(goose.topSpeed == 0x08d0);
  CHECK(goose.damageRailScrape == 3);  // toughest body
  CHECK(goose.pitRechargeRate == 2);

  CHECK(fox.name == "GOLDEN FOX");
  CHECK(fox.topSpeed == 0x0880);
  CHECK(fox.accelCurve[0] == 0x60);  // explosive acceleration
  CHECK(fox.pitRechargeRate == 8);   // fastest recharge

  CHECK(stingray.name == "FIRE STINGRAY");
  CHECK(stingray.topSpeed == 0x0900);   // highest top speed
  CHECK(stingray.gripNormal == 0x23);   // best grip
  CHECK(stingray.coastDecel == 2);      // lowest drag
}

TEST_CASE("extracts exact 192-step circle trig LUTs") {
  // 0x00 = North (0, -128), 0x30 = East (+128, 0), 0x60 = South (0, +128), 0x90 = West (-128, 0)
  CHECK(rom().trigSin[0x00] == 0);
  CHECK(rom().trigCos[0x00] == -128);
  CHECK(rom().trigSin[0x30] == 128);
  CHECK(rom().trigCos[0x30] == 0);
  CHECK(rom().trigSin[0x60] == 0);
  CHECK(rom().trigCos[0x60] == 128);
  CHECK(rom().trigSin[0x90] == -128);
  CHECK(rom().trigCos[0x90] == 0);
}

TEST_CASE("decodes all 15 tracks with valid closed checkpoint loops and road at start line") {
  for (int t = 0; t < 15; t++) {
    CAPTURE(t);
    const DecodedTrack& track = rom().decodeTrack(t);
    REQUIRE(track.checkpoints.size() >= 50);

    // Verify start/end loop closes cleanly (within 16 px)
    const Checkpoint& last = track.checkpoints.back();
    CHECK(std::abs(last.x - track.startX) <= 16);
    CHECK(std::abs(last.y - track.startY) <= 16);

    // Verify start position sits directly on drivable road surface
    const int tx = track.startX >> 3;
    const int ty = track.startY >> 3;
    CHECK(classifyTile(track.tiles[ty * 1024 + tx]) == SurfaceType::road);
  }
}

TEST_CASE("initializes the writable rows across the Mute City III minefield") {
  const DecodedTrack& track = rom().decodeTrack(10);
  CHECK(std::count_if(track.tiles.begin(), track.tiles.end(), [](uint8_t t) { return classifyTile(t) == SurfaceType::mine; }) == 112);
  CHECK(classifyTile(track.tiles[(2256 >> 3) * 1024 + (2800 >> 3)]) == SurfaceType::road);
}

TEST_CASE("both race panoramas match the PAL Mode 1 maps and characters in Snes9x VRAM") {
  // Hash the unscrolled palette indices, including the last half-page of BG1.
  // References come from VRAM byte offsets $F100 and $E2C0, with tiles at $C000.
  constexpr const char* expected[9][2] = {
      {"a5709270fff67a4b", "d65f4e1d8dc7476f"}, {"61b77b3322c2d75d", "b8ade2616449e479"},
      {"5bf2e1713158659f", "3e6c4eaa251bbe81"}, {"693d7564c4791369", "71644cacccebda69"},
      {"35f4c6c69d8ace19", "f9c8d7cf33c19c13"}, {"a5709270fff67a4b", "f9c8d7cf33c19c13"},
      {"21234f83954f140e", "ae7f8899c0963f5d"}, {"771320ee038700a0", "94bf22782c13e78d"},
      {"771320ee038700a0", "94bf22782c13e78d"}};
  auto digest = [](std::span<const uint8_t> pixels) {
    return jsdigest::digest16({reinterpret_cast<const char*>(pixels.data()), pixels.size()});
  };
  for (int i = 0; i < 15; ++i) {
    const auto& track = rom().decodeTrack(i);
    CAPTURE(track.meta.name);
    REQUIRE(track.backdrop);
    CHECK(digest(track.backdrop->front) == expected[track.meta.venueId][0]);
    CHECK(digest(track.backdrop->back) == expected[track.meta.venueId][1]);
  }
}

TEST_CASE("an incomplete backdrop stream leaves the track playable without a panorama") {
  auto bytes = testRomBytes();
  bytes[0x78000 + 0x4e00] = 0xfc;  // Mute City BG1 ends before the first tile
  const auto data = parseFZeroRom(bytes);
  CHECK_FALSE(data.decodeTrack(0).backdrop);
  CHECK(data.decodeTrack(1).backdrop);
}

TEST_CASE("distinguishes Mute City I/II/III, Sand Ocean vs Silence, and White Land I vs II") {
  const auto& mc1 = rom().decodeTrack(0);
  const auto& mc2 = rom().decodeTrack(5);
  const auto& mc3 = rom().decodeTrack(10);
  CHECK(mc2.checkpoints.size() > mc1.checkpoints.size());
  // Mute City I/II/III have distinct track palettes
  CHECK(mc1.meta.paletteIndex != mc2.meta.paletteIndex);
  CHECK(mc2.meta.paletteIndex != mc3.meta.paletteIndex);

  const auto& sand = rom().decodeTrack(2);
  const auto& silence = rom().decodeTrack(4);
  CHECK(sand.startX != silence.startX);
  CHECK(sand.startY != silence.startY);

  const auto& wl1 = rom().decodeTrack(8);
  const auto& wl2 = rom().decodeTrack(9);
  CHECK(wl1.startX != wl2.startX);
}
