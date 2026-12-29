#include "engine/cpu_driver.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <numbers>

#include "engine/course.h"
#include "engine/fzero_race.h"
#include "engine/wall_collision.h"

namespace fnero {
namespace {

std::vector<Target> makeLine(const DecodedTrack& track, const FZeroRomData& rom, int32_t line, int32_t offset,
                             bool alternate) {
  const auto& checkpoints = track.checkpoints;
  const int32_t count = static_cast<int32_t>(checkpoints.size());
  int32_t fork = -1;
  for (int32_t i = 0; i < count; i++) {
    if (checkpoints[i].flags & 0x20) {
      fork = i;
      break;
    }
  }
  std::vector<Checkpoint> points;
  for (int32_t i = 0; i < count; i++) {
    Checkpoint cp = checkpoints[i];
    if (alternate && fork >= 0 && (cp.flags & 0x20)) {
      const auto& alt = track.altCheckpoints;
      const bool skip = !alt.empty() && fork > 0 && alt[0].x == checkpoints[fork - 1].x &&
                        alt[0].y == checkpoints[fork - 1].y;
      const int32_t index = i - fork + (skip ? 1 : 0);
      if (index >= 0 && index < int32_t(alt.size())) cp = alt[index];
    }
    points.push_back(cp);
  }
  std::vector<Target> targets;
  for (int32_t i = 0; i < count; i++) {
    const Checkpoint& cp = points[i];
    Target target = cpuTarget(rom, cp, line, offset);
    const Checkpoint& prev = points[(i + count - 1) % count];
    target.angle = courseHeading(rom, cp.x - prev.x, cp.y - (i ? prev.y : track.startY));
    // Keep an extra grid lane from putting the target inside a rail on
    // narrower roads. Gate flags with bit 3 can deliberately span a jump.
    if (!(cp.flags & 8) && !onRoad(track, target.x, target.y)) {
      if (onRoad(track, cp.x, cp.y)) {
        target.x = cp.x;
        target.y = cp.y;
      } else {
        // At a fork the centre of the checkpoint can be on the divider
        // or inside a hole. Prefer the side entered by the previous segment.
        const int32_t dir = cp.flags & 7;
        const int32_t side = (prev.y - cp.y) * normalX[dir] - (prev.x - cp.x) * normalY[dir];
        const int32_t first = side > 0 ? 1 : side < 0 ? -1 : 1;
        for (const int32_t sign : {first, -first}) {
          for (int32_t d = 8; d <= 96; d += 8) {
            const int32_t x = cp.x - normalY[dir] * d * sign;
            const int32_t y = cp.y + normalX[dir] * d * sign;
            if (onRoad(track, x, y) && onRoad(track, x + 8, y) && onRoad(track, x - 8, y)) {
              target.x = x;
              target.y = y;
              break;
            }
          }
          if (onRoad(track, target.x, target.y)) break;
        }
      }
    }
    targets.push_back(target);
  }
  return targets;
}

constexpr double PI = std::numbers::pi;

}  // namespace

int32_t classOf(Difficulty difficulty) { return classes[static_cast<size_t>(difficulty)]; }

bool onRoad(const DecodedTrack& track, double x, double y) {
  if (x < 0 || x >= 8192 || y < 0 || y >= 4096) return false;
  const SurfaceType type = classifyTile(track.tiles[(toInt32(y) >> 3) * 1024 + (toInt32(x) >> 3)]);
  return type != SurfaceType::void_ && type != SurfaceType::drop_void && type != SurfaceType::rail_inner &&
         type != SurfaceType::rail_outer;
}

Target cpuTarget(const FZeroRomData& rom, const Checkpoint& cp, int32_t line, int32_t offset) {
  const int32_t instruction = line == 0 ? cp.aiParam1 : line == 1 ? cp.aiParam2 : cp.aiParam3;
  const int32_t direction = cp.flags & 7;
  const int32_t side = instruction & 0x80 ? -1 : instruction & 0x40 ? 1 : 0;
  constexpr int32_t scales[4] = {2, 1, 3, 4};
  const int32_t scale = scales[(instruction >> 2) & 3];
  const int32_t delta = side * scale + (cp.flags & 0x40 ? 0 : offset);
  const auto axis = [&](int32_t start) { return int32_t(int8_t(rom.rawRom[start + direction * 2])); };
  return {cp.x + axis(0x658d) * delta, cp.y + axis(0x659d) * delta, cp.flags, instruction, 0};
}

Mode7View mode7View(const RacerState& r, const RaceSession& session) {
  const RacerState& player = *session.player;
  const FZeroRomData& rom = *session.rom;
  const int32_t angle = toInt32(player.heading) >> 8;
  const double dx = std::floor(r.x) - std::floor(player.x), dy = std::floor(r.y) - std::floor(player.y);
  const double fx = rom.trigSin[angle] / 128.0, fy = rom.trigCos[angle] / 128.0;
  const double along = std::trunc(dx * fx) + std::trunc(dy * fy);
  const double across = std::trunc(dy * fx) - std::trunc(dx * fy);
  const double depth = 0x27f - along;
  bool visible = false;
  if (depth >= 0 && depth < 0x292) {
    const int32_t row = rom.rawRom[0x4ed00 + static_cast<int32_t>(depth)];
    const int32_t scale = rom.rawRom[0x4ec00 + 255 - row];
    const double lateral = std::trunc(across * scale / 64);
    visible = lateral >= -160 && lateral < 160;
  }
  // $D950 squares each truncated component separately, saturating at $FFFF.
  const int32_t a = toInt32(std::abs(along)) >> 3, b = toInt32(std::abs(across)) >> 3;
  const double distance = std::min(double(0xffff), double(a) * a + double(b) * b);
  return {visible, static_cast<int32_t>(distance)};
}

CpuDriver::CpuDriver(const FZeroRomData& rom, const DecodedTrack& track, const RacerState& racer,
                     Difficulty difficulty, bool practice)
    : carClass(classOf(difficulty)), master(difficulty == Difficulty::master), traffic(!racer.isHeroRival), gridY(racer.y), followLane(practice) {
  const int32_t line = traffic ? 1 + racer.machineIndex : 0;
  // $E410 applies the extra offset to physical slots 2 and 3 regardless
  // of which rival or bumper currently occupies them.
  constexpr int32_t offsets[5] = {0, 1, -1, 0, 0};
  const int32_t offset = practice ? 0 : offsets[racer.id];
  targets = makeLine(track, rom, line, offset, racer.id == 2);
  targetIndex = (racer.checkpointIndex + 1) % static_cast<int32_t>(targets.size());
}

void CpuDriver::stage(RacerState& r, const RaceSession& session, int32_t gate, const CpuDriver& previous) {
  starting = false;
  this->gate = gate;
  const int32_t n = static_cast<int32_t>(targets.size());
  targetIndex = ((gate % n) + n) % n;
  r.checkpointIndex = (targetIndex + n - 1) % n;
  r.lap = static_cast<int32_t>(std::floor(double(gate) / n)) + 1;
  r.lastPassedHalfway = targetIndex >= n / 2;
  const Target goal = target();
  selectSettings(r, session, goal.instruction);
  // Input for this tick was calculated before the slot was reassigned.
  turn = jsSign(previous.turn) * turnRate;
  accelerate = previous.accelerate;
  r.heading = wrapAngle16(r.heading + turn);
  r.moveAngle = r.heading;
  r.speed = accelerate ? 16 : 0;
  const int32_t angle = toInt32(r.heading) >> 8;
  const FZeroRomData& rom = *session.rom;
  const double x = r.x + r.speed * rom.trigSin[angle] / 32768.0;
  const double y = r.y + r.speed * rom.trigCos[angle] / 32768.0;
  r.x = goal.x + (x - std::floor(x));
  r.y = goal.y + (y - std::floor(y));
  r.visualHeading = goal.angle << 8;
  r.visualPitch = r.visualRoll = 0;
  r.z = r.vz = r.vx = r.vy = r.spinVel = 0;
  r.airFrames = 0;
  r.airborne = r.isSpinning = r.finished = r.exploded = r.fellOut = false;
  r.invulnFrames = r.wallContact = r.wallStunFrames = 0;
  r.lapTimes.clear();
  r.bestLapTime.reset();
  r.lapStartTime = r.raceTime;
  r.aiPending = true;
}

void CpuDriver::release(RacerState& r, const RaceSession& session) {
  // $E295 sets the angle and speed high bytes. The neutral input on this
  // first tick costs four speed units before normal steering resumes.
  const FZeroRomData& rom = *session.rom;
  const int32_t angle = target().angle;
  r.heading = r.moveAngle = r.visualHeading = (angle << 8) | (toInt32(r.heading) & 255);
  r.speed = r.aiStationary ? 0 : (0x800 | (r.speed & 255)) - 4;
  r.vx = r.speed * rom.trigSin[angle] / 32768.0;
  r.vy = r.speed * rom.trigCos[angle] / 32768.0;
  avoidGap(r, session, target());
  r.x += r.vx;
  r.y += r.vy;
  r.aiPending = false;
}

void CpuDriver::selectSettings(const RacerState& r, const RaceSession& session, int32_t instruction) {
  const auto& data = session.rom->rawRom;
  const int32_t level = carClass;
  const int32_t speed = instruction & 3;
  const int32_t steering = (instruction >> 4) & 3;
  const int32_t group = !traffic ? 0 : r.aiLapped ? 2 : 1;
  turnRate = data[0x17b71 + group * 12 + level * 4 + steering] << 4;
  if (traffic && master && !r.aiLapped) {
    // $E504: Master traffic drives on the rival table, and its top setting
    // is flat out unless the player is down the order ($E515).
    speedLimit = speed != 3                   ? data[0x17b38 + level * 3 + speed] << 4
                 : session.player->rank < 8 ? 0x900
                                            : data[0x17b20 + level * 8 + 7] << 4;
  } else if (traffic) {
    const int32_t row = r.aiLapped ? 2 + r.machineIndex : int32_t(session.player->rank >= 7);
    speedLimit = data[0x17b41 + level * 16 + row * 4 + speed] << 4;
  } else if (speed != 3) {
    speedLimit = data[0x17b38 + level * 3 + speed] << 4;
  } else if (master) {
    speedLimit = 0x900;  // $E4A6
  } else {
    // $E2C4 ranks the three rivals separately. $D430 selects the laps
    // with a two-tier bonus, and $E4B2 accounts for the gap to the player.
    const int32_t trackInLeague = session.track->meta.trackInLeague;
    const int32_t leagueIndex = session.track->meta.leagueIndex;
    const int32_t laps = data[0x17b95 + data[0x17ffa + leagueIndex] + level * 5 + trackInLeague];
    const int32_t bonus = laps & (1 << ((r.lap - 1) & 31)) ? 2 : 0;
    int32_t ahead = 0, heroes = 0;
    for (const RacerState& other : session.racers) {
      if (!other.isHeroRival) continue;
      heroes++;
      if (other.rank < r.rank) ahead++;
    }
    const int32_t base = heroes == 1 && session.player->rank >= 3                  ? 0
                         : heroes == 2 && session.opponents.localPlace() >= 3 ? 2
                                                                                : 4;
    const Mode7View view = mode7View(r, session);
    const bool behind = !(r.rank < session.player->rank);
    const int32_t adjustment = view.visible ? 0 : behind ? 1 : -2;
    const int32_t tier = base - 2 * ahead + bonus + adjustment;
    // $E4CE: a rival far behind, off screen ($11A1 = $FF), goes flat out.
    speedLimit = !view.visible && behind && view.distance >= 0xff00
                     ? 0x900
                     : data[0x17b20 + level * 8 + std::max(0, std::min(7, tier))] << 4;
  }
}

void CpuDriver::prepare(RacerState& r, const RaceSession& session, std::vector<RaceEvent>& events, double dt) {
  const FZeroRomData& rom = *session.rom;
  r.raceTime += dt;
  if (r.invulnFrames) r.invulnFrames--;
  if (r.aiStationary) return;
  const int32_t n = static_cast<int32_t>(targets.size());
  const double x = std::floor(r.x), y = std::floor(r.y);
  const Target* goal = &targets[targetIndex];
  const int32_t dir = goal->flags & 7;
  const double dx = goal->x - x, dy = std::floor(starting ? gridY : goal->y) - y;
  int32_t desired;
  if (dx * normalX[dir] + dy * normalY[dir] <= 0) {
    // $E31C tests the gate just crossed. Keep the launch lane until
    // the first unflagged gate has actually been passed.
    const bool clearOfGrid = traffic ? targetIndex == n - 1 : !(goal->flags & 0x10);
    gate++;
    targetIndex = (targetIndex + 1) % n;
    goal = &targets[targetIndex];
    if (!starting || clearOfGrid) {
      starting = false;
      selectSettings(r, session, goal->instruction);
    }
    desired = starting && !followLane ? 0x10 : goal->angle;
  } else {
    desired = courseHeading(rom, static_cast<int32_t>(dx), static_cast<int32_t>(dy));
  }

  const SurfaceSample surf = sampleTrackSurface(*session.track, session.detonatedMines, r.x, r.y);
  r.surface = surf.surface;
  r.tileId = surf.tileId;
  updateWallContact(r, goal->angle, desired);

  // $DE55 produces controller bits from the high byte of the heading.
  const int32_t diff = toInt32(signedAngleDiff16(desired << 8, toInt32(r.heading) & 0xff00)) >> 8;
  double turn = diff >= 2 ? turnRate : diff < -2 ? -turnRate : 0;
  const Target& next = targets[(targetIndex + 1) % n];
  const bool straight = followLane && goal->angle == next.angle && (goal->angle % 48 == 0);
  if (straight) {
    // On a straight, a one-pixel error can toggle the octant lookup
    // between two opposing turn commands. Aim along the lane past the
    // gate so small errors converge gradually, even while overtaking.
    const int32_t lane = goal->angle << 8;
    const int32_t nx = normalX[goal->flags & 7], ny = normalY[goal->flags & 7];
    const double rx = goal->x - r.x, ry = (starting ? gridY : goal->y) - r.y;
    const double forward = std::max(160.0, rx * nx + ry * ny);
    const double lateral = ry * nx - rx * ny;
    const double correction = jsAtan2(lateral, forward) * 0xc000 / (2 * PI);
    turn = std::max(double(-turnRate), std::min(double(turnRate), signedAngleDiff16(lane + correction, r.heading)));
  }
  this->turn = turn;
  accelerate = r.speed <= speedLimit;
  this->straight = straight;
  progress(r, events);
}

void CpuDriver::move(RacerState& r, const RaceSession& session) {
  const FZeroRomData& rom = *session.rom;
  const DecodedTrack& track = *session.track;
  if (r.aiStationary) return;
  const double turn = this->turn;
  const bool straight = this->straight;
  const Target goal = target();
  const int32_t n = static_cast<int32_t>(targets.size());
  const Target previous = targets[(targetIndex + n - 1) % n];
  // $98BA: CPU machines use the same reflection with a shorter
  // lockout and their own speed threshold. Their power is unaffected.
  if (r.wallContact) {
    if (r.wallContact & 0xe0) r.wallStunFrames = 4;
    if (r.speed >= 0x500) r.speed -= 0x10;
  }
  const bool stunned = r.wallStunFrames > 0;
  const int32_t cap = r.surface == SurfaceType::rough && !r.airborne ? 0x300 : 0x900;
  const int32_t bucket = std::min(18, r.speed >> 7);
  if (!r.airborne && r.surface == SurfaceType::dash) {
    r.speed = std::min(0xe00, r.speed + 0x100);
  } else if (r.wallContact & 0xe0) {
    if (r.speed > cap) r.speed -= 0x18;
  } else if (!stunned && !accelerate) {
    r.speed = std::max(0, r.speed - rom.brakeCurve[std::min(31, r.speed >> 7)]);
  } else if (r.speed > cap) {
    r.speed -= 0x18;
  } else if (stunned) {
    r.speed = std::max(0, r.speed - 4);
  } else {
    const int32_t slip =
        toInt32(std::abs(signedAngleDiff16(toInt32(r.heading) & 0xff00, toInt32(r.moveAngle) & 0xff00))) >> 8;
    // $E334 switches to $02:CA37 (Falcon curve) after the launch.
    const int32_t machine = starting && !traffic ? r.machineIndex : 0;
    const int32_t accel = rom.machines[machine].accelCurve[bucket];
    const int32_t cosine = -rom.trigCos[slip];
    const int32_t thrust = r.speedFrac + (((cosine < 0 ? 16 : accel) * cosine) >> 1);
    r.speed = std::max(0, r.speed + (thrust >> 8));
    r.speedFrac = thrust & 0xff;
  }

  if (r.isSpinning) {
    r.spinVel *= 0.88;
    if (std::abs(r.spinVel) < 0x20) r.isSpinning = false;
  }
  r.heading = wrapAngle16(r.heading + (stunned ? 0 : turn) + (r.isSpinning ? r.spinVel : 0));
  if (!stunned) {
    const double grip = signedAngleDiff16(r.heading, r.moveAngle);
    r.moveAngle = wrapAngle16(r.moveAngle + std::max(-640.0, std::min(640.0, grip)));
  }

  if (!r.airborne && r.surface == SurfaceType::jump && r.speed >= 0x100) {
    r.airborne = true;
    r.airFrames = 0;
    r.vz = std::max(0x100, std::min(0x480, r.speed >> 1));
    gravity = rom.airGravity[1];
    // On mandatory jumps the gates mark both sides of the gap. Slower
    // traffic needs a longer glide to reach the far end of the landing pad.
    const Target& end = targets[(targetIndex + 1) % n];
    if ((goal.flags & end.flags & 8) && !onRoad(track, (goal.x + end.x) / 2.0, (goal.y + end.y) / 2.0)) {
      const double distance = jsHypot(end.x - r.x, end.y - r.y) + 32;
      const double ticks = std::ceil(distance * 256 / r.speed);
      gravity = std::min(gravity, 2 * r.vz / ticks);
    }
  }
  const int32_t angle = toInt32(r.moveAngle) >> 8;
  r.vx = r.speed * rom.trigSin[angle] / 32768.0;
  r.vy = r.speed * rom.trigCos[angle] / 32768.0;
  if (straight) {
    const TrigSample t = sampleRomTrig(rom, r.moveAngle);
    r.vx = r.speed * t.dx / 256;
    r.vy = r.speed * t.dy / 256;
  }
  if (r.airborne) {
    r.airFrames++;
    // When crossing a second obstacle on descent (e.g. Red Canyon),
    // flare the nose until the next step can touch down on solid ground.
    if (r.vz < 0 && !onRoad(track, r.x + r.vx, r.y + r.vy)) {
      r.vz = std::max(r.vz, -r.z * 64);
    }
    r.z += r.vz / 256;
    r.vz -= gravity;
    if (r.z <= 0) {
      r.z = r.vz = 0;
      r.airborne = false;
    }
  }
  if (stunned) r.wallStunFrames--;
  if (!r.airborne) avoidGap(r, session, goal);
  r.x += r.vx;
  r.y += r.vy;
  bank(r, previous, goal);
  r.visualPitch += ((r.airborne ? r.vz / 0x480 * 0.28 : 0) - r.visualPitch) * 0.2;
}

void CpuDriver::bank(RacerState& r, const Target& previous, const Target& goal) {
  const Target& next = targets[(targetIndex + 1) % targets.size()];
  // Once a bumper has merged, face along the lane instead of retaining
  // the diagonal from its old lane for the remainder of the straight.
  const bool aligned = (goal.y == next.y && std::abs(r.y - goal.y) < 2) ||
                       (goal.x == next.x && std::abs(r.x - goal.x) < 2);
  const int32_t tangent = starting ? 0x3000
                          : aligned ? vectorToFZeroAngle(next.x - goal.x, next.y - goal.y)
                                    : vectorToFZeroAngle(goal.x - previous.x, goal.y - previous.y);
  const double error = signedAngleDiff16(r.heading, tangent);
  const double yaw = tangent + jsSign(error) * std::max(0.0, std::abs(error) - 0x300);
  const double delta = signedAngleDiff16(yaw, r.visualHeading);
  r.visualHeading = wrapAngle16(r.visualHeading + delta * (r.isSpinning ? 0.65 : 0.23));
  const double bank = jsSign(delta) * std::max(0.0, std::abs(delta) - 0x200) / 0x600;
  const double target = std::max(-1.0, std::min(1.0, bank)) * 0.32;
  r.visualRoll += (target - r.visualRoll) * 0.16;
}

void CpuDriver::avoidGap(RacerState& r, const RaceSession& session, const Target& goal) {
  const DecodedTrack& track = *session.track;
  const FZeroRomData& rom = *session.rom;
  const auto supported = [&](double x, double y) {
    if (x < 0 || x >= 8192 || y < 0 || y >= 4096) return false;
    const int32_t tile = track.tiles[(toInt32(y) >> 3) * 1024 + (toInt32(x) >> 3)];
    return tile < 0xd0 && tile != 0xa6;
  };
  if (supported(r.x + r.vx, r.y + r.vy)) return;
  const int32_t bearing = vectorToFZeroAngle(goal.x - r.x, goal.y - r.y);
  double best = std::numeric_limits<double>::infinity();
  int32_t chosen = -1;
  for (int32_t i = 0; i < 192; i += 4) {
    const double vx = r.speed * rom.trigSin[i] / 32768.0, vy = r.speed * rom.trigCos[i] / 32768.0;
    if (!supported(r.x + vx, r.y + vy) || !supported(r.x + 2 * vx, r.y + 2 * vy)) continue;
    // Beside a gap the only way back to the road may run along the rail.
    const double score = std::abs(signedAngleDiff16(i << 8, bearing)) +
                         0.6 * std::abs(signedAngleDiff16(i << 8, r.moveAngle)) +
                         (onRoad(track, r.x + vx, r.y + vy) ? 0 : 0x6000) +
                         (onRoad(track, r.x + vx * 4, r.y + vy * 4) ? 0 : 0x2000);
    if (score < best) {
      best = score;
      chosen = i;
    }
  }
  if (chosen < 0) {
    r.vx = r.vy = 0;
    return;
  }
  r.moveAngle = r.heading = chosen << 8;
  r.vx = r.speed * rom.trigSin[chosen] / 32768.0;
  r.vy = r.speed * rom.trigCos[chosen] / 32768.0;
}

void CpuDriver::progress(RacerState& r, std::vector<RaceEvent>& events) {
  const int32_t n = static_cast<int32_t>(targets.size());
  const Target& a = targets[(targetIndex + n - 1) % n];
  const Target& b = targets[targetIndex];
  const int32_t dx = b.x - a.x, dy = b.y - a.y;
  const int64_t lengthSq = int64_t(dx) * dx + int64_t(dy) * dy;  // exact, as the TS double is
  const double t = ((r.x - a.x) * dx + (r.y - a.y) * dy) / double(lengthSq ? lengthSq : 1);
  r.trackTangentAngle = vectorToFZeroAngle(dx, dy);
  r.checkpointIndex = (targetIndex + n - 1) % n;
  if (targetIndex == n / 2) r.lastPassedHalfway = true;
  if (targetIndex == 0 && r.lastPassedHalfway && !r.finished) {
    r.lapTimes.push_back(r.raceTime - r.lapStartTime);
    r.lapStartTime = r.raceTime;
    r.lastPassedHalfway = false;
    r.lap++;
    if (r.lap > 5) {
      r.finished = true;
      events.push_back(RaceEvent{RaceEventType::race_finish, r.x, r.y, r.z, r.id, {}, {}, {}});
    }
  }
  const bool beforeLine = r.lap == 1 && !r.lastPassedHalfway && targetIndex > n * 0.85;
  r.progressScore = (r.lap - 1) * n + targetIndex - (beforeLine ? n : 0) + std::max(0.0, std::min(1.0, t));
}

}  // namespace fnero
