#include "rom/fzero_rom_parser.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <stdexcept>

namespace fnero {
namespace {

struct MachineInfo {
  const char *name, *pilot, *number, *body, *boost, *grip;
};

constexpr MachineInfo MACHINE_INFO[4] = {
    {"BLUE FALCON", "CAPTAIN FALCON", "07", "B", "C", "B"},
    {"WILD GOOSE", "PICO", "06", "A", "B", "C"},
    {"GOLDEN FOX", "DR. STEWART", "03", "D", "A", "D"},
    {"FIRE STINGRAY", "SAMURAI GOROH", "05", "B", "D", "A"},
};
// The Satellaview game names no pilots and grades nothing.
constexpr MachineInfo BS_MACHINE_INFO[4] = {
    {"BLUE THUNDER", "", "", "", "", ""},
    {"GREEN AMAZONE", "", "", "", "", ""},
    {"LUNA BOMBER", "", "", "", "", ""},
    {"FIRE SCORPION", "", "", "", "", ""},
};

using Rom = std::span<const uint8_t>;

size_t snesToPc(int32_t bank, int32_t addr) {
  return static_cast<size_t>((bank & 0x7f) * 0x8000 + (addr - 0x8000));
}

int32_t byteAt(Rom rom, size_t pc) {
  if (pc >= rom.size()) throw std::runtime_error("F-Zero ROM read out of range");
  return rom[pc];
}

int32_t readU8(Rom rom, int32_t bank, int32_t addr) { return byteAt(rom, snesToPc(bank, addr)); }

int32_t readS8(Rom rom, int32_t bank, int32_t addr) {
  const int32_t v = readU8(rom, bank, addr);
  return v >= 128 ? v - 256 : v;
}

int32_t readU16(Rom rom, int32_t bank, int32_t addr) {
  const size_t pc = snesToPc(bank, addr);
  return byteAt(rom, pc) | (byteAt(rom, pc + 1) << 8);
}

int32_t readS16(Rom rom, int32_t bank, int32_t addr) {
  const int32_t v = readU16(rom, bank, addr);
  return v >= 0x8000 ? v - 0x10000 : v;
}

std::string readTitle(Rom rom) {
  std::string title(rom.begin() + 0x7fc0, rom.begin() + 0x7fd5);
  const char* space = " \t\n\v\f\r\xa0";
  const size_t first = title.find_first_not_of(space);
  if (first == std::string::npos) return {};
  return title.substr(first, title.find_last_not_of(space) - first + 1);
}

// BS F-Zero Grand Prix 2, by its course list at $02:E000. Some dumps have a blank title or the
// region byte of a PAL cartridge.
constexpr size_t BS_COURSES = 0x16000, BS_DESCRIPTORS = 0x1602c;
bool isSatellaview(Rom rom) {
  constexpr uint8_t pointers[10] = {0x8d, 0xe7, 0x0f, 0xe6, 0x42, 0xe0, 0xc8, 0xe3, 0x1a, 0xe2};
  constexpr uint8_t descriptors[5] = {0xc7, 0xe0, 0xc6, 0xe1, 0xe3};
  return std::equal(std::begin(pointers), std::end(pointers), rom.begin() + BS_COURSES) &&
         std::equal(std::begin(descriptors), std::end(descriptors), rom.begin() + BS_DESCRIPTORS);
}

// It runs the same program assembled at other addresses. Copy its tables to where the European
// cartridge has them, so that every reader of rawRom knows one layout.
void relocateTables(std::vector<uint8_t>& rom) {
  struct Table {
    size_t eu, bs, length;
  };
  constexpr Table tables[] = {
      {0x0125e, 0x00fff, 4},      // $00:925E gravity
      {0x01e61, 0x01c02, 16},     // $00:9E61 mine kick
      {0x02379, 0x0211a, 16},     // $00:A379 crater
      {0x0244e, 0x021ef, 0x3d},   // $00:A44E venue tiles, palettes, banks
      {0x0319b, 0x02fae, 36},     // $00:B19B backdrops
      {0x05918, 0x05800, 0x38},   // $00:D918 rival engine
      {0x05ec9, 0x05df3, 5},      // $00:DEC9 traffic
      {0x05fbb, 0x05ee5, 8},
      {0x06132, 0x0605c, 8},
      {0x0658d, 0x064b7, 0x20},   // $00:E58D CPU lines
      {0x068af, 0x067d9, 0x20},   // $00:E8AF course headings
      {0x07a7f, 0x0799e, 0x70},   // $00:FA7F machines
      {0x149ab, 0x14421, 0x10b},  // $02:C9AB steering, throttle, brakes
      {0x17b20, 0x16910, 0xe7},   // $02:FB20 CPU speeds
      {0x19e68, 0x19d12, 15},     // $03:9E68 music
      {0x6693e, 0x668fa, 0x2c2},  // $0C:E93E course variants
  };
  const std::vector<uint8_t> from = rom;
  for (const Table& t : tables) std::copy_n(from.begin() + t.bs, t.length, rom.begin() + t.eu);
}

// $17:FEFC onwards in each pair of banks from $10: time in BCD and the machine, after the run itself.
}  // namespace

GhostRun readGhostRun(Rom records, Rom meta) {
  if (meta.size() < 4) throw std::runtime_error("F-Zero ghost run too short");
  const auto word = [&](size_t pc) { return static_cast<uint16_t>(records[pc] | (records[pc + 1] << 8)); };
  const auto bcd = [](uint8_t v) { return (v >> 4) * 10 + (v & 15); };
  GhostRun g;
  for (size_t pc = 0; pc + 8 <= records.size() && word(pc); pc += 8) {
    const GhostRun::Record r{word(pc), word(pc + 2), word(pc + 4), word(pc + 6)};
    if (r.x >= 8192 || r.y >= 4096 || r.heading >= 0xc000) throw std::runtime_error("F-Zero ghost run out of range");
    g.records.push_back(r);
  }
  g.timeSec = bcd(meta[0] & 0x7f) * 60 + bcd(meta[1]) + bcd(meta[2]) / 100.0;
  g.machine = meta[3];
  if (g.machine > 3) throw std::runtime_error("F-Zero ghost run out of range");
  return g;
}

namespace {

std::array<GhostRun, 5> readGhosts(Rom rom) {
  std::array<GhostRun, 5> ghosts;
  for (size_t t = 0; t < ghosts.size(); t++) {
    const size_t start = 0x80000 + t * 0x10000, meta = start + 0xfefc;
    if (rom.size() < meta + 4) break;
    ghosts[t] = readGhostRun(rom.subspan(start, meta - start), rom.subspan(meta, 4));
  }
  return ghosts;
}

// Strip optional 512-byte SMC copier header and validate SNES F-Zero LoROM.
// C++ only (ROM hardening): a SNES ROM is a whole number of 32 KB banks, optionally behind a
// 512-byte copier header, and F-Zero needs 512 KB; anything above MAX_ROM_FILE_BYTES is refused
// (the TS accepted any size >= 512 KB and only stripped the header from exactly 512.5 KB).
Rom normalizeRom(Rom input) {
  Rom rom = input;
  if (!isPlausibleRomFileSize(input.size())) {
    throw std::runtime_error("Invalid F-Zero ROM size: " + std::to_string(input.size()) +
                             " bytes (expected 524288 bytes)");
  }
  if (rom.size() % 0x8000 == 512) rom = rom.subspan(512);
  if (isSatellaview(rom)) return rom;
  const std::string title = readTitle(rom);
  std::string upper = title;
  for (char& c : upper)
    if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
  if (upper.find("F-ZERO") == std::string::npos) {
    throw std::runtime_error("Not an F-Zero SNES ROM (header title: \"" + title + "\")");
  }
  return rom;
}

void decompressMode7Tiles(Rom rom, int32_t bank, int32_t addr, int32_t tileCount,
                          std::vector<uint8_t>& dest, int32_t destTileOffset) {
  size_t pc = snesToPc(bank, addr);
  for (int32_t t = 0; t < tileCount; t++) {
    const int32_t palPrefix = byteAt(rom, pc++);
    const size_t outBase = static_cast<size_t>(destTileOffset + t) * 64;
    for (int32_t i = 0; i < 32; i++) {
      const int32_t b = byteAt(rom, pc++);
      dest[outBase + i * 2] = static_cast<uint8_t>(((b >> 4) & 0x0f) | palPrefix);
      dest[outBase + i * 2 + 1] = static_cast<uint8_t>((b & 0x0f) | palPrefix);
    }
  }
}

// $00:A48A loads shared 4bpp characters at $0F:E000. $03:9806 expands the
// two map streams into stacked 256 x 56 pages. $00:A60A scrolls through
// 896 / 768 pixels per revolution. Stitch the pages together horizontally.
bool decodeBackdropLayer(Rom rom, int pointer, std::span<uint8_t> pixels) {
  const size_t tiles = snesToPc(0x0f, 0xe000);
  size_t pc = snesToPc(0x0f, 0x8000) + readU16(rom, 0x00, pointer);
  const size_t width = pixels.size() / RaceBackdrop::height;
  constexpr int pageRows = RaceBackdrop::height / 8;
  const size_t tileCount = ((width + 255) / 256) * 32 * pageRows;
  size_t slot = 0;
  while (pc < tiles) {
    const uint8_t cmd = rom[pc++];
    if (cmd == 0xfc) return slot == tileCount;
    const int mode = cmd & 3;
    if (mode == 3) {  // Run of the blank character cleared by the loader.
      slot += (cmd >> 2) + 1;
      if (slot > tileCount) return false;
      continue;
    }
    if (pc >= tiles || (mode == 2 && pc + 1 >= tiles)) return false;
    const size_t tile = tiles + 32 * rom[pc++];
    const int count = mode == 0 ? 1 : mode == 1 ? ((cmd >> 3) & 7) + 1 : rom[pc++] + 1;
    if (slot + count > tileCount) return false;
    const int palette = (cmd & 4) ? 112 : 96;
    for (int i = 0; i < count; ++i, ++slot) {
      const size_t x0 = (slot / (32 * pageRows)) * 256 + (slot % 32) * 8;
      if (x0 >= width) continue;  // BG1's fourth page ends with 128 pixels of wraparound.
      const size_t y0 = (slot / 32 % pageRows) * 8;
      for (int y = 0; y < 8; ++y) {
        const size_t row = tile + 2 * ((cmd & 0x80) ? 7 - y : y);
        for (int x = 0; x < 8; ++x) {
          const int bit = (cmd & 0x40) ? x : 7 - x;
          const int c = ((rom[row] >> bit) & 1) | (((rom[row + 1] >> bit) & 1) << 1) |
                        (((rom[row + 16] >> bit) & 1) << 2) | (((rom[row + 17] >> bit) & 1) << 3);
          if (c) pixels[(y0 + y) * width + x0 + x] = uint8_t(palette + c);
        }
      }
    }
  }
  return false;
}

}  // namespace

bool isPlausibleRomFileSize(uintmax_t bytes) {
  return bytes >= 524288 && bytes <= MAX_ROM_FILE_BYTES && (bytes % 0x8000 == 0 || bytes % 0x8000 == 512);
}

std::vector<uint8_t> readRomFile(const std::string& path) {
  std::ifstream file(path, std::ios::binary | std::ios::ate);
  if (!file) throw std::runtime_error("Cannot open ROM file: " + path);
  const std::streamoff size = file.tellg();
  if (size < 0) throw std::runtime_error("Cannot read ROM file: " + path);
  if (!isPlausibleRomFileSize(static_cast<uintmax_t>(size))) {
    throw std::runtime_error("Not an F-Zero SNES ROM (" + std::to_string(size) + " bytes): " + path);
  }
  std::vector<uint8_t> bytes(static_cast<size_t>(size));
  file.seekg(0);
  file.read(reinterpret_cast<char*>(bytes.data()), size);
  if (file.gcount() != size) throw std::runtime_error("Cannot read ROM file: " + path);
  return bytes;
}

SurfaceType classifyTile(int32_t tileId) {
  if (tileId < 0x69) return SurfaceType::rail_inner;
  if (tileId == 0x69) return SurfaceType::rail_outer;
  if (tileId < 0x82) return SurfaceType::rail_outer;
  if (tileId < 0x9c) return SurfaceType::road;
  if (tileId == 0x9c) return SurfaceType::magnet_right;
  if (tileId == 0x9e || tileId == 0xa1 || tileId == 0xa2) return SurfaceType::rail_inner;
  if (tileId == 0xa0) return SurfaceType::magnet_left;
  if (tileId == 0xa5) return SurfaceType::rail_outer;
  if (tileId == 0xa6) return SurfaceType::drop_void;
  if (tileId < 0xb0) return SurfaceType::rough;
  if (tileId < 0xb9) return SurfaceType::slip;
  if (tileId == 0xb9) return SurfaceType::pit;
  if (tileId < 0xc0) return SurfaceType::jump;
  if (tileId < 0xc3) return SurfaceType::road;  // 0xC0..0xC2 are road/track stripes with rail-side flags
  if (tileId < 0xc8) return SurfaceType::dash;
  if (tileId < 0xcc) return SurfaceType::mine;
  if (tileId < 0xd0) return SurfaceType::rough;
  return SurfaceType::void_;
}

bool isTrackSurface(SurfaceType surface) {
  return surface != SurfaceType::void_ && surface != SurfaceType::drop_void;
}

RGB bgr555ToRgb(int32_t word) {
  const auto scale = [](int32_t v) {
    return static_cast<uint8_t>(std::floor((v * 255) / 31.0 + 0.5));
  };
  return {scale(word & 0x1f), scale((word >> 5) & 0x1f), scale((word >> 10) & 0x1f)};
}

FZeroRomData parseFZeroRom(std::span<const uint8_t> rawInput) {
  const Rom file = normalizeRom(rawInput);
  FZeroRomData data{};
  data.satellaview = isSatellaview(file);
  data.rawRom.assign(file.begin(), file.end());
  if (data.satellaview) {
    relocateTables(data.rawRom);
    data.clockRate = 0.9;
    data.ghosts = readGhosts(file);
  }
  const Rom rom = data.rawRom;
  data.title = data.satellaview ? "BS F-ZERO GRAND PRIX 2" : readTitle(rom);
  data.regionCode = rom[0x7fd9];
  data.isPal = !data.satellaview && data.regionCode >= 0x02 && data.regionCode <= 0x0c;
  data.checksum = rom[0x7fde] | (rom[0x7fdf] << 8);

  // C++ only (ROM hardening): tables the simulation indexes without a bounds check.
  // $00:E8AF..$E8CE (courseHeading) holds angles of the 192-step circle tables.
  for (size_t pc = 0x68af; pc <= 0x68ce; pc++)
    if (rom[pc] >= 192) throw std::runtime_error("F-Zero ROM course heading table out of range");
  // $00:DFBE (lapped traffic per lap) indexes the five-machine running order from the back.
  for (size_t pc = 0x5fbe; pc < 0x5fbe + 5; pc++)
    if (rom[pc] > 4) throw std::runtime_error("F-Zero ROM traffic table out of range");

  // Extract 8 sprite palettes from $0F:CD00 (16 colors each)
  data.spritePalettes.resize(8);
  for (int32_t p = 0; p < 8; p++) {
    for (int32_t c = 0; c < 16; c++) {
      data.spritePalettes[p][c] = bgr555ToRgb(readU16(rom, 0x0f, 0xcd00 + p * 32 + c * 2));
    }
  }

  // Extract exact 4-machine physics tables from Bank $00 ($FA7F..$FAEE) & Bank $02 ($C9AB..$CA95)
  for (int32_t i = 0; i < 4; i++) {
    MachinePhysics m{};
    // $02:CA4A + i*19 are the 4 playable cars (Falcon, Goose, Fox, Stingray)
    const int32_t accelStart = 0xca4a + i * 19;
    const int32_t turnStart = 0xc9ab + i * 19;
    for (int32_t k = 0; k < 19; k++) {
      m.accelCurve[k] = static_cast<uint8_t>(readU8(rom, 0x02, accelStart + k));
      m.turnCurve[k] = static_cast<uint8_t>(readU8(rom, 0x02, turnStart + k));
    }
    const MachineInfo& info = (data.satellaview ? BS_MACHINE_INFO : MACHINE_INFO)[i];
    m.id = i;
    m.name = info.name;
    m.pilot = info.pilot;
    m.number = info.number;
    m.grades = {info.body, info.boost, info.grip};
    m.topSpeed = readU16(rom, 0x00, 0xfa8f + i * 2);
    m.slipSpeedThreshold = readU16(rom, 0x00, 0xfa97 + i * 2);
    m.slipAngleThreshold = readU8(rom, 0x00, 0xfa7f + i);
    m.gripNormal = readU8(rom, 0x00, 0xfa87 + i);
    m.gripSlide = readU8(rom, 0x00, 0xfa8b + i);
    m.severeSlipRate = readU8(rom, 0x00, 0xfa83 + i);
    m.coastDecel = readU8(rom, 0x00, 0xfaa7 + i);
    m.overspeedDecel = readU8(rom, 0x00, 0xfaab + i);
    m.wallMinSpeed = readU16(rom, 0x00, 0xfacb + i * 2);
    m.lowPowerSlope = readU16(rom, 0x00, 0xfad3 + i * 2);
    m.wallStunFrames = readU8(rom, 0x00, 0xfaeb + i);
    m.damageCar = readU8(rom, 0x00, 0xfab3 + i);
    m.damageRailScrape = readU8(rom, 0x00, 0xfab7 + i);
    m.damageWallSlam = readU8(rom, 0x00, 0xfabb + i);
    m.damageMine = readU8(rom, 0x00, 0xfabf + i);
    m.pitRechargeRate = readU16(rom, 0x00, 0xfac3 + i * 2);
    m.collisionSelfSpin = readU16(rom, 0x00, 0xfadb + i * 2);
    m.collisionRivalSpin = readU16(rom, 0x00, 0xfae3 + i * 2);
    // Sprite palettes 4, 5, 6, 7 correspond to Falcon, Goose, Fox, Stingray
    m.spritePalette = data.spritePalettes[4 + i];
    data.machines.push_back(std::move(m));
  }

  for (int32_t i = 0; i < 32; i++) data.brakeCurve[i] = readU8(rom, 0x02, 0xca96 + i);
  for (int32_t i = 0; i < 16; i++) data.overspeedTurnCurve[i] = readU8(rom, 0x02, 0xc9f7 + 18 + i);
  for (int32_t i = 0; i < 31; i++) data.strafeCurve[i] = readU8(rom, 0x02, 0xca18 + i);
  for (int32_t i = 0; i < 4; i++) data.airGravity[i] = readU8(rom, 0x00, 0x925e + i);

  // Exact 192-step circle trig LUT from $08:EC00/$ECF0 (sin/dx) and $08:EC30/$ED20 (cos/dy)
  for (int32_t a = 0; a < 192; a++) {
    const int32_t xMag = readU8(rom, 0x08, 0xec00 + a);
    const bool xNeg = readU8(rom, 0x08, 0xecf0 + a) != 0;
    data.trigSin[a] = static_cast<int16_t>(xNeg ? -xMag : xMag);

    const int32_t yMag = readU8(rom, 0x08, 0xec30 + a);
    const bool yPos = readU8(rom, 0x08, 0xed20 + a) != 0;
    data.trigCos[a] = static_cast<int16_t>(yPos ? yMag : -yMag);
  }

  // Exact 24-entry magnet / Death Wind pull vectors from $09:EF92 / $09:EFC2
  for (int32_t i = 0; i < 24; i++) {
    data.magnetVecX[i] = static_cast<int16_t>(readS16(rom, 0x09, 0xef92 + i * 2));
    data.magnetVecY[i] = static_cast<int16_t>(readS16(rom, 0x09, 0xefc2 + i * 2));
  }

  // Build track metadata list for all Grand Prix tracks
  const int32_t muteCityPalIds[3] = {
      readU8(rom, 0x00, 0xa460),
      readU8(rom, 0x00, 0xa461),
      readU8(rom, 0x00, 0xa462),
  };

  const std::span<const TrackCatalogEntry> catalog =
      data.satellaview ? std::span<const TrackCatalogEntry>(BS_TRACK_CATALOG) : TRACK_CATALOG;
  for (int32_t t = 0; t < static_cast<int32_t>(catalog.size()); t++) {
    const int32_t desc = data.satellaview ? rom[BS_DESCRIPTORS + t] : readU8(rom, 0x02, 0xe129 + t);
    int32_t venueId = desc & 0x0f;
    int32_t variant = (desc >> 4) - 0x0c;
    // C++ only (ROM hardening): venue tables (scenery, music, palettes) have nine entries.
    if (venueId >= static_cast<int32_t>(VENUE_NAMES.size())) throw std::runtime_error("Invalid track descriptor");
    if (venueId == 7 && (variant < 0 || variant > 2)) throw std::runtime_error("Invalid track descriptor");
    const int32_t paletteIndex = venueId == 7 ? muteCityPalIds[variant] : venueId;
    // Sand Storm I and II sit in the slots of Fire Field and Port Town, with Sand Ocean's scenery. The
    // variants above the cartridge's own 0-2 pick their colours, and Silence II's (getVenueTheme).
    if (data.satellaview && (venueId == 6 || venueId == 3)) variant = venueId == 6 ? 3 : 4, venueId = 2;
    else if (data.satellaview && venueId == 1) variant = 3;
    const TrackCatalogEntry& cat = catalog[t];
    data.trackList.push_back({
        t,
        cat.league,
        cat.leagueIndex,
        cat.trackInLeague,
        std::string(cat.name),
        venueId,
        venueId < static_cast<int32_t>(VENUE_NAMES.size()) ? std::string(VENUE_NAMES[venueId])
                                                           : "Venue " + std::to_string(venueId),
        variant,
        desc,
        paletteIndex,
        venueId == 4,
    });
  }

  return data;
}

const DecodedTrack& FZeroRomData::decodeTrack(int32_t trackIndex) const {
  if (trackIndex < 0 || trackIndex >= static_cast<int32_t>(trackList.size())) {
    throw std::runtime_error("Invalid track index: " + std::to_string(trackIndex));
  }
  if (trackCache[trackIndex]) return *trackCache[trackIndex];

  const Rom rom = rawRom;
  int32_t bankLut[16] = {};
  for (int32_t i = 0; i < 7; i++) bankLut[i] = readU8(rom, 0x00, 0xa484 + i);

  // Common 208 Mode 7 tiles ($0C:8000), then 48 venue-specific ones
  std::vector<uint8_t> tilesetPixels(256 * 64);
  decompressMode7Tiles(rom, 0x0c, 0x8000, 208, tilesetPixels, 0);

  const auto loadPackedStream = [&](int32_t ptr16, int32_t count, bool unpack9) {
    int32_t bankIdx = (ptr16 >> 12) & 0x0f;
    int32_t addr = (ptr16 << 4) & 0xffff;
    std::vector<uint8_t> out(static_cast<size_t>(count) * (unpack9 ? 18 : 16));
    size_t outPos = 0;

    for (int32_t c = 0; c < count; c++) {
      // C++ only (ROM hardening): $00:A484 lists 7 banks; the TS read undefined (bank 0) past it.
      if ((bankIdx & 0x0f) >= 7) throw std::runtime_error("F-Zero ROM track data uses an unknown bank");
      const size_t pc = snesToPc(bankLut[bankIdx & 0x0f], addr);
      if (!unpack9) {
        for (int32_t j = 0; j < 16; j++) out[outPos++] = static_cast<uint8_t>(byteAt(rom, pc + j));
      } else {
        uint32_t b2 = 0;
        for (int32_t j = 0; j < 16; j += 2) {
          uint32_t w = byteAt(rom, pc + j) | (byteAt(rom, pc + j + 1) << 8);
          const uint32_t bit0 = w & 1;
          w >>= 1;
          b2 = (b2 >> 1) | (bit0 << 15);
          const uint32_t bit1 = w & 1;
          w >>= 1;
          b2 = (b2 >> 1) | (bit1 << 15);
          out[outPos++] = static_cast<uint8_t>(w & 0xff);
          out[outPos++] = static_cast<uint8_t>((w >> 8) & 0xff);
        }
        out[outPos++] = static_cast<uint8_t>(b2 & 0xff);
        out[outPos++] = static_cast<uint8_t>((b2 >> 8) & 0xff);
      }
      addr = (addr + 16) & 0xffff;
      if (addr == 0) {
        addr = 0x8000;
        bankIdx++;
      }
    }
    return out;
  };

  const TrackMetadata& meta = trackList[trackIndex];
  const int32_t desc = meta.descriptor;
  const int32_t venue = desc & 0x0f;
  const int32_t yMod = desc & 0x10 ? 9 : venue;
  const int32_t b1 = ((desc & 0x10 ? desc & 0xe0 : desc) >> 4) | 0x40;
  const int32_t t1Base = b1 << 8;  // 0x4C00 or 0x4E00

  // Reconstruct WRAM bank $7F (64 KB) exactly as $00:9F06 does
  std::vector<uint8_t> ram7f(0x10000);
  // Out-of-range typed array reads are undefined in TS, which acts as 0 here.
  const auto ram = [&](int32_t i) -> int32_t { return i < 0x10000 ? ram7f[i] : 0; };
  const auto ramSet = [&](const std::vector<uint8_t>& src, size_t at) {
    if (at + src.size() > ram7f.size()) throw std::runtime_error("F-Zero track data overflows WRAM");
    std::copy(src.begin(), src.end(), ram7f.begin() + at);
  };
  // Shared 2x2 tile pool ($0C:C380, 0x2500 bytes)
  const size_t tilePoolPc = snesToPc(0x0c, 0xc380);
  std::copy_n(rom.begin() + tilePoolPc, 0x2500, ram7f.begin());

  const int32_t baseV = venue == 1 ? 2 : venue;
  const int32_t entryAddr = 0x9f00 + baseV * 8;
  const int32_t t1Ptr = readU16(rom, 0x03, entryAddr);
  const int32_t t1Cnt = readU16(rom, 0x03, entryAddr + 2);
  const int32_t t23Ptr = readU16(rom, 0x03, entryAddr + 4);
  const int32_t t23Cnt = readU16(rom, 0x03, entryAddr + 6);

  ramSet(loadPackedStream(t1Ptr, t1Cnt, false), 0x4e00);
  ramSet(loadPackedStream(t23Ptr, t23Cnt, true), 0x7000);
  // $00:A30B copies the writable rows used by mines. Table 2 can point
  // into $7F:4000 as well as $7F:7000. Leaving these rows zeroed turns
  // entire sections of road into tile-pool entry zero (a solid rail).
  const int32_t mineRows = readU16(rom, 0x0c, 0xe880 + venue * 2);
  for (int32_t dst = 0x4000, offset = 0; dst < 0x4c00; dst += 32, offset += 2) {
    const int32_t source = readU16(rom, 0x0c, mineRows + offset);
    if (!source) break;
    std::memmove(&ram7f[dst], &ram7f[source], std::min(32, 0x10000 - source));
  }
  // Copy Table 1 ($4E00..$4FFF) to $4C00..$4DFF
  std::copy_n(ram7f.begin() + 0x4e00, 0x200, ram7f.begin() + 0x4c00);

  // Apply track-variant Table 1 modifications ($0C:E93E / $0C:E948)
  int32_t modOff = readU8(rom, 0x0c, 0xe93e + yMod);
  const size_t modBasePc = snesToPc(0x0c, 0xe948);
  while (true) {
    const int32_t idxRaw = byteAt(rom, modBasePc + modOff) | (byteAt(rom, modBasePc + modOff + 1) << 8);
    if (idxRaw >= 0x8000) break;
    ram7f[0x4c00 + idxRaw] = byteAt(rom, modBasePc + modOff + 2);
    ram7f[0x4c00 + idxRaw + 1] = byteAt(rom, modBasePc + modOff + 3);
    ram7f[0x4c20 + idxRaw] = byteAt(rom, modBasePc + modOff + 4);
    ram7f[0x4c20 + idxRaw + 1] = byteAt(rom, modBasePc + modOff + 5);
    modOff += 6;
  }

  auto decoded = std::make_shared<DecodedTrack>();
  decoded->meta = meta;
  std::vector<Checkpoint>& checkpoints = decoded->checkpoints;
  std::vector<Checkpoint>& altCheckpoints = decoded->altCheckpoints;

  // Decode checkpoints & start line from $02:E0F9 (exact port of $00:D607)
  const int32_t recPtr = readU16(rom, 0x02, (satellaview ? 0xe000 : 0xe0f9) + trackIndex * 2);
  int32_t startX = 0;
  int32_t startY = 0;
  int32_t off = 0;
  bool firstSeg = true;

  while (true) {
    const int32_t segFlag = readU8(rom, 0x02, recPtr + off++);
    if (segFlag == 0) break;
    const int32_t tblPtr = readU16(rom, 0x02, recPtr + off);
    off += 2;
    const int32_t yStart = readU8(rom, 0x02, recPtr + off++);
    const int32_t yEnd = readU8(rom, 0x02, recPtr + off++);
    const int32_t x0 = readU16(rom, 0x02, recPtr + off);
    off += 2;
    const int32_t y0 = readU16(rom, 0x02, recPtr + off);
    off += 2;

    const int32_t pDx = readU16(rom, 0x02, tblPtr + 0);
    const int32_t pDy = readU16(rom, 0x02, tblPtr + 2);
    const int32_t pFl = readU16(rom, 0x02, tblPtr + 4);
    const int32_t pA1 = readU16(rom, 0x02, tblPtr + 6);
    const int32_t pA2 = readU16(rom, 0x02, tblPtr + 8);
    const int32_t pA3 = readU16(rom, 0x02, tblPtr + 10);

    if (firstSeg) {
      startX = x0;
      startY = y0;
      firstSeg = false;
    }

    std::vector<Checkpoint>& target = segFlag == 0xff ? altCheckpoints : checkpoints;
    int32_t curX = x0;
    int32_t curY = y0;
    int32_t y = yStart;
    while (true) {
      const int32_t flags = readU8(rom, 0x02, pFl + y);
      const int32_t aiParam1 = readU8(rom, 0x02, pA1 + y);
      const int32_t aiParam2 = readU8(rom, 0x02, pA2 + y);
      const int32_t aiParam3 = readU8(rom, 0x02, pA3 + y);
      const int32_t dx = readS8(rom, 0x02, pDx + y) * 8;
      const int32_t dy = readS8(rom, 0x02, pDy + y) * 8;
      curX = (curX + dx) & 0xffff;
      curY = (curY + dy) & 0xffff;
      target.push_back({curX, curY, flags, aiParam1, aiParam2, aiParam3});
      // C++ only (ROM hardening): the cartridge's longest course has 157 points. Without a cap a
      // record that never ends would grow the lists until the reads leave the ROM.
      if (checkpoints.size() + altCheckpoints.size() > MAX_CHECKPOINTS)
        throw std::runtime_error("F-Zero ROM course has too many checkpoints");
      if (y == yEnd) break;
      y = (y + 1) & 0xff;
    }
    if (segFlag == 0xff) break;
  }

  // C++ only (ROM hardening): every consumer takes remainders by the primary list's length, and
  // the world wraps at 8192 x 4096 SNES pixels. The cartridge's courses have 59..145 points.
  if (checkpoints.size() < MIN_CHECKPOINTS) throw std::runtime_error("F-Zero ROM course has too few checkpoints");
  for (const auto* list : {&checkpoints, &altCheckpoints})
    for (const Checkpoint& cp : *list)
      if (cp.x >= 8192 || cp.y >= 4096) throw std::runtime_error("F-Zero ROM checkpoint outside the world");
  if (startX >= 8192 || startY >= 4096) throw std::runtime_error("F-Zero ROM start line outside the world");

  // Compute checkpoint bbox (in tiles) to clip shared maps like Sand Ocean/Silence & White Land I/II
  int32_t ckMinTx = 1024;
  int32_t ckMaxTx = 0;
  int32_t ckMinTy = 512;
  int32_t ckMaxTy = 0;
  for (const auto* list : {&checkpoints, &altCheckpoints}) {
    for (const Checkpoint& cp : *list) {
      const int32_t tx = cp.x >> 3;
      const int32_t ty = cp.y >> 3;
      if (tx < ckMinTx) ckMinTx = tx;
      if (tx > ckMaxTx) ckMaxTx = tx;
      if (ty < ckMinTy) ckMinTy = ty;
      if (ty > ckMaxTy) ckMaxTy = ty;
    }
  }
  // Generous margin around the circuit's checkpoints (covers wide corners & outer guardrails)
  const int32_t padTiles = 42;
  const int32_t minTx = std::max(0, ckMinTx - padTiles);
  const int32_t maxTx = std::min(1023, ckMaxTx + padTiles);
  const int32_t minTy = std::max(0, ckMinTy - padTiles);
  const int32_t maxTy = std::min(511, ckMaxTy + padTiles);

  // Decode full 1024x512 Mode 7 tilemap using exact $00:A1E3 addressing
  std::vector<uint8_t>& tiles = decoded->tiles;
  tiles.resize(1024 * 512);

  for (int32_t ty = 0; ty < 512; ty++) {
    const int32_t py = ty << 3;
    const int32_t panelRowBase = t1Base + ((py >> 8) & 0x0f) * 32;
    const int32_t rowInPanelOff = ((py >> 4) & 0x0f) << 1;
    const int32_t subY = ty & 1;
    const int32_t rowOutBase = ty * 1024;

    for (int32_t tx = 0; tx < 1024; tx++) {
      const int32_t px = tx << 3;
      const int32_t panelIdx = ram(panelRowBase + ((px >> 8) & 0x1f));
      const int32_t t2Off = 0x5000 + (panelIdx << 5) + rowInPanelOff;
      const int32_t rowPtr = ram(t2Off) | (ram(t2Off + 1) << 8);
      const int32_t colOff = rowPtr + (((px >> 4) & 0x0f) << 1);
      const int32_t tile2x2Ptr = ram(colOff) | (ram(colOff + 1) << 8);
      const int32_t subIdx = ((tx & 1) << 1) | subY;
      const int32_t tileId = ram(tile2x2Ptr + subIdx);
      tiles[rowOutBase + tx] = static_cast<uint8_t>(tileId);

      if (tileId >= 0xc8 && tileId <= 0xcb && tx >= minTx && tx <= maxTx && ty >= minTy && ty <= maxTy) {
        decoded->mineTiles.push_back({tx, ty, tileId});
      }
    }
  }

  // Decode venue 256-tile Mode 7 graphics: 208 common + 48 venue-specific ($00:A0AE)
  const int32_t venueTileAddr = readU16(rom, 0x00, 0xa44e + venue * 2);
  decompressMode7Tiles(rom, 0x0c, venueTileAddr, 48, tilesetPixels, 208);
  decoded->tilesetPixels = std::move(tilesetPixels);

  // Decode 128-color track palette ($00:A128 -> $0F:palAddr, 112 colors at slots 16..127 + 16 HUD/base)
  // Slots 0..15 from $0E:DDE0
  for (int32_t c = 0; c < 16; c++) {
    decoded->palette[c] = bgr555ToRgb(readU16(rom, 0x0e, 0xdde0 + c * 2));
  }
  const int32_t palAddr = readU16(rom, 0x00, 0xa463 + meta.paletteIndex * 2);
  for (int32_t c = 0; c < 112; c++) {
    decoded->palette[16 + c] = bgr555ToRgb(readU16(rom, 0x0f, palAddr + c * 2));
  }

  // The map pair is selected by venue. Variants colour it with their own palette.
  const int maps = 0xb19b + 4 * venue;
  auto backdrop = std::make_shared<RaceBackdrop>();
  if (decodeBackdropLayer(rom, maps, backdrop->front) && decodeBackdropLayer(rom, maps + 2, backdrop->back))
    decoded->backdrop = std::move(backdrop);

  decoded->bounds = {minTx, maxTx, minTy, maxTy};
  decoded->startX = startX;
  decoded->startY = startY;
  // All SNES F-Zero tracks start facing East (+X = 0x3000 in 16-bit F-Zero angle units)
  decoded->startAngle = 0x3000;

  trackCache[trackIndex] = std::move(decoded);
  return *trackCache[trackIndex];
}

}  // namespace fnero
