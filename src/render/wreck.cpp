#include "render/wreck.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/packing.hpp>
#include <limits>
#include <numbers>

#include "render/object3d.h"

namespace fnero {

namespace {

constexpr double PI = std::numbers::pi;
constexpr double GRAVITY = 22;
constexpr int HEAT_STEPS = 32, HEAT_ROWS = 8;
constexpr double REACTOR = 0.98;  // it goes last, as time starts again
// Then it coughs and dies: when, and how strongly.
constexpr std::array<glm::dvec2, 3> COUGHS{{{1.75, 1.0}, {2.35, 0.6}, {3.15, 0.3}}};

/** Speed of time for the debris: full in the blast, then it nearly stops, then everything falls. */
double pace(double age) { return 1 - 0.82 * glm::smoothstep(0.10, 0.24, age) * (1 - glm::smoothstep(0.85, 1.45, age)); }

uint32_t hash(uint32_t x, uint32_t y, uint32_t z) {
  uint32_t h = x * 73856093u ^ y * 19349663u ^ z * 83492791u;
  h = (h ^ (h >> 13)) * 1274126177u;
  return h ^ (h >> 16);
}

}  // namespace

glm::vec3 heatColor(double heat) {
  const double h = std::max(0.0, heat);
  return glm::vec3(4.6 * std::pow(h, 1.6), 3.5 * std::pow(h, 3.0), 1.7 * std::pow(h, 7.0));
}

glm::dmat4 streakMatrix(const glm::dvec3& pos, const glm::dvec3& v, double thick, double exposure) {
  const double speed = glm::length(v);
  const glm::dvec3 z = speed > 1e-6 ? v / speed : glm::dvec3(0, 0, 1);
  const glm::dvec3 x = glm::normalize(glm::cross(std::abs(z.y) > 0.9 ? glm::dvec3(1, 0, 0) : glm::dvec3(0, 1, 0), z));
  return glm::dmat4(glm::dvec4(x * thick, 0), glm::dvec4(glm::cross(z, x) * thick, 0), glm::dvec4(z * (thick + speed * exposure), 0), glm::dvec4(pos, 1));
}

WreckParts breakHull(const Hull& hull, double voxel) {
  // Twice as coarse: a solid cell wherever the hull has a voxel, in the paint of the outermost one.
  const auto [W, H, D, unit] = hull.grid;
  const auto fine = [&](int x, int y, int z) -> uint32_t {
    return x < 0 || y < 0 || z < 0 || x >= W || y >= H || z >= D ? 0 : hull.cells[(size_t(y) * D + z) * W + x];
  };
  const int w = (W + 1) / 2, h = (H + 1) / 2, d = (D + 1) / 2;
  const auto index = [&](int x, int y, int z) { return (size_t(y) * d + z) * w + x; };
  constexpr std::array<glm::ivec3, 6> SIDES{{{-1, 0, 0}, {1, 0, 0}, {0, -1, 0}, {0, 1, 0}, {0, 0, -1}, {0, 0, 1}}};
  std::vector<uint32_t> cells(size_t(w) * h * d);
  for (int y = 0; y < H; y++)
    for (int z = 0; z < D; z++)
      for (int x = 0; x < W; x++) {
        const uint32_t c = fine(x, y, z);
        if (!c) continue;
        uint32_t& cell = cells[index(x / 2, y / 2, z / 2)];
        const bool skin = std::any_of(SIDES.begin(), SIDES.end(), [&](const glm::ivec3& s) { return !fine(x + s.x, y + s.y, z + s.z); });
        if (skin || !cell) cell = c;
      }
  const auto solid = [&](const glm::ivec3& c) {
    return c.x >= 0 && c.y >= 0 && c.z >= 0 && c.x < w && c.y < h && c.z < d && cells[index(c.x, c.y, c.z)];
  };
  const auto at = [&](size_t i) { return glm::ivec3(int(i % w), int(i / (size_t(w) * d)), int(i / w % d)); };

  std::vector<size_t> skin;
  for (size_t i = 0; i < cells.size(); i++)
    if (cells[i] && std::any_of(SIDES.begin(), SIDES.end(), [&](const glm::ivec3& s) { return !solid(at(i) + s); })) skin.push_back(i);
  WreckParts parts;
  parts.voxel = voxel * 2;
  if (skin.empty()) return parts;

  // The model is solid. Only its plates, two cells thick, with frames across and a spine, make a wreck.
  std::vector<bool> plate(cells.size());
  for (const size_t i : skin) {
    plate[i] = true;
    for (const glm::ivec3& s : SIDES)
      if (const glm::ivec3 n = at(i) + s; solid(n)) plate[index(n.x, n.y, n.z)] = true;
  }
  for (size_t i = 0; i < cells.size(); i++) {
    const glm::ivec3 c = at(i);
    const bool frame = c.z % 9 == 4 && (c.x + c.y) % 5 != 0, spine = std::abs(c.x - w / 2) < 2 && c.y > h / 5 && c.y < h / 5 + 3;
    if (!plate[i] && !frame && !spine) cells[i] = 0;
  }

  // Seeds spread over the skin, each the furthest from the others; the first in the belly, by the reactor.
  std::mt19937_64 rng(0x5eed);
  constexpr size_t SEEDS = 20;
  std::vector<glm::dvec4> seeds{{w * 0.5, h * 0.2, d * 0.68, 0.45}};  // w: weight, the lighter the bigger
  std::vector<double> gap(skin.size(), std::numeric_limits<double>::infinity());
  while (seeds.size() < SEEDS) {
    size_t furthest = 0;
    for (size_t k = 0; k < skin.size(); k++) {
      const glm::dvec3 to = glm::dvec3(at(skin[k])) - glm::dvec3(seeds.back());
      gap[k] = std::min(gap[k], glm::dot(to, to) * seeds.back().w);
      if (gap[k] > gap[furthest]) furthest = k;
    }
    seeds.push_back({glm::dvec3(at(skin[furthest])), 0.7 + 0.9 * double(rng() % 1000) / 1000});
  }
  // Each cell goes to the nearest seed. Noise in blocks of 2 and 5 cells makes the cuts jagged.
  std::vector<int> owner(cells.size(), -1);
  for (size_t i = 0; i < cells.size(); i++) {
    if (!cells[i]) continue;
    const glm::ivec3 c = at(i);
    double best = std::numeric_limits<double>::infinity();
    for (size_t s = 0; s < seeds.size(); s++) {
      const double straight = glm::length(glm::dvec3(c) - glm::dvec3(seeds[s])) * std::sqrt(seeds[s].w);
      if (straight >= best) continue;  // the noise only adds to it
      const uint32_t salt = uint32_t(s) * 977;
      const double rough = hash(uint32_t(c.x / 2) + salt, uint32_t(c.y / 2), uint32_t(c.z / 2)) % 1000 / 1000.0 * 1.6 +
                           hash(uint32_t(c.x / 5) + salt, uint32_t(c.y / 5), uint32_t(c.z / 5)) % 1000 / 1000.0 * 3.0;
      const double distance = straight + rough;
      if (distance < best) best = distance, owner[i] = int(s);
    }
  }

  // Every connected part of a seed's cells is a piece. Crumbs are left to the loose cubes.
  std::vector<int> piece(cells.size(), -1);
  std::vector<std::vector<size_t>> members;
  for (size_t seed = 0; seed < cells.size(); seed++) {
    if (!cells[seed] || piece[seed] >= 0) continue;
    const int id = int(members.size());
    std::vector<size_t> found{seed};
    piece[seed] = id;
    for (size_t k = 0; k < found.size(); k++)
      for (const glm::ivec3& s : SIDES) {
        const glm::ivec3 n = at(found[k]) + s;
        if (!solid(n)) continue;
        const size_t j = index(n.x, n.y, n.z);
        if (piece[j] < 0 && owner[j] == owner[seed]) piece[j] = id, found.push_back(j);
      }
    members.push_back(std::move(found));
  }
  // The keel comes first: the biggest piece around the reactor.
  const auto keel = [&](const std::vector<size_t>& m) { return owner[m[0]] == 0 ? m.size() : 0; };
  std::vector<int> order;
  for (int id = 0; id < int(members.size()); id++)
    if (members[size_t(id)].size() >= 24) order.push_back(id);
  std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return keel(members[size_t(a)]) > keel(members[size_t(b)]); });

  const glm::dvec3 origin(-W / 4.0, 0, -D / 4.0);  // of the coarse grid, in its own cells
  constexpr std::array<double, 6> SHADE{0.82, 0.9, 0.65, 1, 0.86, 0.94};  // as hullGeometry()
  const glm::dvec3 CORE = colorFromHex(0x30333c);
  std::vector<int> away(cells.size(), -1);  // cells from the cut
  std::vector<int> cornerOf(size_t(w + 1) * (h + 1) * (d + 1), -1);  // the last piece with a vertex there
  for (const int id : order) {
    const std::vector<size_t>& m = members[size_t(id)];
    glm::ivec3 low(std::numeric_limits<int>::max()), high(-1);
    std::vector<size_t> front;
    for (const size_t i : m) {
      const glm::ivec3 c = at(i);
      low = glm::min(low, c), high = glm::max(high, c + 1);
      if (std::any_of(SIDES.begin(), SIDES.end(), [&](const glm::ivec3& s) { return solid(c + s) && piece[index(c.x + s.x, c.y + s.y, c.z + s.z)] != id; }))
        away[i] = 0, front.push_back(i);
    }
    for (size_t k = 0; k < front.size(); k++)
      for (const glm::ivec3& s : SIDES) {
        const glm::ivec3 n = at(front[k]) + s;
        if (!solid(n)) continue;
        const size_t j = index(n.x, n.y, n.z);
        if (piece[j] == id && away[j] < 0) away[j] = away[front[k]] + 1, front.push_back(j);
      }

    WreckPiece out;
    const glm::dvec3 middle = glm::dvec3(low + high) * 0.5;
    out.centre = (middle + origin) * parts.voxel;
    out.half = glm::dvec3(high - low) * 0.5 * parts.voxel;
    out.voxels = m.size();
    gfx::Geometry& geo = out.geometry;
    std::vector<glm::vec3> corners;  // its vertices, each once
    for (const size_t i : m) {
      const glm::ivec3 c = at(i);
      const uint32_t dice = hash(uint32_t(c.x), uint32_t(c.y), uint32_t(c.z));
      const double luck = dice % 1000 / 1000.0;
      const double burnt = away[i] < 0 ? 0 : std::exp(-away[i] / 1.3) * (0.3 + 0.7 * luck);
      const glm::dvec3 color = plate[i] && away[i] != 0 ? colorFromHex(cells[i]) : glm::mix(colorFromHex(cells[i]), CORE, 0.6);
      const float row = (float(dice / 1000 % HEAT_ROWS) + 0.5f) / HEAT_ROWS;
      for (int face = 0; face < 6; face++) {
        const glm::ivec3 n = c + SIDES[size_t(face)];
        const bool inside = solid(n);
        if (inside && piece[index(n.x, n.y, n.z)] == id) continue;
        const double heat = inside ? 0.55 + 0.45 * luck : burnt * 0.8;
        const glm::vec3 shaded((inside ? CORE : color * (1 - 0.8 * burnt)) * SHADE[size_t(face)]);
        const int axis = face / 2, u = (axis + 1) % 3, v = (axis + 2) % 3;
        const bool positive = face & 1;
        glm::vec3 normal(0.0f);
        normal[axis] = positive ? 1.0f : -1.0f;
        const uint32_t base = uint32_t(geo.positions.size());
        for (int corner = 0; corner < 4; corner++) {
          glm::dvec3 p(c);
          p[axis] += positive;
          p[u] += corner == 1 || corner == 2;
          p[v] += corner >= 2;
          geo.positions.push_back(glm::vec3((p - middle) * parts.voxel));
          int& last = cornerOf[(size_t(p.y) * (d + 1) + size_t(p.z)) * (w + 1) + size_t(p.x)];
          if (last != id) last = id, corners.push_back(geo.positions.back());
          geo.normals.push_back(normal);
          geo.colors.push_back(glm::vec4(shaded, 1));
          geo.uvs.push_back({(float(heat) * (HEAT_STEPS - 1) + 0.5f) / HEAT_STEPS, row});
        }
        if (positive) geo.indices.insert(geo.indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
        else geo.indices.insert(geo.indices.end(), {base, base + 2, base + 1, base, base + 3, base + 2});
      }
    }
    for (int x = -2; x <= 2; x++)
      for (int y = -2; y <= 2; y++)
        for (int z = -2; z <= 2; z++) {
          if (std::max({std::abs(x), std::abs(y), std::abs(z)}) != 2) continue;
          const glm::vec3 dir(x, y, z);
          const glm::dvec3 foot(*std::max_element(corners.begin(), corners.end(), [&](const glm::vec3& a, const glm::vec3& b) { return glm::dot(a, dir) < glm::dot(b, dir); }));
          if (std::find(out.feet.begin(), out.feet.end(), foot) == out.feet.end()) out.feet.push_back(foot);
        }
    parts.pieces.push_back(std::move(out));
  }

  std::shuffle(skin.begin(), skin.end(), rng);
  for (const size_t i : skin) {
    const glm::dvec3 color = colorFromHex(cells[i]);
    const double peak = std::max({color.r, color.g, color.b});
    if (parts.chips.size() == 1100) break;
    // Black crumbs would litter the road like dead pixels: only bright paint, brighter still.
    if (peak >= 0.12) parts.chips.push_back({(glm::dvec3(at(i)) + 0.5 + origin) * parts.voxel, glm::mix(color / peak, glm::dvec3(1.0), 0.14) * std::max(peak, 0.8)});
  }
  return parts;
}

