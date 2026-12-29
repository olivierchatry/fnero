#pragma once
// Direct SNES LoROM parser for F-Zero (Europe).sfc (and compatible US/JP LoROM dumps), and for
// BS F-Zero Grand Prix 2, the Satellaview game with its own machines and courses.
// Port of src/rom/fzeroRomParser.ts.
#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace fnero {

struct Hull;  // rom/sprite_hull.h

enum class SurfaceType {
  road,
  rail_inner,
  rail_outer,
  rough,
  slip,
  pit,
  jump,
  dash,
  mine,
  magnet_left,
  magnet_right,
  drop_void,
  void_,  // TS 'void' (C++ keyword)
};

enum class League { KNIGHT, QUEEN, KING, ACE };

struct RGB {
  uint8_t r, g, b;
};

struct MachineGrades {
  std::string body, boost, grip;
};

struct MachinePhysics {
  int32_t id;
  std::string name;
  std::string pilot;
  std::string number;
  // Displayed specs (A-E grades matching SNES F-Zero manual)
  MachineGrades grades;
  int32_t topSpeed;             // 16-bit top speed cap ($00:FA8F)
  int32_t slipSpeedThreshold;   // speed above which slip physics engages ($00:FA97)
  int32_t slipAngleThreshold;   // angle divergence (high byte, 0..96) for deeper slide ($00:FA7F)
  int32_t gripNormal;           // momentum alignment rate, normal grip ($00:FA87)
  int32_t gripSlide;            // momentum alignment rate while sliding ($00:FA8B)
  int32_t severeSlipRate;       // recovery rate in severe slip ($00:FA83)
  int32_t coastDecel;           // coasting deceleration per frame ($00:FAA7)
  int32_t overspeedDecel;       // deceleration per frame above topSpeed ($00:FAAB)
  int32_t wallMinSpeed;         // speed at or above which a rail subtracts 0x10 ($00:FACB)
  int32_t lowPowerSlope;        // speed degradation slope when energy < 0x0200 ($00:FAD3)
  int32_t wallStunFrames;       // wall bounce stun frames ($00:FAEB)
  // Damage taken per hit type ($00:FAB3/$FAB7/$FABB/$FABF)
  int32_t damageCar;
  int32_t damageRailScrape;
  int32_t damageWallSlam;
  int32_t damageMine;
  int32_t pitRechargeRate;      // energy recharged per frame in Pit Zone ($00:FAC3)
  int32_t collisionSelfSpin;    // spin impulse received when hitting a rival car ($00:FADB)
  int32_t collisionRivalSpin;   // spin impulse dealt to a rival car ($00:FAE3)
  std::array<uint8_t, 19> accelCurve;  // speed-indexed acceleration curve ($02:CA37 + offset)
  std::array<uint8_t, 19> turnCurve;   // speed-indexed turn curve ($02:C9AB + offset)
  std::array<RGB, 16> spritePalette;   // from $0F:CD00
};

struct Checkpoint {
  int32_t x;
  int32_t y;
  int32_t flags;
  int32_t aiParam1;
  int32_t aiParam2;
  int32_t aiParam3;
};

struct TrackMetadata {
  int32_t index;  // on this cartridge
  League league;
  int32_t leagueIndex;
  int32_t trackInLeague;
  std::string name;
  int32_t venueId;  // the scenery; the cartridge's own venue slot is descriptor & 15
  std::string venueName;
  int32_t variant;
  int32_t descriptor;
  int32_t paletteIndex;
  bool hasWind;
};

struct TrackBounds {
  int32_t minTx, maxTx, minTy, maxTy;
};

struct MineTile {
  int32_t tx, ty, tileId;
};

// One full turn of the two scrolling Mode 1 layers above the Mode 7 road.
// Top-left origin, row-major indices into the track palette. Zero is transparent.
struct RaceBackdrop {
  static constexpr int height = 56, frontWidth = 896, backWidth = 768;
  std::array<uint8_t, height * frontWidth> front{};
  std::array<uint8_t, height * backWidth> back{};
};

struct DecodedTrack {
  TrackMetadata meta;
  std::vector<uint8_t> tiles;          // 1024 x 512 Mode 7 tile indices (ty * 1024 + tx)
  TrackBounds bounds;                  // tight tile bounding box of the circuit, with margin
  std::vector<uint8_t> tilesetPixels;  // 256 tiles of 64 palette indices (8x8)
  std::array<RGB, 128> palette;        // track BGR555 palette decoded to RGB
  int32_t startX;                      // start line, SNES pixels
  int32_t startY;
  int32_t startAngle;                  // 16-bit F-Zero units (0x3000 = East)
  std::vector<Checkpoint> checkpoints;     // closed circuit spline, SNES world pixels
  std::vector<Checkpoint> altCheckpoints;  // alternate branch (Mute City II, Silence, Fire Field)
  std::vector<MineTile> mineTiles;
  std::shared_ptr<const RaceBackdrop> backdrop;  // optional on cartridges with a different map layout
};

// A recorded practice run of BS F-Zero Grand Prix 2, one record per two frames from the green light.
struct GhostRun {
  struct Record {
    uint16_t x, y, heading, sprite;
  };
  std::vector<Record> records;  // empty: this cartridge has no ghost
  int32_t machine = 0;
  double timeSec = 0;
};

