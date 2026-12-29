#include "engine/hull_contact.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_map>

#include "rom/machine_hulls.h"

namespace fnero {
namespace {

using Point = HullPoint;
struct Corner {
  double x, y, z;
};

// Keyed by the racer or pose object, like the TS WeakMap. A stale entry for a
// reused address is harmless: it is only returned when every input matches,
// including the hull's live parts (Projection::parts), never just its address.
std::unordered_map<const void*, std::shared_ptr<const Projection>> projections;

// Monotone chain. The resulting edges wind counterclockwise, so their
// right-hand normals point out of the hull.
std::vector<Point> outline(std::vector<Point>& points) {
  std::stable_sort(points.begin(), points.end(),
                   [](const Point& a, const Point& b) { return a.x != b.x ? a.x < b.x : a.y < b.y; });
  std::vector<Point> result;
  const int count = static_cast<int>(points.size());
  for (const int direction : {1, -1}) {
    const size_t start = result.size();
    for (int i = direction > 0 ? 0 : count - 1; i >= 0 && i < count; i += direction) {
      const Point& p = points[i];
      while (result.size() >= start + 2) {
        const Point& a = result[result.size() - 2];
        const Point& b = result[result.size() - 1];
        if ((b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x) > 1e-9) break;
        result.pop_back();
      }
      result.push_back(p);
    }
    if (!result.empty()) result.pop_back();  // JS pop() on an empty array is a no-op
  }
  return result;
}

// Only the extremes of each horizontal voxel layer can appear on the
// projected outline, even when banked. Scan the volume once per model.
// Cached on the part itself (HullPart::cornersCache), which dies with it.
const std::vector<Corner>& outerCorners(const HullPart& part) {
  if (part.cornersCache) return *std::static_pointer_cast<const std::vector<Corner>>(part.cornersCache);
  const int32_t width = part.grid.width, height = part.grid.height, depth = part.grid.depth;
  const auto& cells = part.cells;
  const bool pivot = part.pivot.has_value();
  struct Column {
    double x, z;
    int32_t low, high;
  };
  std::vector<Column> columns;  // insertion order, like a Map
  std::unordered_map<int32_t, size_t> columnIndex;
  for (int32_t y = 0; y < height; y++) {
    std::vector<Point> layer;
    for (int32_t z = 0; z < depth; z++) {
      const int32_t offset = (y * depth + z) * width;
      int32_t left = 0, right = width;
      while (left < width && !cells[offset + left]) left++;
      if (left == width) continue;
      while (!cells[offset + right - 1]) right--;
      layer.push_back({double(left), double(z)});
      layer.push_back({double(right), double(z)});
      layer.push_back({double(left), double(z + 1)});
      layer.push_back({double(right), double(z + 1)});
    }
    for (const Point& p : outline(layer)) {
      const int32_t x = static_cast<int32_t>(p.x), z = static_cast<int32_t>(p.y);
      const int32_t key = z * (width + 1) + x;
      const auto found = columnIndex.find(key);
      if (found != columnIndex.end()) {
        columns[found->second].high = y + 1;
      } else {
        columnIndex.emplace(key, columns.size());
        columns.push_back({x - width / 2.0, pivot ? double(z) : z - depth / 2.0, y, y + 1});
      }
    }
  }
  auto result = std::make_shared<std::vector<Corner>>();
  for (const Column& c : columns) {
    result->push_back({c.x, double(c.low), c.z});
    result->push_back({c.x, double(c.high), c.z});
  }
  part.cornersCache = result;
  return *result;
}

struct Position {
  double x, y, z;
};

Position positionOf(const RacerState& r, HullPoses poses) {
  if (r.id >= 0 && size_t(r.id) < poses.size()) {
    const HullPose& p = poses[r.id];
    return {p.x, p.y, p.z};
  }
  return {r.x, r.y, r.z};
}

}  // namespace

std::shared_ptr<const Projection> projectHull(const FZeroRomData& rom, const RacerState& r, const HullPose* pose) {
  const Hull& hull = machineHull(rom, r.paletteIndex, r.aiIsExplosiveBumper);
  const double unit = MACHINE_WIDTH / hull.grid.width;
  const double yaw = fzeroAngleToRadians(pose ? pose->heading : hullHeading(r));
  const double angle = pose ? pose->rudderAngle : rudderAngle(r);
  const double roll = pose ? pose->visualRoll : r.visualRoll;
  const double pitch = pose ? pose->visualPitch : r.visualPitch;
  const void* key = pose ? static_cast<const void*>(pose) : static_cast<const void*>(&r);
  if (projections.size() > 1024) projections.clear();  // bound the stale addresses of old sessions
  const std::vector<HullPart>& parts = hullParts(hull);  // also creates hull.parts
  auto& slot = projections[key];
  if (slot && slot->hull == &hull && slot->parts.lock() == hull.parts && slot->yaw == yaw &&
      slot->roll == roll && slot->pitch == pitch && slot->angle == angle) {
    return slot;
  }
  const double cos = jsCos(yaw), sin = jsSin(yaw);
  const double cr = jsCos(roll), sr = jsSin(roll);
  const double cp = jsCos(pitch), sp = jsSin(pitch);
  const double c = jsCos(angle), s = jsSin(angle);
  std::vector<Point> points;
  double low = std::numeric_limits<double>::infinity(), high = -std::numeric_limits<double>::infinity();
  for (const HullPart& part : parts) {
    const auto& pivot = part.pivot;
    for (const Corner& p : outerCorners(part)) {
      const double x = pivot ? pivot->x + p.x * c + p.z * s : p.x;
      const double y = pivot ? pivot->y + p.y : p.y;
      const double z = pivot ? pivot->z + p.z * c - p.x * s : p.z;
      const double right = x * cr + y * sr;
      const double up = y * cr - x * sr;
      const double rear = z * cp + up * sp;
      const double height = up * cp - z * sp;
      low = std::min(low, height);
      high = std::max(high, height);
      points.push_back({(right * cos - rear * sin) * unit, (right * sin + rear * cos) * unit});
    }
  }
  const double lift = bankLift(roll);
  auto projected = std::make_shared<Projection>();
  projected->hull = &hull;
  projected->parts = hull.parts;
  projected->yaw = yaw;
  projected->roll = roll;
  projected->pitch = pitch;
  projected->angle = angle;
  projected->points = outline(points);
  projected->low = low * unit + lift;
  projected->high = high * unit + lift;
  slot = projected;
  return projected;
}

std::optional<HullPoint> hullContact(const FZeroRomData& rom, const RacerState& a, const RacerState& b,
                                     HullPoses poses) {
  const Position pa = positionOf(a, poses), pb = positionOf(b, poses);
  const double dx = pb.x - pa.x, dy = pb.y - pa.y;
  // Even the longest banked hull and its deflected fins fit in this radius.
  if (dx * dx + dy * dy > (2 * MACHINE_WIDTH) * (2 * MACHINE_WIDTH) || std::abs(pa.z - pb.z) > 14) return std::nullopt;
  const auto poseOf = [&](const RacerState& r) {
    return r.id >= 0 && size_t(r.id) < poses.size() ? &poses[r.id] : nullptr;
  };
  const auto first = projectHull(rom, a, poseOf(a));
  const auto second = projectHull(rom, b, poseOf(b));
  // C++ only: a degenerate (empty) outline has no edges to separate along.
  if (first->points.empty() || second->points.empty()) return std::nullopt;
  const double dz = (pb.z - pa.z) * JUMP_SCALE;
  if (dz + second->low >= first->high || dz + second->high <= first->low) return std::nullopt;
  double depth = std::numeric_limits<double>::infinity(), nx = 0, ny = 0;
  for (const int sign : {1, -1}) {
    const auto& edges = sign == 1 ? first->points : second->points;
    const auto& other = sign == 1 ? second->points : first->points;
    const Point* prev = &edges.back();
    for (const Point& p : edges) {
      const double ex = p.x - prev->x, ey = p.y - prev->y;
      const double length = jsHypot(ex, ey);
      const double x = ey / length, y = -ex / length;
      double min = std::numeric_limits<double>::infinity();
      for (const Point& q : other) min = std::min(min, x * q.x + y * q.y);
      const double overlap = x * (p.x - sign * dx) + y * (p.y - sign * dy) - min;
      if (overlap <= 1e-7) return std::nullopt;
      if (overlap < depth) {
        depth = overlap;
        nx = sign * x;
        ny = sign * y;
      }
      prev = &p;
    }
  }
  return HullPoint{nx * depth, ny * depth};
}

void solveHullContacts(const FZeroRomData& rom, std::vector<RacerState>& racers,
                       const std::function<bool(RacerState& a, RacerState& b, const HullPoint& hit)>& resolve,
                       HullPoses poses) {
  if (racers.size() < 2) return;
  for (int pass = 0; pass < 12; pass++) {
    bool moved = false;
    for (size_t i = 0; i < racers.size(); i++) {
      RacerState& a = racers[i];
      if (a.exploded || a.aiPending || a.isGhost) continue;
      for (size_t j = i + 1; j < racers.size(); j++) {
        RacerState& b = racers[j];
        if (b.exploded || b.aiPending || b.isGhost) continue;
        const auto hit = hullContact(rom, a, b, poses);
        if (hit && resolve(a, b, *hit)) moved = true;
        if (a.exploded) break;
      }
    }
    if (!moved) break;
  }
}

}  // namespace fnero