// --- Simulation -----------------------------------------------------------------------------------

Wreck::Wreck(WreckParts parts) : parts_(std::move(parts)), bodies_(std::max<size_t>(1, parts_.pieces.size())) {}

void Wreck::clear() {
  active_ = false;
  cubes_.clear();
  cursor_ = 0;
}

glm::dvec3 Wreck::randomDirection() {
  const double y = random(-1, 1), a = random(0, 2 * PI), r = std::sqrt(1 - y * y);
  return {std::cos(a) * r, y, std::sin(a) * r};
}

Wreck::Cube& Wreck::spawn(Cube::Kind kind, const glm::dvec3& pos, const glm::dvec3& vel) {
  // The oldest cube makes room, but the paint on the road stays there.
  if (cubes_.size() < MAX_CUBES) cursor_ = cubes_.size(), cubes_.emplace_back();
  else
    for (size_t k = 0; k < MAX_CUBES && cubes_[cursor_].kind == Cube::chip; k++) cursor_ = (cursor_ + 1) % MAX_CUBES;
  Cube& c = cubes_[cursor_];
  cursor_ = (cursor_ + 1) % MAX_CUBES;
  c = {};
  c.kind = kind, c.pos = pos, c.vel = vel;
  c.tilt = random(0, 6), c.yaw = random(0, 6), c.spin = random(-7, 7);
  return c;
}