struct FZeroRomData {
  std::string title;
  int32_t regionCode;
  bool isPal;
  bool satellaview;  // BS F-Zero Grand Prix 2
  // The race clock counts 1.5 hundredths per 60 Hz frame on the Satellaview, not 1.67.
  double clockRate = 1;
  std::array<GhostRun, 5> ghosts;
  int32_t checksum;
  std::vector<MachinePhysics> machines;
  std::array<uint8_t, 32> brakeCurve;          // $02:CA96
  std::array<uint8_t, 16> overspeedTurnCurve;  // $02:C9F7 + speed bucket 18..33
  std::array<uint8_t, 31> strafeCurve;         // $02:CA18
  std::array<uint8_t, 4> airGravity;           // $00:925E: [neutral, glide(down), dive(up), both]
  // Exact SNES trig tables ($08:EC00/$ECF0/$EC30/$ED20), signed [-128..+128]
  std::array<int16_t, 192> trigSin;
  std::array<int16_t, 192> trigCos;
  // Magnet / wind pull tables ($09:EF92 / $09:EFC2)
  std::array<int16_t, 24> magnetVecX;
  std::array<int16_t, 24> magnetVecY;
  std::vector<std::array<RGB, 16>> spritePalettes;  // all 8 from $0F:CD00
  std::vector<TrackMetadata> trackList;             // 15 courses, 5 on the Satellaview
  std::vector<uint8_t> rawRom;                      // headerless ROM bytes, BS tables at the European addresses

  // Decoded on demand and cached. The reference lives as long as this object.
  const DecodedTrack& decodeTrack(int32_t trackIndex) const;

  // Caches (not thread safe). hullCache backs machineHull() in rom/machine_hulls.h.
  mutable std::array<std::shared_ptr<const DecodedTrack>, 15> trackCache{};
  mutable std::array<std::shared_ptr<const Hull>, 12> hullCache{};
};

struct TrackCatalogEntry {
  std::string_view name;
  League league;
  int32_t leagueIndex;
  int32_t trackInLeague;
};

inline constexpr std::array<TrackCatalogEntry, 15> TRACK_CATALOG{{
    {"MUTE CITY I", League::KNIGHT, 0, 0},
    {"BIG BLUE", League::KNIGHT, 0, 1},
    {"SAND OCEAN", League::KNIGHT, 0, 2},
    {"DEATH WIND I", League::KNIGHT, 0, 3},
    {"SILENCE", League::KNIGHT, 0, 4},
    {"MUTE CITY II", League::QUEEN, 1, 0},
    {"PORT TOWN I", League::QUEEN, 1, 1},
    {"RED CANYON I", League::QUEEN, 1, 2},
    {"WHITE LAND I", League::QUEEN, 1, 3},
    {"WHITE LAND II", League::QUEEN, 1, 4},
    {"MUTE CITY III", League::KING, 2, 0},
    {"DEATH WIND II", League::KING, 2, 1},
    {"PORT TOWN II", League::KING, 2, 2},
    {"RED CANYON II", League::KING, 2, 3},
    {"FIRE FIELD", League::KING, 2, 4},
}};

inline constexpr std::array<TrackCatalogEntry, 5> BS_TRACK_CATALOG{{
    {"MUTE CITY IV", League::ACE, 0, 0},
    {"BIG BLUE II", League::ACE, 0, 1},
    {"SAND STORM I", League::ACE, 0, 2},
    {"SILENCE II", League::ACE, 0, 3},
    {"SAND STORM II", League::ACE, 0, 4},
}};

inline constexpr std::array<std::string_view, 9> VENUE_NAMES{
    "Big Blue", "Silence", "Sand Ocean", "Port Town", "Death Wind",
    "Red Canyon", "Fire Field", "Mute City", "White Land",
};

// Exact tile surface classifier ported directly from $00:8E36 and $03:9187.
SurfaceType classifyTile(int32_t tileId);
bool isTrackSurface(SurfaceType surface);
RGB bgr555ToRgb(int32_t word);

// Throws std::runtime_error on an invalid ROM. C++ only (ROM hardening): any byte buffer either
// parses or throws; decodeTrack() and the hull builders (rom/machine_hulls.h) throw too, so a
// loader should decode every course and build every hull before it trusts a new ROM.
FZeroRomData parseFZeroRom(std::span<const uint8_t> rawInput);

// A run in the cartridge's format: up to a zero word, 8 bytes per record; `meta` is the time (BCD minutes,
// seconds, hundredths) and the machine. Throws std::runtime_error on values the race cannot replay.
GhostRun readGhostRun(std::span<const uint8_t> records, std::span<const uint8_t> meta);

// Largest file accepted as a ROM: F-Zero is 512 KB; leave room for an overdump, refuse the rest.
inline constexpr uintmax_t MAX_ROM_FILE_BYTES = 4 * 1024 * 1024 + 512;
inline constexpr size_t MIN_CHECKPOINTS = 8, MAX_CHECKPOINTS = 2048;
// Whole 32 KB banks (optionally behind a 512-byte copier header), 512 KB .. 4 MB.
bool isPlausibleRomFileSize(uintmax_t bytes);
// Reads a ROM file, checking its size before reading it. Throws std::runtime_error.
std::vector<uint8_t> readRomFile(const std::string& path);

}  // namespace fnero
