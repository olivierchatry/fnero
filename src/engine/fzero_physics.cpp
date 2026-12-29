#include "engine/fzero_physics.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <numbers>

#include "engine/course.h"
#include "engine/wall_collision.h"

namespace fnero {
namespace {

constexpr double PI = std::numbers::pi;  // Math.PI

double sq(double v) { return v * v; }  // `v ** 2`

void pushEvent(std::vector<RaceEvent>& events, RaceEventType type, const RacerState& r, double z) {
  events.push_back(RaceEvent{type, r.x, r.y, z, r.id, {}, {}, {}});
}

}  // namespace

double hullHeading(const RacerState& r) { return r.isPlayer ? r.heading : r.visualHeading; }

double rudderAngle(const RacerState& r) {
  const double lock = r.isPlayer ? r.steerAccum / double(0x1000) : r.visualRoll / 0.32;
  return std::max(-1.0, std::min(1.0, lock)) * PI / 6;
}

double wrapAngle16(double a) {
  double r = std::fmod(a, double(ANGLE_CIRCLE));
  if (r < 0) r += ANGLE_CIRCLE;
  return r;
}

double signedAngleDiff16(double target, double current) {
  double d = wrapAngle16(target) - wrapAngle16(current);
  if (d >= ANGLE_HALF) d -= ANGLE_CIRCLE;
  if (d < -ANGLE_HALF) d += ANGLE_CIRCLE;
  return d;
}

double fzeroAngleToRadians(double angle16) { return (wrapAngle16(angle16) / ANGLE_CIRCLE) * PI * 2; }

int32_t vectorToFZeroAngle(double dx, double dy) {
  // angle 0 = (0, -1), angle 0x3000 = (+1, 0), clockwise
  const double rad = jsAtan2(dx, -dy);
  const double norm = std::fmod(std::fmod(rad / (PI * 2), 1.0) + 1, 1.0);
  return static_cast<int32_t>(std::fmod(jsRound(norm * ANGLE_CIRCLE), double(ANGLE_CIRCLE)));
}

int32_t speedToKmh(double speed16) {
  if (speed16 <= 0) return 0;
  const double v = std::min(speed16, double(0x1000));
  const double v2 = (v * v) / 2048 + v;
  return static_cast<int32_t>(std::min(999.0, std::floor((v2 * 100) / 1024)));
}

TrigSample sampleRomTrig(const FZeroRomData& rom, double angle16) {
  const double wrapped = wrapAngle16(angle16);
  const double idxF = wrapped / 256;  // 0..192
  const int32_t i0 = static_cast<int32_t>(std::floor(idxF)) % ANGLE_STEPS;
  const int32_t i1 = (i0 + 1) % ANGLE_STEPS;
  const double frac = idxF - std::floor(idxF);
  const double dx = (rom.trigSin[i0] * (1 - frac) + rom.trigSin[i1] * frac) / 128;
  const double dy = (rom.trigCos[i0] * (1 - frac) + rom.trigCos[i1] * frac) / 128;
  return {dx, dy};
}

NearestCheckpoint findNearestCheckpoint(const std::vector<Checkpoint>& checkpoints, double x, double y,
                                        int32_t hintIndex) {
  const int32_t n = static_cast<int32_t>(checkpoints.size());
  // Compare whole segments, anchored to the original hint. Mutating the
  // search origin while iterating used to skip points on hairpins. A fraction
  // belongs to its segment, even when the far endpoint is the closest point.
  int32_t segment = 0;
  double projT = 0, bestDistSq = std::numeric_limits<double>::infinity();
  const auto consider = [&](int32_t index) {
    const Checkpoint& a = checkpoints[index];
    const Checkpoint& b = checkpoints[(index + 1) % n];
    const int32_t dx = b.x - a.x, dy = b.y - a.y;
    const int64_t lengthSq = int64_t(dx) * dx + int64_t(dy) * dy;  // exact, as the TS double is
    if (!lengthSq) return;
    const double rx = x - a.x, ry = y - a.y;
    const double t = std::max(0.0, std::min(1.0, (rx * dx + ry * dy) / lengthSq));
    const double distance = sq(rx - dx * t) + sq(ry - dy * t);
    if (distance < bestDistSq || (distance == bestDistSq && t == 0)) {
      segment = index;
      projT = t;
      bestDistSq = distance;
    }
  };
  // C++ only: a positive remainder, so a short course never indexes -1 (same index for n >= 3).
  for (int32_t offset = -3; offset <= 3; offset++) consider((((hintIndex + offset) % n) + n) % n);
  if (bestDistSq > 200 * 200) {
    for (int32_t i = 0; i < n; i++) consider(i);
  }
  const Checkpoint& a = checkpoints[segment];
  const Checkpoint& b = checkpoints[(segment + 1) % n];
  const int32_t dx = b.x - a.x, dy = b.y - a.y;
  const double length = jsHypot(dx, dy);
  const double signedCross = ((y - a.y) * dx - (x - a.x) * dy) / (length != 0 ? length : 1);
  return {segment, vectorToFZeroAngle(dx, dy), bestDistSq, signedCross, projT};
}

SurfaceSample sampleTrackSurface(const DecodedTrack& track, const DetonatedMines& detonatedMines, double x, double y) {
  const int32_t tx = (toInt32(std::floor(x)) >> 3) & 1023;
  const int32_t ty = (toInt32(std::floor(y)) >> 3) & 511;
  const int32_t tileKey = ty * 1024 + tx;
  const auto mine = detonatedMines.find(tileKey);
  const int32_t tileId = mine != detonatedMines.end() ? mine->second : track.tiles[tileKey];
  return {tileId, classifyTile(tileId), tx, ty};
}

void stepPlayerPhysics(RacerState& racer, const PlayerInput& input, const FZeroRomData& rom, const DecodedTrack& track,
                       DetonatedMines& detonatedMines, std::vector<RaceEvent>& events, double dtSeconds) {
  PlayerCourse& course = advancePlayerCourse(racer, track, rom);
  stepPlayerPhysics(racer, input, rom, track, detonatedMines, events, dtSeconds, course);
}

void stepPlayerPhysics(RacerState& racer, const PlayerInput& input, const FZeroRomData& rom, const DecodedTrack& track,
                       DetonatedMines& detonatedMines, std::vector<RaceEvent>& events, double dtSeconds,
                       PlayerCourse& course) {
  const MachinePhysics& machine = rom.machines[racer.machineIndex];
  racer.pushX = racer.pushY = 0;

  // Handle exploding / destroyed machine
  if (racer.exploded) {
    racer.explodeTimer++;
    racer.speed = std::max(0, racer.speed - 0x0040);
    const TrigSample trig = sampleRomTrig(rom, racer.moveAngle);
    racer.vx = (racer.speed / 256.0) * trig.dx;
    racer.vy = (racer.speed / 256.0) * trig.dy;
    racer.x = std::fmod(racer.x + racer.vx + 8192, 8192.0);
    racer.y = std::fmod(racer.y + racer.vy + 4096, 4096.0);
    if (racer.fellOut) {
      racer.vz -= 0x0024;
      racer.z += racer.vz / 256;
    }
    return;
  }

  if (!racer.finished) racer.raceTime += dtSeconds;  // the clock stops at the line

  // 1. Sample current track tile & local track tangent
  const SurfaceSample sample = sampleTrackSurface(track, detonatedMines, racer.x, racer.y);
  racer.tileId = sample.tileId;
  racer.surface = sample.surface;
  updateWallContact(racer, course.angle, course.aim);

  const NearestCheckpoint cpInfo =
      findNearestCheckpoint(track.checkpoints, racer.x, racer.y, racer.checkpointIndex);
  racer.trackTangentAngle = cpInfo.tangentAngle;

  const double dirDiff = std::abs(signedAngleDiff16(racer.heading, cpInfo.tangentAngle));

  // 2. S-Jet Boost Activation ($00:B815)
  if (racer.boostTimer > 0) {
    racer.boostTimer--;
  } else if (input.boost && racer.boostCharges > 0 && !racer.finished) {
    racer.boostCharges--;
    racer.boostTimer = 256;  // exact 256 frames ($0CF4 wraps from 0 -> 255 -> 0)
    pushEvent(events, RaceEventType::boost_start, racer, racer.z);
  }
  const bool sJetActive = racer.boostTimer > 0;

  // 3. Dash Plate Trigger ($00:981A)
  if (!racer.airborne && sample.surface == SurfaceType::dash && !racer.dashBoostActive) {
    // Only triggers when facing roughly forward along track (within ~60 deg)
    if (dirDiff < 0x2000) {
      racer.dashBoostActive = true;
      racer.dashBoostFrames = 32;
      racer.moveAngle = racer.heading;
      pushEvent(events, RaceEventType::dash_plate, racer, racer.z);
    }
  }
  if (racer.dashBoostActive) {
    racer.dashBoostFrames--;
    if (racer.speed >= 0x0d80 || racer.dashBoostFrames <= 0) {
      racer.dashBoostActive = false;
    }
  }

  // $B619–$B6C9. A rebound across a pit strip only calls the repair
  // craft. Power is restored after it finishes its approach.
  const bool inPit = !racer.airborne && sample.surface == SurfaceType::pit;
  if (!inPit) {
    if (racer.pitApproach == 0x23) racer.pitApproach--;
    else if (racer.pitDelay > 0) racer.pitDelay--;
    else if (racer.pitApproach > 0) racer.pitApproach--;
  } else if (racer.pitApproach < 0x23) {
    if (racer.pitApproach) racer.pitDelay = 0x10;
    racer.pitApproach++;
  } else if (racer.energy < MAX_ENERGY) {
    racer.pitDelay = 0x10;
    const double prev = racer.energy;
    racer.energy = prev < 0 ? 0 : std::min(double(MAX_ENERGY), prev + machine.pitRechargeRate);
    if (std::floor(prev / 32) != std::floor(racer.energy / 32)) {
      pushEvent(events, RaceEventType::pit_heal, racer, racer.z);
    }
  }

  // 5. Land Mine Collision ($00:9D9C)
  const bool hitMine = !racer.airborne && sample.surface == SurfaceType::mine;
  if (hitMine) {
    const int32_t tileKey = sample.ty * 1024 + sample.tx;
    // $A389 replaces four 2x2 blocks with the crater at $A379. Keep
    // these per race so a rail rebound into a mine never edits the track cache.
    const int32_t left = (sample.tx & ~1) - (sample.tileId & 1) * 2;
    const int32_t top = (sample.ty & ~1) - (sample.tileId & 2);
    for (int32_t dy = 0; dy < 4; dy++) {
      for (int32_t dx = 0; dx < 4; dx++) {
        const int32_t key = ((top + dy) & 511) * 1024 + ((left + dx) & 1023);
        const int32_t offset = (dy >> 1) * 8 + (dx >> 1) * 4 + (dx & 1) * 2 + (dy & 1);
        detonatedMines[key] = rom.rawRom[0x2379 + offset];
      }
    }
    racer.energy -= machine.damageMine;
    racer.wallStunFrames = 32;
    racer.airborne = true;
    racer.airFrames = 0;
    racer.lowHop = true;
    racer.vz = 0x0100;
    racer.speed = 0x0800;
    // $9DF1–$9E61 selects a side from the incoming momentum after
    // the rebound and the quadrant of the mine that was struck.
    const int32_t incoming = ((toInt32(racer.moveAngle) >> 8) + 192 - 24) % 192;
    const int32_t index = (static_cast<int32_t>(std::floor(incoming / 12.0)) & 12) | (sample.tileId & 3);
    const int32_t kickDir = rom.rawRom[0x1e61 + index] & 0x80 ? -1 : 1;
    racer.spinVel = kickDir * (racer.isSpinning ? 0x100 : 0x200);
    racer.moveAngle = wrapAngle16(racer.moveAngle + kickDir * 0x1400);
    RaceEvent e{RaceEventType::mine_explode, racer.x, racer.y, racer.z, racer.id, {}, {}, {}};
    e.tileKey = tileKey;
    events.push_back(e);
    if (racer.energy < 0) {
      triggerExplosion(racer, false, events);
      return;
    }
  }

  // The throttle latch is set before wall stun masks the controller.
  const bool throttle = input.gas && !input.brake && !racer.finished;
  if (throttle && !racer.throttleHeld && !racer.airborne && racer.speed <= 0x700) {
    racer.recoverGrip = true;
  }
  racer.throttleHeld = throttle;

  // 6. Steering Accumulator & Turn Rate ($00:B872 & $00:B94C)
  const bool steerLeft = input.left && !input.right;
  const bool steerRight = input.right && !input.left;

  const int32_t steer = int32_t(steerRight) - int32_t(steerLeft);
  if (steer && steer != racer.steerDirection && steer == racer.strafeDirection) {
    // $B958 starts a turn from the previous shoulder slide at full lock.
    racer.steerAccum = steer * 0x0e00;
  }
  racer.strafeDirection = 0;
  if (!steer || steer != racer.steerDirection) racer.steerRamp = 0x0100;
  racer.steerDirection = steer;
  const bool bankIntoTurn = (steerLeft && input.bankLeft) || (steerRight && input.bankRight);
  const int32_t targetSteer = steer * (bankIntoTurn ? 0x1000 : 0x0e00);
  const int32_t remaining = targetSteer - racer.steerAccum;
  if (remaining != 0) {
    // Releasing a direction or its shoulder unwinds at one unit per tick.
    // Reversing direction goes through zero on the new press's ramp.
    const int32_t direction = remaining > 0 ? 1 : -1;
    const bool winding = direction == steer;
    const int32_t step = winding ? racer.steerRamp : 0x0100;
    racer.steerAccum += direction * std::min(step, std::abs(remaining));
    if (winding) racer.steerRamp += 0x1e;
  }

  const int32_t speedBucket = std::min(33, racer.speed >> 7);
  const int32_t steerHigh = racer.steerAccum >> 8;  // $B881 reads the signed high byte, including negative fractions
  int32_t turnDelta = 0;

  if (steerHigh != 0 && racer.speed > 0) {
    const int32_t turnCoeff = speedBucket < 18 ? machine.turnCurve[speedBucket]
                                               : rom.overspeedTurnCurve[std::min(15, speedBucket - 18)];
    turnDelta = ((std::abs(steerHigh) * turnCoeff) >> 1) * (steerHigh > 0 ? 1 : -1);
    // On rough terrain, turn rate is halved ($00:9460)
    if (!racer.airborne && sample.surface == SurfaceType::rough) {
      turnDelta = turnDelta / 2;  // Math.trunc
    }
  }

  // L/R Shoulder Crab-Strafe when not steering ($00:B8C5)
  const bool bankLeftOnly = input.bankLeft && !input.bankRight;
  const bool bankRightOnly = input.bankRight && !input.bankLeft;

  if (steerHigh == 0 && (bankLeftOnly || bankRightOnly)) {
    racer.strafeDirection = bankLeftOnly ? -1 : 1;
    const int32_t strafeRate = rom.strafeCurve[std::min(30, speedBucket)] << 4;
    const int32_t diffHigh =
        toInt32(signedAngleDiff16(toInt32(racer.moveAngle) & 0xff00, toInt32(racer.heading) & 0xff00)) >> 8;
    if (bankLeftOnly && diffHigh >= -6) {
      racer.moveAngle = wrapAngle16(racer.moveAngle - strafeRate);
      racer.recoverGrip = false;
    } else if (bankRightOnly && diffHigh < 6) {
      racer.moveAngle = wrapAngle16(racer.moveAngle + strafeRate);
      racer.recoverGrip = false;
    }
  }

  // 7. A deep rail contact can trigger the same spin state as ice.
  const int32_t angleDiffHigh =
      toInt32(std::abs(signedAngleDiff16(toInt32(racer.heading) & 0xff00, toInt32(racer.moveAngle) & 0xff00))) >> 8;
  if (!angleDiffHigh) racer.recoverGrip = false;
  if (!racer.isSpinning && !racer.airborne) {
    const int32_t spin = wallSpin(racer, course.fieldAngle);
    if (spin || (sample.surface == SurfaceType::slip && racer.speed >= 0x0800 && angleDiffHigh >= 0x12)) {
      racer.spinVel = spin ? spin : (signedAngleDiff16(racer.heading, racer.moveAngle) >= 0 ? 0x0140 : -0x0140);
      racer.isSpinning = true;
    }
  }

  const bool destroyed = applyWallContact(racer, machine, events, cpInfo.signedCross >= 0 ? 1 : -1);
  // $91BA masks steering, throttle and brake while the steering
  // accumulator itself keeps winding. $930B also masks large spins.
  const bool stunned = racer.wallStunFrames > 0;
  const bool spinLock = racer.isSpinning && (racer.spinVel <= 0 || racer.spinVel >= 0x80);
  const bool effectiveGas = throttle && !stunned && !spinLock;
  const bool effectiveBrake = input.brake && !stunned && !racer.finished;
  if (stunned || spinLock) turnDelta = 0;

  // 8. Slip Angle & Grip Momentum Alignment ($00:9262 & $00:9587)
  int32_t gripAlignRate;
  if (racer.isSpinning) {
    gripAlignRate = 0;
  } else if (angleDiffHigh < machine.slipAngleThreshold && !effectiveGas) {
    gripAlignRate = 0x0180;  // $92F8
  } else if (angleDiffHigh >= 0x28 || racer.recoverGrip) {
    gripAlignRate = machine.severeSlipRate << 8;
  } else if (racer.airborne) {
    gripAlignRate = 0x00a0;  // $00:92E8
  } else if (sample.surface == SurfaceType::slip && angleDiffHigh >= 8) {
    gripAlignRate = 0x0020;  // $00:92E1 — icy slide!
  } else if (racer.speed < machine.slipSpeedThreshold) {
    gripAlignRate = 0x0280;  // $00:92EF — snappy low-speed grip
  } else if (angleDiffHigh < machine.slipAngleThreshold) {
    gripAlignRate = machine.gripNormal << 3;  // $00:92CC
  } else {
    gripAlignRate = machine.gripSlide << 3;  // $00:92D1
  }

  // 9. Top Speed Cap ($00:91BA)
  int32_t topSpeedCap;
  if (racer.dashBoostActive) {
    topSpeedCap = 0x0e00;  // Dash plate (~962 km/h!)
  } else if (racer.airborne) {
    topSpeedCap = 0x0900;  // Airborne preserves momentum up to 0x0900
  } else if (sample.surface == SurfaceType::rough) {
    // Rough/dirt slows to 0x0300 normally, 0x0600 with S-Jet boost ($00:923C)
    topSpeedCap = sJetActive ? 0x0600 : 0x0300;
  } else if (racer.isSpinning) {
    topSpeedCap = 0x0780;  // $00:9255
  } else if (sJetActive) {
    topSpeedCap = 0x0900;  // S-Jet triggers +0x0100 kick below 0x0900 -> ~0x09C0 (~535 km/h)
  } else if (racer.energy < 0 || racer.energy >= LOW_ENERGY_THRESHOLD) {
    topSpeedCap = machine.topSpeed;
  } else {
    // Authentic low-power speed degradation ($00:9215)
    const int32_t deficit = toInt32(LOW_ENERGY_THRESHOLD - std::max(0.0, racer.energy)) >> 3;
    topSpeedCap = std::max(0x0400, machine.topSpeed - deficit * machine.lowPowerSlope);
  }

  // 10. Acceleration / Braking / Coasting ($00:938B & $00:946E)

  if (racer.overheatedStart && racer.speed < 0x0200) racer.overheatedStart = false;
  if (racer.wallContact & 0xe0) {
    // $93A6 holds speed on the outer rail except for overspeed drag.
    if (racer.speed > topSpeedCap) racer.speed -= machine.overspeedDecel;
  } else if (racer.overheatedStart) {
    // $B5EA forces $9425 drag until speed drops below $0200.
    racer.speed -= 0x20;
  } else if (racer.dashBoostActive) {
    // Dash plate rockets directly to 0x0E00
    racer.speed = std::min(0x0e00, racer.speed + 0x0100);
  } else if (effectiveBrake && !racer.airborne) {
    const int32_t brakeDec = rom.brakeCurve[std::min(31, racer.speed >> 7)];
    racer.speed = std::max(0, racer.speed - brakeDec);
  } else if (racer.speed > topSpeedCap) {
    // Overspeed deceleration ($00:93F8)
    racer.speed = std::max(0, racer.speed - machine.overspeedDecel);
  } else if (effectiveGas) {
    if (sJetActive && !racer.airborne && sample.surface != SurfaceType::rough) {
      // Exact S-Jet boost kick ($00:9496 -> $94BF adds +0x0100 when below 0x0900)
      racer.speed += 0x0100;
    } else if (racer.airborne && racer.airFrames < 20) {
      // Initial airborne grace frames ($00:9477: no accel first 20 air frames)
    } else if (!racer.airborne && steerHigh != 0 && racer.speed >= 0x0600 && angleDiffHigh >= 5) {
      // Exact high-speed cornering drag ($00:94A6 -> $94B4: -1 speed/frame when drifting)
      racer.speed = std::max(0, racer.speed - 1);
    } else {
      // $94C5 reads speed again after the rail penalty. A scrape can
      // move the machine into a different acceleration bucket.
      const int32_t idx = std::min(18, racer.speed >> 7);
      const int32_t baseAccel = machine.accelCurve[idx];
      // $94D5–$94FD shifts the hardware product right once. Past 90°
      // the driver substitutes a fixed negative thrust coefficient.
      const int32_t cosine = -rom.trigCos[angleDiffHigh];
      // At exactly 90 degrees the magnitude is zero but the ROM still
      // sets the negative high byte ($94EC), losing one full pixel/tick.
      const int32_t fracAdd = angleDiffHigh == 48 ? -0x10000
                              : cosine >= 0       ? (baseAccel * cosine) >> 1
                                                  : (16 * cosine) >> 1;
      const int32_t totalFrac = racer.speedFrac + fracAdd;
      const int32_t wholeAdd = totalFrac >> 8;
      racer.speedFrac = totalFrac & 0xff;
      // $93CC checks the cap before adding thrust. The next tick applies
      // the machine's overspeed drag if it went one unit over the limit.
      racer.speed += wholeAdd;
      if (racer.speed < 0) racer.speed = racer.speedFrac = 0;
    }
  } else if (!hitMine) {
    // Coasting deceleration ($00:93BE)
    racer.speed = std::max(0, racer.speed - machine.coastDecel);
  }

  // $9538 applies the spin before steering. Counter-steering is only
  // available after the wall releases the controls.
  if (racer.isSpinning || racer.spinVel != 0) {
    racer.heading = wrapAngle16(racer.heading + racer.spinVel);
    const bool counter = !stunned && jsSign(racer.spinVel) * steerHigh < 0;
    const int32_t decay = !racer.isSpinning ? 0x20 : spinLock && counter ? 8 : 2;
    // $9579 leaves the sign bit set for one tick when a negative
    // spin decays to exactly zero. The controls remain locked that tick.
    const bool signedZero = racer.spinVel == -decay;
    racer.spinVel = jsSign(racer.spinVel) * std::max(0.0, std::abs(racer.spinVel) - decay);
    if ((racer.spinVel == 0 && !signedZero) || racer.speed < 0x100) racer.isSpinning = false;
  }

  // $9501 updates facing, then $9587 aligns momentum to that new heading.
  if (racer.speed > 0) racer.heading = wrapAngle16(racer.heading + turnDelta);
  if (racer.speed == 0) {
    racer.moveAngle = racer.heading;
  } else if (gripAlignRate > 0 && !stunned && (effectiveGas || steerHigh != 0)) {
    const double diff = signedAngleDiff16(racer.heading, racer.moveAngle);
    if (std::abs(diff) <= gripAlignRate) {
      racer.moveAngle = racer.heading;
    } else {
      racer.moveAngle = wrapAngle16(racer.moveAngle + jsSign(diff) * gripAlignRate);
    }
  }

  // 11. Jump Plate & Airborne Arc ($00:9B4D - $00:9D3F)
  if (!racer.airborne && sample.surface == SurfaceType::jump && racer.speed >= 0x0100) {
    racer.airborne = true;
    racer.lowHop = false;
    racer.airFrames = 0;
    // Exact launch velocity: clamp(speed >> 1, 0x0100, 0x0480) ($00:9C02)
    racer.vz = std::max(0x0100, std::min(0x0480, racer.speed >> 1));
    if (racer.speed >= 0x0200) {
      racer.speed -= 0x0080;  // exact takeoff momentum cost ($00:9C1F)
    }
    pushEvent(events, RaceEventType::jump_launch, racer, racer.z);
  }

  if (racer.airborne) {
    racer.airFrames++;
    // Exact gravity table $00:925E: [0x20 neutral, 0x18 glide(down), 0x28 dive(up)]
    int32_t gravIdx = 0;
    racer.airPitchMode = 0;
    if (input.airGlide && !input.airDive) {
      gravIdx = 1;
      racer.airPitchMode = 1;
    } else if (input.airDive && !input.airGlide) {
      gravIdx = 2;
      racer.airPitchMode = -1;
    }
    // Over drop_void chasm, stronger gravity pulls down ($00:9C69)
    const int32_t gravity = sample.surface == SurfaceType::drop_void ? 0x38 : rom.airGravity[gravIdx];
    racer.z += racer.vz / 256;
    racer.vz -= gravity;

    if (racer.z <= 0) {
      racer.z = 0;
      // $9CA1 singles out the two boundary tiles on a full jump.
      if (sample.tileId >= 0xd0 || (!racer.lowHop && (sample.tileId == 0x69 || sample.tileId == 0xa5))) {
        triggerExplosion(racer, true, events);
        if (racer.exploded) return;
      }

      // Check landing impact ($00:9CBF): if falling fast without pulling up, bounce & lose speed!
      if (-racer.vz >= 0x0280 && !input.airGlide) {
        racer.lowHop = true;
        racer.vz = std::floor(-racer.vz / 4);
        racer.speed = std::max(0x0100, racer.speed - 0x0100);
        pushEvent(events, RaceEventType::land_hard, racer, 0);
        if (racer.vz < 0x0080) {
          racer.airborne = false;
          racer.vz = 0;
        }
      } else {
        racer.airborne = false;
        racer.vz = 0;
        pushEvent(events, RaceEventType::land_soft, racer, 0);
      }
    }
  } else {
    racer.z = 0;
    racer.vz = 0;
    racer.airPitchMode = 0;
  }

  // 12. Compute Velocity Vector & Magnet / Death Wind Push ($00:95E5 & $00:9670)
  // $95E5 indexes the 192-step table with the high byte only. Smooth
  // the rendered pose independently, never the displacement in physics.
  const TrigSample trig = sampleRomTrig(rom, toInt32(racer.moveAngle) & 0xff00);
  double vx = (racer.speed / 256.0) * trig.dx;
  double vy = (racer.speed / 256.0) * trig.dy;

  // Magnet strip / Death Wind lateral push ($00:9670)
  if (!racer.dashBoostActive &&
      (sample.surface == SurfaceType::magnet_left || sample.surface == SurfaceType::magnet_right)) {
    const int32_t tangHigh = course.fieldAngle;
    const int32_t pullHigh = sample.surface == SurfaceType::magnet_left ? (tangHigh + 0x34) % ANGLE_STEPS
                                                                        : (tangHigh - 0x2c + ANGLE_STEPS) % ANGLE_STEPS;
    const int32_t magIdx = (pullHigh >> 3) % 24;
    // $96B7 scales the signed table entries into 16.16 displacements.
    // The final rotate of the Y sign word carries into the X addition.
    const int32_t pullY = rom.magnetVecY[magIdx];
    racer.pushX = (rom.magnetVecX[magIdx] * 8 + int32_t(pullY < 0)) / 65536.0;
    racer.pushY = pullY * 8 / 65536.0;
    vx += racer.pushX;
    vy += racer.pushY;
  }

  // Axis velocity clamp ±9.0 px/frame unless boosting or airborne ($00:96F0)
  if (!racer.airborne && !racer.dashBoostActive && !sJetActive) {
    vx = std::max(-9.0, std::min(9.0, vx));
    vy = std::max(-9.0, std::min(9.0, vy));
  }

  racer.vx = vx;
  racer.vy = vy;

  // $9751 integrates the deflected velocity without a position correction.
  racer.x = std::fmod(racer.x + vx + 8192, 8192.0);
  racer.y = std::fmod(racer.y + vy + 4096, 4096.0);
  // $9966 updates the start-line gate check for the following tick.
  const int32_t row = (toInt32(racer.y) >> 8) - (track.startY >> 8);
  course.nearStart = (toInt32(racer.x) >> 8) == (track.startX >> 8) && (row == 0 || row == 1);
  if (racer.wallStunFrames > 0) racer.wallStunFrames--;
  if (racer.invulnFrames > 0) racer.invulnFrames--;
  if (destroyed) {
    triggerExplosion(racer, false, events);
    return;
  }

  // 14. Update Checkpoint & Lap Progress
  updateCheckpointAndLap(racer, track, events);

  // 15. Update Expressive 3D Visual Tilt (Roll, Pitch, Yaw)
  const double bankBonus = (bankRightOnly ? 0.22 : 0) - (bankLeftOnly ? 0.22 : 0);
  const double targetRoll = (racer.steerAccum / double(0x1000)) * 0.42 + bankBonus;
  racer.visualRoll += (targetRoll - racer.visualRoll) * 0.22;

  double targetPitch = 0;
  if (racer.airborne) {
    if (racer.airPitchMode == 1) targetPitch = 0.28;        // nose up gliding
    else if (racer.airPitchMode == -1) targetPitch = -0.26;  // nose down diving
    else targetPitch = std::max(-0.25, std::min(0.32, (racer.vz / 0x0480) * 0.32));
  } else if (racer.dashBoostActive || sJetActive) {
    targetPitch = 0.06;  // subtle nose lift on boost
  } else if (effectiveBrake) {
    targetPitch = -0.05;
  }
  racer.visualPitch += (targetPitch - racer.visualPitch) * 0.2;
}

void triggerExplosion(RacerState& racer, bool fellOut, std::vector<RaceEvent>& events) {
  // The result stands once the race is over, whatever the autopilot runs into.
  if (racer.exploded || racer.finished) return;
  racer.exploded = true;
  racer.fellOut = fellOut;
  racer.explodeTimer = 0;
  // The HUD clamps to zero, but $C9 retains the signed power deficit.
  racer.energy = std::min(0.0, racer.energy);
  pushEvent(events, fellOut ? RaceEventType::fall_void : RaceEventType::machine_explode, racer, racer.z);
}

void updateCheckpointAndLap(RacerState& racer, const DecodedTrack& track, std::vector<RaceEvent>& events) {
  const int32_t n = static_cast<int32_t>(track.checkpoints.size());
  const int32_t prevIdx = racer.checkpointIndex;
  const NearestCheckpoint info = findNearestCheckpoint(track.checkpoints, racer.x, racer.y, prevIdx);
  const int32_t newIdx = info.index;
  racer.checkpointIndex = newIdx;

  // Track passing halfway through circuit to prevent false lap triggers at start line
  if (newIdx >= std::floor(n * 0.35) && newIdx <= std::floor(n * 0.75)) {
    racer.lastPassedHalfway = true;
  }

  // The final checkpoint is the start line. Its outgoing segment starts lap progress at zero.
  const bool crossedFinish = racer.lastPassedHalfway && prevIdx >= std::floor(n * 0.8) && prevIdx != n - 1 &&
                             (newIdx == n - 1 || newIdx < n * 0.2);

  if (crossedFinish && !racer.finished) {
    const double lapDuration = racer.raceTime - racer.lapStartTime;
    racer.lapTimes.push_back(lapDuration);
    if (!racer.bestLapTime || lapDuration < *racer.bestLapTime) {
      racer.bestLapTime = lapDuration;
    }
    racer.lapStartTime = racer.raceTime;
    racer.lastPassedHalfway = false;
    racer.lap++;

    if (racer.lap <= 5) {
      // Award 1 S-Jet boost per completed lap (max 3) — exact SNES $00:9B03
      if (racer.boostCharges < 3) {
        racer.boostCharges++;
      }
      pushEvent(events, racer.lap == 5 ? RaceEventType::final_lap : RaceEventType::lap_complete, racer, racer.z);
    } else {
      racer.finished = true;
      pushEvent(events, RaceEventType::race_finish, racer, racer.z);
    }
  }

  // Monotonic race progress score for exact live standings
  // Note: at start line (before moving forward), checkpointIndex might sit at n-1; keep lap 1 starting near 0
  double normalizedCkpt = (newIdx + 1) % n + info.projT;
  if (racer.lap == 1 && !racer.lastPassedHalfway && normalizedCkpt > n * 0.85) {
    normalizedCkpt -= n;
  }
  racer.progressScore = (racer.lap - 1) * n + normalizedCkpt;
}

}  // namespace fnero