void Wreck::fireball(const glm::dvec3& at, int count, double speed, double size) {
  for (int i = 0; i < count; i++) {
    const glm::dvec3 dir = randomDirection();
    const double core = random();  // the big hot cubes stay in the middle
    Cube& c = spawn(Cube::fire, at + dir * random(0.1, 1.2), (dir + glm::dvec3(0, 0.35, 0)) * speed * random(0.2, 1) * (1.25 - 0.8 * core));
    c.size = size * (0.14 + 0.86 * core * core), c.life = random(0.14, 0.34) + 0.16 * core, c.heat = 0.5 + 0.75 * std::pow(core, 1.4);
    c.drag = 4.2, c.gravity = -4, c.carry = random(0.94, 1.03);
  }
}

void Wreck::sparks(const glm::dvec3& at, int count, double speed, double heat) {
  for (int i = 0; i < count; i++) {
    glm::dvec3 dir = randomDirection();
    dir.y = std::abs(dir.y) * 0.8 + 0.1;
    Cube& c = spawn(Cube::spark, at, dir * speed * random(0.35, 1));
    c.size = random(0.035, 0.075), c.life = random(0.25, 0.85), c.heat = heat, c.drag = 1.6, c.gravity = 14;
  }
}

void Wreck::ember(const glm::dvec3& at, double heat) {
  Cube& c = spawn(Cube::ember, at, glm::dvec3(random(-0.5, 0.5), random(0.5, 1.9), random(-0.5, 0.5)));
  c.size = 0.028 + 0.05 * std::pow(random(), 2), c.life = random(2, 5), c.heat = heat * random(0.7, 1.15), c.drag = 0.9, c.gravity = -1.1;
}

