#include "audio/race_sound.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace fnero {

int32_t enginePitch(int32_t speed) {
  return std::max(1, std::min(63, speed < 0x200 ? speed >> 6 : (speed - 0x100) >> 5));
}

namespace {

// $00:D8DB. Send one rival to the sound driver, in player-relative coordinates.
int32_t rivalEngine(const RaceSession& session) {
  const RacerState& player = *session.player;
  const double angle = player.heading * std::numbers::pi * 2 / 0xc000;
  const double sin = std::sin(angle), cos = std::cos(angle);
  double nearest = std::numeric_limits<double>::infinity();
  int32_t command = 0;
  for (const RacerState& other : session.racers) {
    if (other.isPlayer || other.aiPending || other.exploded || other.finished) continue;
    const double dx = other.x - player.x, dy = other.y - player.y;
    const double dist = dx * dx + dy * dy;
    if (dist >= nearest) continue;
    const double pan = std::floor((256 + dx * cos + dy * sin) / 16);
    const double depth = std::floor((256 + dx * sin - dy * cos) / 16);
    if (pan < 0 || pan >= 32 || depth < 0 || depth >= 24) continue;
    command = session.rom->rawRom[0x5918 + static_cast<int>(pan)] | session.rom->rawRom[0x5938 + static_cast<int>(depth)];
    nearest = dist;
  }
  return command;
}

}  // namespace

Ports RaceSound::frame(const RaceSession& session, const std::vector<RaceEvent>& events, bool gas) {
  const RacerState& p = *session.player;
  const int32_t hz = session.tickRateHz;
  if (!session.raceStarted) {
    return {1, std::max(1, session.gridRevs >> 5), 0, session.mode == GameMode::practice ? 0x96 : 0xf6};
  }
  if (p.exploded) return p.explodeTimer < hz * 1.4 ? Ports{0, 0, 0x80, 0} : Ports{3, 0, 0, 0};
  if (p.rankedOut) return {3, 0, 0, 0};
  if (p.finished) return {7, 0, 0, 0};

  // $01 includes all four start signals. Let the green light ring out.
  int32_t song = p.raceTime < (session.rom->satellaview ? 0.48 : 0.64) ? 1 : 6;  // 32 frames on both
  if (p.energy < LOW_ENERGY_THRESHOLD) {
    const int32_t period = p.energy < 0x100 ? 16 : 32;
    if (session.frameCount % period < 8) song |= 0x40;
  }
  // $A8D0 is a one-shot rank cue. Wait for a sustained pass and
  // coalesce the cluster of changes when the grid launches side by side.
  if (session.mode == GameMode::grand_prix) {
    if (p.rank != pendingRank) {
      pendingRank = p.rank;
      stableTicks = 0;
    }
    stableTicks++;
    if (p.raceTime < 1 || !announcedRank) announcedRank = p.rank;
    if (p.rank != announcedRank && stableTicks >= hz * 0.4 && p.raceTime - lastChime >= 2.5) {
      announcedRank = p.rank;
      lastChime = p.raceTime;
      song |= 0x20;
    }
  }

  const int32_t slip = toInt32(std::abs(signedAngleDiff16(p.heading, p.moveAngle))) >> 8;
  int32_t effects = 0;
  if (p.surface == SurfaceType::rough || p.isSpinning || p.dashBoostActive || p.speed > 0x900) effects = 0x30;
  else if (p.boostTimer > 0 || p.airborne || slip >= session.rom->machines[p.machineIndex].slipAngleThreshold) effects = 0x20;
  else if (slip && p.speed >= 0x500) effects = 0x10;

  for (const RaceEvent& event : events) {
    if (event.racerId != p.id) continue;
    switch (event.type) {
      case RaceEventType::car_bump: impact = 1; impactTime = 2; break;
      case RaceEventType::wall_slam: impact = 3; impactTime = 2; break;
      case RaceEventType::rail_scrape: effects = 0x30; break;
      case RaceEventType::mine_explode:
      case RaceEventType::land_hard: impact = 8; impactTime = 2; break;
      case RaceEventType::land_soft: landing = 12; break;
      case RaceEventType::final_lap: lapSignal = 108; break;
      case RaceEventType::lap_complete: lapSignal = 22; break;
      default: break;
    }
  }
  if (impactTime > 0) {
    effects |= impact;
    impactTime--;
  }
  if (landing > 0 || (p.surface == SurfaceType::pit && !p.airborne)) effects |= 0x40;
  if (landing > 0) landing--;

  int32_t engine = enginePitch(p.speed) | (gas ? 0x80 : 0);
  if (lapSignal > 0) {
    engine |= 0x40;
    lapSignal -= 50.0 / hz;
  }
  return {song, engine, effects, rivalEngine(session)};
}

}  // namespace fnero
