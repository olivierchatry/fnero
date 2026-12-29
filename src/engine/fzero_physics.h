#pragma once
// Port of src/engine/fzeroPhysics.ts.
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "engine/course.h"
#include "rom/js_math.h"
#include "rom/fzero_rom_parser.h"

namespace fnero {

// JS numeric semantics (toInt32, jsRound, jsSign, jsHypot) live in rom/js_math.h.

// --- Constants ----------------------------------------------------------------

/** Full circle in SNES F-Zero 16-bit angle units (192 high-byte steps = 0xC000). */
inline constexpr int32_t ANGLE_CIRCLE = 0xc000;
inline constexpr int32_t ANGLE_HALF = 0x6000;
inline constexpr int32_t ANGLE_STEPS = 192;
inline constexpr int32_t MAX_ENERGY = 0x0800;            // 2048
inline constexpr int32_t LOW_ENERGY_THRESHOLD = 0x0200;  // 512 ("POWER DOWN!")

struct PlayerInput {
  bool gas = false;
  bool brake = false;
  bool left = false;
  bool right = false;
  bool bankLeft = false;   // SNES L shoulder
  bool bankRight = false;  // SNES R shoulder
  bool boost = false;      // SNES A (S-Jet)
  bool airGlide = false;   // SNES Down while airborne (pull nose up to glide further & land soft)
  bool airDive = false;    // SNES Up while airborne (push nose down to land early)
};

enum class RaceEventType {
  boost_start,
  dash_plate,
  jump_launch,
  land_soft,
  land_hard,
  rail_scrape,
  wall_slam,
  mine_explode,
  car_bump,
  pit_heal,
  machine_explode,
  fall_void,
  lap_complete,
  final_lap,
  race_finish,
  rank_out,
  countdown_tick,
  countdown_go,
};

struct RaceEvent {
  RaceEventType type;
  double x = 0;
  double y = 0;
  double z = 0;
  int32_t racerId = 0;
  std::optional<double> intensity;
  std::optional<int32_t> side;  // -1 left, +1 right
  std::optional<int32_t> tileKey;
};

// Fields that TS can make fractional are double; the others are int32_t.
struct RacerState {
  int32_t id = 0;
  bool isPlayer = false;
  bool isHeroRival = false;
  bool isGhost = false;  // replays a recorded run (RaceSession::ghost): no driver, no rank, no contact
  int32_t machineIndex = 0;  // 0=Falcon, 1=Goose, 2=Fox, 3=Stingray
  int32_t paletteIndex = 0;  // 0..7 in ROM spritePalettes
  std::string name;

  // SNES world pixel coordinates (0..8192, 0..4096) & vertical height (fixed-point, 256 = 1 SNES unit)
  double x = 0;
  double y = 0;
  double z = 0;   // 0 = road level; 1.0 here = 1 SNES pixel height (derived from $0BC0 / 256)
  double vz = 0;  // vertical velocity in $0BB0 fixed-point units (256 = 1 px/frame)
  double vx = 0;  // world px/frame
  double vy = 0;  // world px/frame
  double pushX = 0, pushY = 0;  // C++ only (render): the magnet or wind part of vx, vy in this tick

  // F-Zero 16-bit angle units (0..0xBFFF, 0x0000=North(-Y), 0x3000=East(+X))
  double heading = 0;
  double moveAngle = 0;
  int32_t speed = 0;      // 16-bit SNES speed ($0B20), topSpeed ~ 0x0880..0x0900, dash ~ 0x0E00
  int32_t speedFrac = 0;  // fractional speed accumulator ($0D60, 0..255)
  bool overheatedStart = false;

  // Steering & spin state
  int32_t steerAccum = 0;       // signed 16-bit ($D5/$D6, -0x1000..+0x1000)
  int32_t steerDirection = 0;   // Last held direction, to detect new presses ($68)
  int32_t strafeDirection = 0;  // $DD, a shoulder slide can prime an immediate turn
  int32_t steerRamp = 0;        // 16-bit ($D7/$D8)
  double spinVel = 0;           // signed 16-bit angular spin ($0C20)
  bool isSpinning = false;
  double visualRoll = 0;     // radians for 3D voxel hovercraft banking
  double visualPitch = 0;    // radians for 3D voxel hovercraft pitch
  double visualHeading = 0;  // filtered CPU hull orientation, in F-Zero angle units

  // Airborne & jump state
  bool airborne = false;
  bool lowHop = false;  // $0D51 bit 0, mine knockback or landing bounce
  int32_t airFrames = 0;
  int32_t airPitchMode = 0;  // -1=dive, 0=neutral, +1=glide

  // Boost & dash plate state
  int32_t boostCharges = 0;  // 0..3 ('S' reserves)
  int32_t boostTimer = 0;    // counts down from 256 frames (~4.26s)
  bool dashBoostActive = false;
  int32_t dashBoostFrames = 0;