void Wreck::start(const glm::dmat4& hull, const glm::dvec3& engine) {
  clear();
  rng_.seed(0xdead);  // every crash alike
  active_ = true;
  age_ = time_ = emberDebt_ = hitBottom_ = kick_ = 0;
  engine_ = engine / std::max({engine.r, engine.g, engine.b, 1e-3});
  origin_ = glm::dvec3(hull[3]);
  const glm::dmat3 axes(glm::normalize(glm::dvec3(hull[0])), glm::normalize(glm::dvec3(hull[1])), glm::normalize(glm::dvec3(hull[2])));
  const glm::dvec3 heart = parts_.pieces.empty() ? glm::dvec3(0.0) : parts_.pieces[0].centre;
  const glm::dvec3 blast = origin_ + axes * (heart + glm::dvec3(0, -0.35, 0.2));  // under the reactor

  for (size_t i = 0; i < parts_.pieces.size(); i++) {
    const WreckPiece& p = parts_.pieces[i];
    Body& b = bodies_[i] = {};
    b.pos = origin_ + axes * p.centre;
    b.turn = glm::quat_cast(axes);
    b.carry = i ? random(0.9, 1.04) : 1;
    const glm::dvec3 out = b.pos - blast;
    const double light = std::clamp(std::cbrt(900.0 / double(p.voxels)), 0.7, 1.5);  // small pieces fly further
    b.vel = out / std::max(0.3, glm::length(out)) * random(7, 12) * light + glm::dvec3(0, random(4, 7.5), 0);
    b.spin = randomDirection() * random(2.5, 7) * light;
    if (!i) b.vel = {0, 5.2, 0}, b.spin = axes * glm::dvec3(1.1, 0.5, -0.9);
  }
  // The skin comes off as single voxels, glowing at first.
  for (const WreckParts::Chip& chip : parts_.chips) {
    const glm::dvec3 at = origin_ + axes * chip.at, out = at - blast;
    Cube& c = spawn(Cube::chip, at, out / std::max(0.3, glm::length(out)) * random(3, 15) + randomDirection() * 2.5 + glm::dvec3(0, random(2, 8), 0));
    const bool flutters = random() < 0.45;
    c.color = chip.color, c.size = parts_.voxel * random(0.45, 1.15), c.life = 1e9, c.heat = random(0.2, 0.95);
    c.drag = flutters ? 2.4 : 0.7, c.gravity = flutters ? 5 : 17, c.carry = random(0.86, 1.05);
  }
  fireball(blast + glm::dvec3(0, 0.5, 0), 560, 25, 0.8);
  for (int i = 0; i < 150; i++) {  // the shock runs along the road
    const double a = random(0, 2 * PI);
    Cube& c = spawn(Cube::spark, blast + glm::dvec3(0, 0.1, 0), glm::dvec3(std::cos(a), random(0, 0.07), std::sin(a)) * random(27, 40));
    c.size = random(0.04, 0.09), c.life = random(0.2, 0.42), c.heat = random(0.8, 1.1), c.drag = 2.6, c.gravity = 2;
  }
  sparks(blast + glm::dvec3(0, 0.5, 0), 240, 40, 1.1);
}

