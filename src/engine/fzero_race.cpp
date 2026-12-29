#include "engine/fzero_race.h"

#include <algorithm>
#include <cmath>

#include "engine/hull_contact.h"

namespace fnero {
namespace {

// The cartridge's $01 cue plays all four signals on the SPC's own clock: at 0.22, 1.32, 2.45 and 3.56 s when
// it follows the arrival jingle. GO shows 178 PAL frames after the cue.
struct Countdown {
  double green, interval, late;  // seconds; the last signal sounds `late` after the start
};
constexpr Countdown COUNTDOWN{3.56, 1.116, 0};
// The Satellaview counts the same 178 frames at 60 Hz. Its song sounds at 0.19, 1.21, 2.23 and 3.25 s.
constexpr Countdown BS_COUNTDOWN{178 / 60.0, 1.025, 0.288};
const Countdown& countdownOf(const FZeroRomData& rom) { return rom.satellaview ? BS_COUNTDOWN : COUNTDOWN; }

// Offsets from the starting line observed on the PAL opening grids.
// Rows and columns both use the ROM machine order. Use a fixed stagger
// for repeatable restarts instead of randomizing the longitudinal offsets.
constexpr int32_t GRID_BACK[4][4] = {
    {30, 36, 40, 20},
    {34, 44, 50, 20},
    {40, 50, 58, 24},
    {26, 32, 40, 18},
};
constexpr int32_t GRID_LANE[4] = {-16, 16, 48, -48};
constexpr int32_t RIVAL_ORDER[4] = {2, 1, 0, 3};
// BS F-Zero Grand Prix 2 lines up on the same grid with its machines one place along.
int32_t gridRow(const FZeroRomData& rom, int32_t machine) { return rom.satellaview ? (machine + 1) & 3 : machine; }

RacerState* findPlayer(std::vector<RacerState>& racers) {
  for (RacerState& r : racers) {
    if (r.isPlayer) return &r;
  }
  return nullptr;
}

PlayerInput computeAutoPilotInput(const RacerState& racer, const DecodedTrack& track) {
  const auto& cps = track.checkpoints;
  const Checkpoint& target = cps[(racer.checkpointIndex + 2) % cps.size()];
  const double desired = vectorToFZeroAngle(target.x - racer.x, target.y - racer.y);
  const double diff = signedAngleDiff16(desired, racer.heading);
  PlayerInput input;
  input.gas = racer.speed < 0x0580;
  input.brake = false;
  input.left = diff < -0x0300;
  input.right = diff > 0x0300;
  input.bankLeft = false;
  input.bankRight = false;
  input.boost = false;
  input.airGlide = true;
  input.airDive = false;
  return input;
}

bool separate(RacerState& r, const DecodedTrack& track, double dx, double dy) {
  const double x = std::fmod(r.x + dx + 8192, 8192.0), y = std::fmod(r.y + dy + 4096, 4096.0);
  if (!r.isPlayer && !r.airborne && !onRoad(track, x, y)) return false;
  r.x = x;
  r.y = y;
  return true;
}

void applyCarImpact(RaceSession& session, RacerState& rival, std::vector<RaceEvent>& events) {
  RacerState& player = *session.player;
  const MachinePhysics& pMachine = session.rom->machines[player.machineIndex];
  const int32_t side = (rival.x - player.x) * -player.vy + (rival.y - player.y) * player.vx >= 0 ? 1 : -1;
  const double dmg = rival.aiIsExplosiveBumper ? pMachine.damageMine * 0.75 : pMachine.damageCar;
  player.energy -= dmg;
  player.invulnFrames = 14;

  // Weight-based angular knockback straight from $00:FADB / $00:FAE3!
  const double selfKick = (pMachine.collisionSelfSpin / double(0x0088)) * 0x0850;
  const double rivalKick = (pMachine.collisionRivalSpin / double(0x00e0)) * 0x0b00;
  player.moveAngle = wrapAngle16(player.moveAngle - side * selfKick);
  rival.moveAngle = wrapAngle16(rival.moveAngle + side * rivalKick);
  rival.spinVel = side * pMachine.collisionRivalSpin * 2;
  rival.isSpinning = true;

  // Rear-ending slows faster car slightly ($00:90EC)
  if (player.speed > rival.speed + 0x0080) {
    player.speed = std::max(0x0200, player.speed - 0x0060);
    rival.speed = std::min(0x0a00, rival.speed + 0x0050);
  }

  RaceEvent e{rival.aiIsExplosiveBumper ? RaceEventType::mine_explode : RaceEventType::car_bump,
              (player.x + rival.x) * 0.5, (player.y + rival.y) * 0.5, player.z, player.id, {}, {}, {}};
  e.side = side;
  events.push_back(e);

  if (player.energy < 0) {
    triggerExplosion(player, false, events);
  }
}

void resolveCarCollisions(RaceSession& session, std::vector<RaceEvent>& events) {
  const DecodedTrack& track = *session.track;
  // $00:BB92 allows the flat sprites to overlap. In 3D, stop at the two
  // projected hulls, including during the damage cooldown.
  solveHullContacts(*session.rom, session.racers, [&](RacerState& a, RacerState& b, const HullPoint& hit) {
    // Transfer a blocked CPU's share to the other ship at the rail.
    const double dx = hit.x / 2, dy = hit.y / 2;
    const bool movedA = separate(a, track, -dx, -dy);
    const bool movedB = separate(b, track, movedA ? dx : hit.x, movedA ? dy : hit.y);
    if (!movedB && movedA) separate(a, track, -dx, -dy);

    if ((a.isPlayer || b.isPlayer) && session.player->invulnFrames == 0) {
      applyCarImpact(session, a.isPlayer ? b : a, events);
    }
    return movedA || movedB;
  });
}

// $02:FE19: every second frame from the green light on. The cartridge stores the player's position after
// the move, then shows the ghost at the record of the same frame. In between, ours is halfway.
void stepGhost(RaceSession& s, int32_t tick) {
  RacerState& player = *s.player;
  if (tick % 2 == 0 && !player.finished && !player.exploded) {
    s.recording.records.push_back({uint16_t(player.x), uint16_t(player.y), uint16_t(player.heading),
                                   uint16_t(player.z > 0 ? std::min(65535.0, 0x800 + player.z * 256) : 0x500)});
  }
  RacerState& g = s.racers[1];
  const auto& run = s.ghost->records;
  const size_t at = size_t(tick) / 2;
  if (at >= run.size()) {  // it stops where it crossed the line
    g.speed = 0;
    g.throttleHeld = false;
    g.finished = true;
  } else {
    const GhostRun::Record &a = run[at], &b = run[std::min(run.size() - 1, at + size_t(tick % 2))];
    const auto between = [](double from, double to) { return std::abs(to - from) > 256 ? to : (from + to) / 2; };
    const double x = between(a.x, b.x), y = between(a.y, b.y), heading = g.heading;
    g.vx = x - g.x, g.vy = y - g.y;
    if (std::abs(g.vx) > 256) g.vx = 0;  // it drove over the edge of the world
    if (std::abs(g.vy) > 256) g.vy = 0;
    g.x = x, g.y = y;
    g.z = std::max(0.0, ((a.sprite + b.sprite) / 2.0 - 0x800) / 256);  // up to $0800 the hull only bobs
    g.airborne = g.z > 0;
    g.heading = wrapAngle16(a.heading + signedAngleDiff16(b.heading, a.heading) / 2);
    g.moveAngle = g.visualHeading = g.heading;
    const double turn = signedAngleDiff16(g.heading, heading) / 0x100;  // the record has no banking
    g.visualRoll += (std::clamp(turn * 0.35, -0.5, 0.5) - g.visualRoll) * 0.12;
    g.speed = int32_t(std::min(4096.0, std::hypot(g.vx, g.vy) * 256));
    g.throttleHeld = true;  // for its engines: the record has no buttons
  }
  // $E817: first until the clock passes the ghost's time.
  player.rank = player.raceTime <= s.ghost->timeSec + 1e-6 ? 1 : 2;
}

}  // namespace

RaceSession::RaceSession(GameMode mode, Difficulty difficulty, const DecodedTrack& track, const FZeroRomData& rom,
                         std::vector<RacerState> racers, int32_t tickRateHz)
    : mode(mode),
      difficulty(difficulty),
      track(&track),
      rom(&rom),
      racers(std::move(racers)),
      opponents(this->racers),
      player(findPlayer(this->racers)),
      tickRateHz(tickRateHz) {}

RaceSession createRaceSession(const FZeroRomData& rom, int32_t trackIndex, int32_t playerMachineIndex, GameMode mode,
                              Difficulty difficulty, std::optional<int32_t> tickRate, bool practiceRival,
                              std::optional<int32_t> rivalMachine) {
  const int32_t tickRateHz = tickRate.value_or(rom.isPal ? 50 : 60);
  const DecodedTrack& track = rom.decodeTrack(trackIndex);
  std::vector<RacerState> racers;

  const bool practice = mode == GameMode::practice;
  const int32_t totalRacers = mode == GameMode::grand_prix ? 5 : practiceRival ? 2 : 1;
  const GhostRun* ghost = nullptr;
  if (practice && practiceRival && rivalMachine == GHOST_RIVAL) {
    if (size_t(trackIndex) < rom.ghosts.size() && !rom.ghosts[trackIndex].records.empty()) ghost = &rom.ghosts[trackIndex];
    rivalMachine = ghost ? ghost->machine : playerMachineIndex;
  }
  std::vector<int32_t> rivalHeroIndices;
  for (const int32_t row : RIVAL_ORDER) {
    const int32_t m = rom.satellaview ? (row + 3) & 3 : row;
    if (m != playerMachineIndex) rivalHeroIndices.push_back(m);
  }
  if (practice && rivalMachine) rivalHeroIndices = {*rivalMachine};

  // The three primary opponents occupy CPU slots 0–2 in Grand Prix.
  for (int32_t slot = 0; slot < totalRacers; slot++) {
    const bool isPlayer = slot == (practice ? 0 : 3);

    const bool isHeroRival = !isPlayer && slot != 4;
    const int32_t machineIdx = isPlayer      ? playerMachineIndex
                               : isHeroRival ? rivalHeroIndices[practice ? 0 : slot]
                                             : 0;
    const int32_t paletteIndex = slot == 4 ? 0 : 4 + machineIdx;
    const std::string name = slot == 4 ? "BUMPER" : rom.machines[machineIdx].name;

    // $D393 starts practice just behind the line. $D3F6 puts a single
    // Grand Prix bumper 352 pixels back, centered on the road.
    const bool front = mode == GameMode::grand_prix && slot < 4;
    const int32_t backDist = front ? GRID_BACK[gridRow(rom, playerMachineIndex)][gridRow(rom, machineIdx)] : slot == 4 ? 352 : 16;
    const int32_t practiceLane = practiceRival && !ghost ? (isPlayer ? 17 : -16) : 0;
    const int32_t lane = practice ? practiceLane : front ? GRID_LANE[gridRow(rom, machineIdx)] : 0;

    RacerState racer;
    racer.id = slot;
    racer.isPlayer = isPlayer;
    racer.isHeroRival = isHeroRival && !ghost;
    racer.isGhost = isHeroRival && ghost;
    racer.machineIndex = machineIdx;
    racer.paletteIndex = paletteIndex;
    racer.name = name;
    racer.x = track.startX - backDist;
    racer.y = track.startY + lane;
    racer.z = 0;
    racer.vz = 0;
    racer.vx = 0;
    racer.vy = 0;
    racer.heading = track.startAngle;
    racer.moveAngle = track.startAngle;
    racer.speed = 0;
    racer.speedFrac = 0;
    racer.overheatedStart = false;
    racer.steerAccum = 0;
    racer.steerDirection = 0;
    racer.strafeDirection = 0;
    racer.steerRamp = 0x0100;
    racer.spinVel = 0;
    racer.isSpinning = false;
    racer.visualRoll = 0;
    racer.visualPitch = 0;
    racer.visualHeading = track.startAngle;
    racer.airborne = false;
    racer.lowHop = false;
    racer.airFrames = 0;
    racer.airPitchMode = 0;
    racer.boostCharges = 0;
    racer.boostTimer = 0;
    racer.dashBoostActive = false;
    racer.dashBoostFrames = 0;
    racer.energy = MAX_ENERGY;
    racer.pitApproach = 0;
    racer.pitDelay = 0;
    racer.invulnFrames = 0;
    racer.wallStunFrames = 0;
    racer.wallContact = 0;
    racer.throttleHeld = false;
    racer.recoverGrip = false;
    racer.course = PlayerCourse{0x7e, -1, track.startY + lane, true, false, track.startAngle >> 8, 0,
                                track.startAngle >> 8};
    racer.exploded = false;
    racer.explodeTimer = 0;
    racer.fellOut = false;
    racer.surface = SurfaceType::road;
    racer.tileId = 0x9a;
    racer.checkpointIndex = static_cast<int32_t>(track.checkpoints.size()) - 2;
    racer.lastPassedHalfway = false;
    racer.lap = 1;
    racer.finished = false;
    racer.rankedOut = false;
    racer.reverseWarning = false;
    racer.trackTangentAngle = track.startAngle;
    racer.progressScore = -backDist / 100.0;
    if (front) {
      int32_t closer = 0;
      for (const int32_t d : GRID_BACK[gridRow(rom, playerMachineIndex)]) closer += d < backDist;
      racer.rank = 1 + closer;
    } else {
      racer.rank = slot + 1;
    }
    racer.raceTime = 0;
    racer.lapStartTime = 0;
    racer.lapTimes.clear();
    racer.lapRanks.clear();
    racer.bestLapTime.reset();
    racer.aiIsExplosiveBumper = false;
    racer.aiLapped = false;
    racer.aiStationary = false;
    racer.aiPending = false;
    racer.spawnSerial = 0;

    racers.push_back(std::move(racer));
  }

  RaceSession session(mode, difficulty, track, rom, std::move(racers), tickRateHz);
  for (const RacerState& racer : session.racers) {
    if (!racer.isPlayer && !racer.isGhost) session.drivers.emplace(racer.id, CpuDriver(rom, track, racer, difficulty, practice));
  }
  session.countdownFrames = static_cast<int32_t>(jsRound(tickRateHz * countdownOf(rom).green));
  session.ghost = ghost;
  session.recording.machine = playerMachineIndex;
  session.countdownPhase = 4;
  return session;
}

std::vector<RaceEvent> stepRaceSession(RaceSession& session, const PlayerInput& playerInput) {
  std::vector<RaceEvent> events;
  if (session.paused) return events;

  session.frameCount++;
  const double dt = session.rom->clockRate / session.tickRateHz;
  RacerState& player = *session.player;

  // Handle 3-2-1-GO countdown
  if (!session.raceStarted) {
    // $8CDD calls $FA1A twice per frame. Revving on the grid cannot move
    // the machine, but it determines the launch speed at the green light.
    const auto& curve = session.rom->machines[player.machineIndex].accelCurve;
    for (int i = 0; i < 2; i++) {
      const int32_t gain = playerInput.gas && !playerInput.brake ? curve[session.gridRevs >> 7] : -40;
      session.gridRevs = std::max(0, std::min(0x7ff, session.gridRevs + gain));
    }
    session.countdownFrames--;
    const Countdown& cd = countdownOf(*session.rom);
    const int32_t newPhase = static_cast<int32_t>(
        std::ceil((session.countdownFrames + session.tickRateHz * cd.late) / (session.tickRateHz * cd.interval)));
    if (newPhase < session.countdownPhase && newPhase > 0) {
      session.countdownPhase = newPhase;
      events.push_back(RaceEvent{RaceEventType::countdown_tick, player.x, player.y, 0, player.id, {}, {}, {}});
    }
    if (session.countdownFrames <= 0) {
      session.countdownPhase = 0;
      session.raceStarted = true;
      for (RacerState& r : session.racers) {
        if (r.isHeroRival) r.speed = 0x200;
      }
      player.overheatedStart = session.gridRevs == 0x7ff && playerInput.gas;
      player.speed = player.overheatedStart ? 0x700 : session.gridRevs >= 0x200 ? 0x200 : 0;
      events.push_back(RaceEvent{RaceEventType::countdown_go, player.x, player.y, 0, player.id, {}, {}, {}});
    }
    session.events = events;
    return events;
  }

  // Track player lap before step to check Grand Prix rank-out
  const int32_t prevPlayerLap = player.lap;

  // Choose opponent input and placements from the previous complete tick.
  PlayerCourse& course = session.opponents.step(session, events, dt);

  // Step player physics (or autopilot after finishing).
  const PlayerInput effectiveInput = player.finished ? computeAutoPilotInput(player, *session.track) : playerInput;

  stepPlayerPhysics(player, effectiveInput, *session.rom, *session.track, session.detonatedMines, events, dt, course);

  resolveCarCollisions(session, events);
  if (session.ghost) stepGhost(session, session.raceTicks++);
  if (player.lap > prevPlayerLap) player.lapRanks.push_back(player.rank);

  // Check Grand Prix Rank-Out on Lap Crossing ($00:9AA5)
  if (session.mode == GameMode::grand_prix &&
      (player.lap > prevPlayerLap || (player.rank >= GRAND_PRIX_FIELD_SIZE && !player.airborne)) &&
      !player.rankedOut && !player.exploded) {
    // $8F24 also ends the race at rank 20, even between lap crossings.
    const int32_t completedLapIdx = prevPlayerLap - 1;  // 0..4
    const int32_t cutoff = LAP_RANK_CUTOFFS[std::min(4, completedLapIdx)];
    if (player.rank > cutoff) {
      player.rankedOut = true;
      player.finished = true;
      events.push_back(RaceEvent{RaceEventType::rank_out, player.x, player.y, player.z, player.id, {}, {}, {}});
    }
  }

  session.events = events;
  return events;
}

std::vector<RaceEvent> resolveCarCollisionsForTest(RaceSession& session) {
  std::vector<RaceEvent> events;
  resolveCarCollisions(session, events);
  return events;
}

}  // namespace fnero