  // Energy & damage state
  double energy = 0;           // $C9 can go negative until the next damaging hit
  int32_t pitApproach = 0;     // $F3, repair craft approach and departure
  int32_t pitDelay = 0;        // $CC
  int32_t invulnFrames = 0;    // damage cooldown ($C8)
  int32_t wallStunFrames = 0;  // $0D20
  int32_t wallContact = 0;     // $0CC0 and special scrape bits from $0D50
  bool throttleHeld = false;   // $E1
  bool recoverGrip = false;    // $D9 bit 0
  PlayerCourse course;
  bool exploded = false;
  int32_t explodeTimer = 0;
  bool fellOut = false;

  // Surface & track progress
  SurfaceType surface = SurfaceType::road;
  int32_t tileId = 0;
  int32_t checkpointIndex = 0;
  bool lastPassedHalfway = false;
  int32_t lap = 1;  // 1..5 (6 = finished)
  bool finished = false;
  bool rankedOut = false;
  bool reverseWarning = false;
  int32_t trackTangentAngle = 0;  // 16-bit F-Zero angle of local track centerline
  double progressScore = 0;       // monotonic race progress for live 1..20 ranking
  int32_t rank = 1;               // 1..20

  // Timings (in seconds)
  double raceTime = 0;
  double lapStartTime = 0;
  std::vector<double> lapTimes;
  std::vector<int32_t> lapRanks;  // the player's rank at each line crossing (results screen)
  std::optional<double> bestLapTime;

  // AI parameters (unused for player)
  bool aiIsExplosiveBumper = false;
  bool aiLapped = false;
  bool aiStationary = false;
  bool aiPending = false;  // slot is testing a new offscreen placement
  int32_t spawnSerial = 0;  // breaks interpolation when a slot is reassigned
};

// Replacement tile IDs for this race, keyed by ty * 1024 + tx.
using DetonatedMines = std::unordered_map<int32_t, int32_t>;

/** Both the projected hull and the race rig follow the CPU's filtered yaw. */
double hullHeading(const RacerState& r);

/** Positive lock swings the trailing edge right. CPU banking tracks its turn. */
double rudderAngle(const RacerState& r);

/** Wrap 16-bit F-Zero angle into [0, 0xC000). */
double wrapAngle16(double a);

/** Signed shortest difference (target - current) in [-0x6000, +0x6000). */
double signedAngleDiff16(double target, double current);

/** Convert 16-bit F-Zero angle (0=North(-Z), 0x3000=East(+X)) to radians (0 = -Z, clockwise). */
double fzeroAngleToRadians(double angle16);

/** Convert world vector (dx, dy) in SNES coords to 16-bit F-Zero angle. */
int32_t vectorToFZeroAngle(double dx, double dy);

/** Exact quadratic SNES F-Zero speedometer conversion ported directly from $00:A988. */
int32_t speedToKmh(double speed16);

struct TrigSample {
  double dx, dy;
};

/** Sample ROM trig LUT with linear interpolation between 192 integer steps for smooth 3D motion. */
TrigSample sampleRomTrig(const FZeroRomData& rom, double angle16);

struct NearestCheckpoint {
  int32_t index;
  int32_t tangentAngle;
  double distSq;
  double signedCross;
  double projT;
};

/** Compute track centerline tangent and nearest checkpoint around racer's current checkpoint index. */
NearestCheckpoint findNearestCheckpoint(const std::vector<Checkpoint>& checkpoints, double x, double y,
                                        int32_t hintIndex);

struct SurfaceSample {
  int32_t tileId;
  SurfaceType surface;
  int32_t tx, ty;
};

/** Query track tile at SNES pixel coordinate, taking detonated mines into account. */
SurfaceSample sampleTrackSurface(const DecodedTrack& track, const DetonatedMines& detonatedMines, double x, double y);

/**
 * Step a single player hovercraft forward by 1 authentic SNES physics tick (1/60s NTSC or 1/50s PAL).
 * $00:8D64 samples the surface and advances the course before $00:B29A
 * reads controls and $00:9142 integrates the resulting motion.
 * `course` defaults to advancePlayerCourse(racer, track, rom) (the overload without it).
 */
void stepPlayerPhysics(RacerState& racer, const PlayerInput& input, const FZeroRomData& rom, const DecodedTrack& track,
                       DetonatedMines& detonatedMines, std::vector<RaceEvent>& events, double dtSeconds,
                       PlayerCourse& course);
void stepPlayerPhysics(RacerState& racer, const PlayerInput& input, const FZeroRomData& rom, const DecodedTrack& track,
                       DetonatedMines& detonatedMines, std::vector<RaceEvent>& events, double dtSeconds);

void triggerExplosion(RacerState& racer, bool fellOut, std::vector<RaceEvent>& events);

void updateCheckpointAndLap(RacerState& racer, const DecodedTrack& track, std::vector<RaceEvent>& events);

}  // namespace fnero