double Wreck::glow() const { return 0.22 + 0.9 * std::exp(-age_ / 1.7); }

glm::vec3 Wreck::light() const {
  const glm::dvec3 fire(1.0, 0.40, 0.10);
  const double flicker = 0.75 + 0.17 * std::sin(age_ * 23) + 0.12 * std::sin(age_ * 41 + 1);
  double cough = 0, last = 0;
  if (age_ > REACTOR) last = 260 * std::exp(-(age_ - REACTOR) / 0.11);
  if (hitBottom_ > 0) cough = 30 * std::exp(-(age_ - hitBottom_) / 0.45);
  for (const glm::dvec2& c : COUGHS)
    if (age_ > c.x) cough += c.y * std::exp(-(age_ - c.x) / 0.09);
  return glm::vec3((engine_ * 0.5 + 0.5) * (700.0 * std::exp(-age_ / 0.07) + last) +
                   fire * (170 * std::exp(-age_ / 0.45) + 16 * flicker * std::exp(-age_ / 3.0)) + glm::dvec3(1, 0.7, 0.2) * 40.0 * cough);
}

void Wreck::update(double dt, const glm::dvec3& origin, const glm::dvec2& wind, const Ground& ground) {
  if (!active_ || dt <= 0) return;
  const double before = age_;
  kick_ = 0;
  age_ += dt;
  const double h = dt * pace(age_);
  time_ += h;
  glm::dvec3 moved = origin - origin_;
  moved.y = 0;  // they fall on their own
  origin_ = {origin.x, origin_.y, origin.z};
  if (glm::length(moved) > 25) moved = glm::dvec3(0.0);  // the course wraps around

  // What a point can land on. A piece already under the road's edge falls past it.
  const auto floorAt = [&](const glm::dvec3& p, double reach) {
    const double top = ground(p.x, p.z);
    return p.y > top - 1.2 && p.y - reach < top ? top : -std::numeric_limits<double>::infinity();
  };

  for (size_t i = 0; i < parts_.pieces.size(); i++) {
    Body& b = bodies_[i];
    b.vel.y -= GRAVITY * h;
    b.pos += moved * b.carry + b.vel * h;
    const double turned = glm::length(b.spin);
    if (turned > 1e-6) b.turn = glm::normalize(glm::angleAxis(turned * h, b.spin / turned) * b.turn);
    const glm::dmat3 axes = glm::mat3_cast(b.turn);
    const glm::dvec3 half = parts_.pieces[i].half;
    double reach = 0;
    for (const glm::dvec3& foot : parts_.pieces[i].feet) reach = std::max(reach, -(axes * foot).y);
    const double top = floorAt(b.pos, reach);
    if (std::isfinite(top)) {
      b.pos.y = top + reach;
      if (!b.landed) sparks(b.pos - glm::dvec3(0, reach, 0), int(std::min(26.0, -b.vel.y * 2)), 9, 0.95);
      if (!b.landed && top < -5) {  // one last light, far below
        fireball(b.pos, i ? 14 : 260, i ? 9 : 44, i ? 0.5 : 2.6);
        if (!i) hitBottom_ = age_, kick_ = 0.3;
      }
      b.landed = true;
      b.vel.y = b.vel.y < -2.5 ? -b.vel.y * 0.3 : 0;
      const double grip = std::exp(-h * 5);
      b.vel.x *= grip, b.vel.z *= grip;
      // It tips over the feet it stands on until they carry its weight.
      glm::dvec3 under(0.0);
      double standing = 0;
      for (const glm::dvec3& foot : parts_.pieces[i].feet)
        if (const glm::dvec3 f = axes * foot; f.y < 0.09 - reach) under += f, standing++;
      b.spin = b.spin * std::exp(-h * 9) + glm::cross(under / standing, glm::dvec3(0, 1, 0)) * (h * 90);
    }
    // Burning pieces draw arcs of embers.
    b.trail += h * (b.landed ? 0 : 95) * std::exp(-time_ / 0.9);
    for (; b.trail >= 1; b.trail--) {
      Cube& c = spawn(Cube::fire, b.pos + randomDirection() * half * 0.7, b.vel * 0.25 + randomDirection() * 0.6);
      c.size = random(0.05, 0.17), c.life = random(0.25, 0.7), c.heat = random(0.65, 0.95), c.drag = 2, c.gravity = -1, c.carry = b.carry;
    }
  }

  // Embers rise from the keel and from the pieces, fewer and fewer.
  emberDebt_ += dt * 420 * glm::smoothstep(0.9, 1.6, age_) * std::exp(-age_ / 4.0);
  for (; emberDebt_ >= 1; emberDebt_--) {
    const size_t i = random() < 0.5 ? 0 : size_t(random() * double(parts_.pieces.size()));
    if (i >= parts_.pieces.size()) continue;
    // What falls into the void leaves its embers where it blew up.
    if (heart().y < -3 && random() < 0.5) ember(origin_ + glm::dvec3(random(-5, 5), random(-12, 2), random(-5, 5)), 0.85);
    else ember(bodies_[i].pos + randomDirection() * parts_.pieces[i].half * 0.8, 0.85);
  }
  if (before < REACTOR && age_ >= REACTOR) {
    kick_ = 1;
    fireball(heart(), 260, 24, 0.62);
    sparks(heart(), 130, 34, 1.1);
    for (Body& b : bodies_) b.vel += (b.pos - heart()) * 0.8 + glm::dvec3(0, 2.6, 0);
  }
  for (const glm::dvec2& c : COUGHS)
    if (before < c.x && age_ >= c.x) sparks(heart() + glm::dvec3(0, 0.3, 0), int(46 * c.y), 6 + 8 * c.y, 0.95);

  for (Cube& c : cubes_) {
    if (c.age >= c.life) continue;
    c.age += h;
    c.vel.y -= c.gravity * h;
    c.vel *= std::exp(-c.drag * h);
    if (c.kind == Cube::ember) {
      const double t = time_ * 1.4 + c.yaw;
      c.vel += glm::dvec3(wind.x * 0.25 + 2.2 * std::sin(c.pos.z * 0.8 + t), 0.8 * std::sin(c.pos.x * 0.7 + t * 1.7),
                          wind.y * 0.25 + 2.2 * std::cos(c.pos.x * 0.9 - t * 1.2)) * h;
    }
    c.pos += moved * c.carry + c.vel * h;
    c.tilt += c.spin * h;
    c.yaw += c.spin * 0.7 * h;
    if (c.kind == Cube::chip) c.heat = std::max(0.0, c.heat - h * 1.6);
    if (c.kind == Cube::ember || c.vel.y >= 0) continue;
    const double top = floorAt(c.pos, c.size / 2);
    if (!std::isfinite(top)) continue;
    c.pos.y = top + c.size / 2;
    c.vel = {c.vel.x * 0.6, c.vel.y < -1.5 ? -c.vel.y * 0.35 : 0, c.vel.z * 0.6};
    c.spin *= 0.5;
    if (c.vel.y == 0) c.spin = 0, c.tilt = std::round(c.tilt / (PI / 2)) * (PI / 2);
  }
}

