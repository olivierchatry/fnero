#include "engine/course.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>

#include "engine/fzero_physics.h"

namespace fnero {

int32_t courseHeading(const FZeroRomData& rom, int32_t dx, int32_t dy) {
  const int32_t sign = int32_t(dx < 0) | (int32_t(dy < 0) << 1);
  const int32_t x = std::abs(dx), y = std::abs(dy);
  if (!x || !y) return rom.rawRom[0x68af + (!y ? 1 + 2 * sign : sign)];
  if (x == y) return rom.rawRom[0x68b3 + sign];
  const int32_t shortSide = std::min(x, y), longSide = std::max(x, y);
  const int32_t bucket = longSide < 2 * shortSide ? 2 : longSide < 4 * shortSide ? 1 : 0;
  return rom.rawRom[0x68b7 + (sign + (x > y ? 4 : 0)) * 3 + bucket];
}

bool passedGate(const Checkpoint& cp, const RacerState& p) {
  const int32_t dir = cp.flags & 7;
  return (cp.x - std::floor(p.x)) * normalX[dir] + (cp.y - std::floor(p.y)) * normalY[dir] <= 0;
}

PlayerCourse& advancePlayerCourse(RacerState& p, const DecodedTrack& track, const FZeroRomData& rom) {
  PlayerCourse& route = p.course;
  if (p.exploded || p.finished) return route;
  route.clock = (route.clock + 1) & 255;
  const auto& points = track.checkpoints;
  const int32_t n = static_cast<int32_t>(points.size());
  const double x = std::floor(p.x), y = std::floor(p.y);
  // An index outside the map reads `undefined` in TS, which equals no tile.
  const int64_t key = int64_t(toInt32(y) >> 3) * 1024 + (toInt32(x) >> 3);
  const int32_t tile = key >= 0 && key < int64_t(track.tiles.size()) ? track.tiles[key] : -1;
  const bool alternate = route.alternate;
  if (tile == 0x69 || tile == 0xc0) route.alternate = false;
  if (tile == 0xa5 || tile == 0xc1) route.alternate = true;
  const auto point = [&](int32_t gate) -> const Checkpoint& {
    const int32_t index = ((gate % n) + n) % n;
    const Checkpoint& cp = points[index];
    if (route.alternate && (cp.flags & 0x20)) {
      int32_t fork = -1;
      for (int32_t i = 0; i < n; i++) {
        if (points[i].flags & 0x20) {
          fork = i;
          break;
        }
      }
      const int32_t alt = index - fork;
      if (alt >= 0 && alt < int32_t(track.altCheckpoints.size())) return track.altCheckpoints[alt];
      return cp;
    }
    return cp;
  };

  // Recover the gate when the racer has been relocated by several segments.
  const int32_t index = (p.checkpointIndex + 1) % n;
  const int32_t nearest =
      (p.lap - 1) * n + index - (p.lap == 1 && !p.lastPassedHalfway && index > n * 0.85 ? n : 0);
  const bool relocated = std::abs(nearest - route.gate) > 2;
  if (relocated) route.gate = nearest;
  const auto angleAt = [&](int32_t gate) {
    const Checkpoint& cp = point(gate);
    int32_t prevX, prevY;
    if (gate % n == 0) {
      prevX = track.startX;
      prevY = track.startY;
    } else {
      const Checkpoint& prev = point(gate - 1);
      prevX = prev.x;
      prevY = prev.y;
    }
    return courseHeading(rom, cp.x - prevX, cp.y - prevY);
  };
  route.angle = angleAt(route.gate);
  if (relocated) route.fieldAngle = route.angle;
  if (alternate != route.alternate) route.fieldAngle = angleAt(route.gate - 1);
  const int32_t delta = std::abs((toInt32(p.moveAngle) >> 8) - route.angle);
  const int32_t error = std::min(delta, 192 - delta);
  p.reverseWarning = error >= (p.reverseWarning ? 0x18 : 0x48);

  const bool forward = route.nearStart ? !p.reverseWarning : !!(route.clock & 1);
  const int32_t gate = forward ? route.gate : route.gate - 1;
  const Checkpoint& cp = point(gate);
  if (passedGate(cp, p) == forward) {
    route.gate += forward ? 1 : -1;
    route.angle = angleAt(route.gate);
    route.fieldAngle = forward ? route.angle : angleAt(route.gate - 1);
    if (route.gate < -1) route.gridY = points[n - 1].y;
  } else if (forward != p.reverseWarning) {
    const int32_t targetY = gate == -1 ? route.gridY : cp.y;
    route.aim = courseHeading(rom, cp.x - static_cast<int32_t>(x), targetY - static_cast<int32_t>(y));
  }
  return route;
}

}  // namespace fnero