// --- GPU ------------------------------------------------------------------------------------------

namespace {
// Loose cubes are drawn unlit: without darker sides it is a flat square.
gfx::Geometry emberGeometry() {
  gfx::Geometry box = gfx::boxGeometry(1, 1, 1);
  for (const glm::vec3& n : box.normals) box.colors.push_back(glm::vec4(glm::vec3(n.y > 0 ? 1.0f : n.y < 0 ? 0.42f : n.x != 0 ? 0.74f : 0.55f), 1));
  return box;
}
}  // namespace

WreckRenderer::WreckRenderer(gfx::Device& dev, const WreckParts& parts)
    : painted_(dev, emberGeometry(), uint32_t(Wreck::MAX_CUBES)),
      glowing_(dev, emberGeometry(), uint32_t(Wreck::MAX_CUBES)),
      heat_(dev, {HEAT_STEPS, HEAT_ROWS, gfx::kHdrFormat}) {
  for (const WreckPiece& p : parts.pieces) pieces_.emplace_back(dev, p.geometry);
  matrices_.assign(pieces_.size(), glm::mat4(1.0f));
}

void WreckRenderer::upload(const Wreck& wreck, const glm::vec3& camera) {
  for (size_t i = 0; i < pieces_.size(); i++)
    matrices_[i] = glm::mat4(glm::translate(glm::dmat4(1.0), wreck.bodies()[i].pos) * glm::mat4_cast(wreck.bodies()[i].turn));

  std::array<glm::u16vec4, size_t(HEAT_STEPS) * HEAT_ROWS> heat;
  for (int row = 0; row < HEAT_ROWS; row++) {
    const double t = wreck.age(), live = 0.86 + 0.09 * std::sin(t * (5 + row) + row * 2.1) + 0.05 * std::sin(t * (13 + 2 * row) + row);
    for (int k = 0; k < HEAT_STEPS; k++)
      heat[size_t(row * HEAT_STEPS + k)] = glm::packHalf(glm::vec4(heatColor(wreck.glow() * live * k / (HEAT_STEPS - 1)), 1));
  }
  heat_.upload(heat.data());

  struct Batch {
    std::vector<glm::mat4> matrices;
    std::vector<glm::vec3> colors;
  } painted, glowing;
  for (Batch* b : {&painted, &glowing}) b->matrices.reserve(wreck.cubes().size()), b->colors.reserve(wreck.cubes().size());
  const float blaze = float(1 + 1.6 * std::exp(-wreck.age() / 0.3));
  const double shine = 0.45 + 0.6 * glm::smoothstep(1.0, 3.2, wreck.age());  // as the world around darkens
  for (const Wreck::Cube& c : wreck.cubes()) {
    if (c.age >= c.life) continue;
    const double left = 1 - c.age / c.life;
    double heat = c.heat, size = c.size;
    glm::dmat4 m(1.0);
    if (c.kind == Wreck::Cube::fire) heat *= std::pow(left, 0.55), size *= std::min(1.0, 0.5 + c.age * 9) * std::sqrt(left);
    else if (c.kind == Wreck::Cube::spark) heat *= std::sqrt(left), size *= 0.3 + 0.7 * left;
    else if (c.kind == Wreck::Cube::ember) heat *= std::pow(left, 0.35) * (0.86 + 0.14 * std::sin(c.age * 11 + c.yaw * 5)), size *= std::min(1.0, left * 3);
    size *= glm::smoothstep(2.0, 7.0, glm::length(c.pos - glm::dvec3(camera)));  // none in the face
    if (size <= 0) continue;
    if (c.kind == Wreck::Cube::spark) m = streakMatrix(c.pos, c.vel, size, 0.035);
    else m = composeMatrix(c.pos, quaternionFromEuler({c.tilt, c.yaw, 0}), glm::dvec3(size));
    const bool cold = c.kind == Wreck::Cube::chip && heat < 0.22;
    Batch& to = cold ? painted : glowing;
    to.matrices.push_back(glm::mat4(m));
    // Paint shines a little by itself: against the sun it would be black crumbs.
    const glm::vec3 paint = c.kind == Wreck::Cube::chip ? glm::vec3(c.color * (shine * std::max(0.0, 1 - heat / 0.22))) : glm::vec3(0.0f);
    to.colors.push_back(paint + heatColor(heat) * blaze);
  }
  painted_.upload(painted.matrices, painted.colors);
  glowing_.upload(glowing.matrices, glowing.colors);
}

void WreckRenderer::drawShadowCasters(gfx::Pass& pass, const gfx::RenderTarget& target, gfx::MeshRenderer& renderer) const {
  for (size_t i = 0; i < pieces_.size(); i++) renderer.drawDepth(pass, target, pieces_[i], matrices_[i]);
  renderer.drawDepth(pass, target, painted_, glm::mat4(1.0f));
}

void WreckRenderer::drawOpaque(gfx::Pass& pass, const gfx::RenderTarget& target, gfx::MeshRenderer& renderer) const {
  gfx::StandardMaterial paint;  // the race paint, dulled by the fire
  paint.metalness = 0.24f;
  paint.roughness = 0.5f;
  paint.clearcoat = 0.3f;
  paint.clearcoatRoughness = 0.3f;
  gfx::BasicMaterial glow;
  glow.vertexColors = true;
  renderer.draw(pass, target, painted_, glm::mat4(1.0f), glow);
  renderer.draw(pass, target, glowing_, glm::mat4(1.0f), glow);
  paint.vertexColors = true;
  paint.emissive = glm::vec3(1.0f);
  paint.emissiveMap = &heat_;
  for (size_t i = 0; i < pieces_.size(); i++) renderer.draw(pass, target, pieces_[i], matrices_[i], paint, true);
}

}  // namespace fnero
