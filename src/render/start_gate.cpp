#include "render/start_gate.h"

#include <algorithm>
#include <cmath>
#include <glm/gtc/matrix_transform.hpp>
#include <numbers>
#include <span>

#include "engine/fzero_race.h"
#include "gfx/math.h"
#include "gfx/mesh.h"
#include "render/voxel_mesher.h"
#include "shaders/gate_mirror_frag.h"
#include "shaders/gate_mirror_vert.h"

namespace fnero {

namespace {

constexpr float PI = std::numbers::pi_v<float>;
constexpr float LAMP_PITCH = 4.9f;  // between lamp centres, across the road
constexpr float LAMP_RADIUS = 1.5f;  // of the LED field
constexpr glm::vec3 IDLE(0.0f, 0.40f, 1.0f);  // the seams' resting colour

using Material = std::shared_ptr<gfx::StandardMaterial>;

Material paint(uint32_t color, float roughness, float metalness, float clearcoat = 0) {
  auto m = std::make_shared<gfx::StandardMaterial>();
  m->color = gfx::hexColor(color);
  m->roughness = roughness;
  m->metalness = metalness;
  m->clearcoat = clearcoat;
  m->clearcoatRoughness = 0.08f;
  return m;
}

// Adds a flat face turned away from `inside`.
void face(gfx::Geometry& g, glm::vec3 a, glm::vec3 b, glm::vec3 c, glm::vec3 d, const glm::vec3& inside) {
  glm::vec3 n = glm::cross(c - a, d - b);
  if (glm::dot(n, n) < 1e-12f) return;
  n = glm::normalize(n);
  if (glm::dot(n, (a + b + c + d) * 0.25f - inside) < 0) std::swap(b, d), n = -n;
  const uint32_t base = uint32_t(g.positions.size());
  g.positions.insert(g.positions.end(), {a, b, c, d});
  g.normals.insert(g.normals.end(), 4, n);
  g.indices.insert(g.indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
}

// One cross-section of a swept bar: an octagon `depth` long on X and `thick` along `out`, which is the
// direction away from the road (sideways on the legs, up on the crossbar).
struct Section {
  glm::vec3 at;
  glm::vec3 out;
  float depth, thick;
};

Section mix(const Section& a, const Section& b, float t) {
  return {glm::mix(a.at, b.at, t), glm::mix(a.out, b.out, t), glm::mix(a.depth, b.depth, t), glm::mix(a.thick, b.thick, t)};
}

std::array<glm::vec3, 8> outline(const Section& s, float chamfer) {
  const float d = s.depth / 2, t = s.thick / 2, c = std::min({chamfer, d * 0.9f, t * 0.9f});
  const glm::vec3 x(1, 0, 0);
  return {s.at - x * d + s.out * (t - c),  s.at - x * (d - c) + s.out * t,  s.at + x * (d - c) + s.out * t,
          s.at + x * d + s.out * (t - c),  s.at + x * d - s.out * (t - c),  s.at + x * (d - c) - s.out * t,
          s.at - x * (d - c) - s.out * t,  s.at - x * d - s.out * (t - c)};
}

void sweep(gfx::Geometry& g, std::span<const Section> path, float chamfer) {
  for (size_t i = 0; i + 1 < path.size(); i++) {
    const auto a = outline(path[i], chamfer), b = outline(path[i + 1], chamfer);
    const glm::vec3 inside = (path[i].at + path[i + 1].at) * 0.5f;
    for (size_t k = 0; k < 8; k++) face(g, a[k], a[(k + 1) % 8], b[(k + 1) % 8], b[k], inside);
  }
  for (const bool end : {false, true}) {
    const auto o = outline(end ? path.back() : path.front(), chamfer);
    const glm::vec3 inside = end ? path[path.size() - 2].at : path[1].at;
    face(g, o[0], o[1], o[2], o[3], inside);
    face(g, o[0], o[3], o[4], o[7], inside);
    face(g, o[4], o[5], o[6], o[7], inside);
  }
}

// The same path moved to the front (-1) or back (+1) face, as a strip `wide` across and `proud` of it.
std::vector<Section> seam(std::span<const Section> path, float side, float wide, float proud) {
  std::vector<Section> s(path.begin(), path.end());
  for (Section& q : s) {
    q.at.x += side * q.depth / 2;
    q.depth = proud * 2;
    q.thick = wide;
  }
  return s;
}

// A profile of (x, radius) points turned about the X axis from `from` to `to`; `reach` pulls the points
// marked by a radius < 0 further out, more at the top (a visor's slanted lip).
gfx::Geometry lathe(std::span<const glm::vec2> profile, float from, float to, int segments, float lip = 0) {
  gfx::Geometry g;
  const auto point = [&](glm::vec2 p, float a) {
    if (p.y < 0) p = {p.x - lip * std::sin(a), -p.y};
    return glm::vec3(p.x, std::sin(a) * p.y, std::cos(a) * p.y);
  };
  for (size_t i = 0; i + 1 < profile.size(); i++) {
    // Outward is the right of the profile's direction, seen with X to the right and the radius up.
    const glm::vec2 d(profile[i + 1].x - profile[i].x, std::abs(profile[i + 1].y) - std::abs(profile[i].y));
    const glm::vec2 out = glm::normalize(glm::vec2(d.y, -d.x));
    const uint32_t base = uint32_t(g.positions.size());
    for (int s = 0; s <= segments; s++) {
      const float a = from + (to - from) * float(s) / float(segments);
      for (const size_t k : {i, i + 1}) {
        g.positions.push_back(point(profile[k], a));
        g.normals.push_back({out.x, std::sin(a) * out.y, std::cos(a) * out.y});
      }
    }
    for (uint32_t s = 0; s < uint32_t(segments); s++) {
      const uint32_t q = base + s * 2;
      // Wind each quad the way its normal points.
      const glm::vec3 n = glm::cross(g.positions[q + 1] - g.positions[q], g.positions[q + 2] - g.positions[q]);
      if (glm::dot(n, g.normals[q]) > 0) g.indices.insert(g.indices.end(), {q, q + 1, q + 2, q + 1, q + 3, q + 2});
      else g.indices.insert(g.indices.end(), {q, q + 2, q + 1, q + 1, q + 2, q + 3});
    }
  }
  return g;
}

}  // namespace

StartGate buildStartGate(const DecodedTrack& track, BuiltVoxelTrack& built) {
  // The road's width, guardrails included: at the line, then the widest along the legs (Red Canyon's
  // opens out right after the line).
  const int32_t startTx = (track.startX >> 3) & 1023, startTy = (track.startY >> 3) & 511;
  const auto widen = [&](int32_t tx, int32_t& top, int32_t& bot) {
    const auto road = [&](int32_t ty) { return isTrackSurface(classifyTile(track.tiles[size_t(ty) * 1024 + size_t(tx & 1023)])); };
    int32_t t = startTy, b = startTy;
    while (t > 0 && road(t - 1)) t--;
    while (b < 511 && road(b + 1)) b++;
    top = std::min(top, t), bot = std::max(bot, b);
  };
  int32_t lineTop = startTy, lineBot = startTy;
  widen(startTx, lineTop, lineBot);
  int32_t topTy = lineTop, botTy = lineBot;
  for (int32_t tx = startTx - 1; tx <= startTx + 6; tx++) widen(tx, topTy, botTy);
  const float half = std::max(12.0f, float((botTy + 1 - topTy) * TILE_WORLD_SIZE / 2));
  const glm::vec3 origin(track.startX * WORLD_SCALE, 0, (topTy + botTy + 1) * TILE_WORLD_SIZE / 2);

  StartGate gate;
  const auto add = [&](gfx::Geometry g, const Material& m, std::vector<glm::mat4> instances = {}, bool castShadow = false) {
    if (instances.empty()) instances.push_back(glm::mat4(1.0f));
    TrackMesh mesh;
    mesh.geometry = std::make_shared<const gfx::Geometry>(std::move(g));
    mesh.material = m;
    for (glm::mat4& i : instances) i = glm::translate(glm::mat4(1.0f), origin) * i;
    mesh.instances = std::move(instances);
    mesh.castShadow = castShadow;
    mesh.receiveShadow = true;
    built.meshes.push_back(std::move(mesh));
  };
  const auto at = [](float x, float y, float z) { return glm::translate(glm::mat4(1.0f), glm::vec3(x, y, z)); };

  const Material shell = paint(0xe9eef7, 0.35f, 0, 1), black = paint(0x0a0d14, 0.3f, 0.4f, 1),
                 chrome = paint(0xc2ccdc, 0.25f, 0.5f, 1), white = paint(0xf2f6ff, 0.22f, 0, 1), dark = paint(0x07090d, 0.6f, 0);
  white->emissive = glm::vec3(0.8f, 0.9f, 1.0f);  // a lit line, crisp under the fog and the ships' shadows
  white->emissiveIntensity = 0.55f;
  gate.neon = paint(0x05070c, 0.4f, 0);
  gate.line = paint(0x05070c, 0.4f, 0);

  // 1. The portal: one bar from foot to foot. Legs lean along the race and thin out as they rise.
  constexpr float BAR_X = 13.5f, BAR_Y = 18.8f;  // the sun drops the bar's shadow past the line
  std::vector<Section> path;
  {
    const Section leg[] = {{{-0.4f, -6, half + 2.4f}, {0, 0, 1}, 2.6f, 1.2f},
                           {{1.6f, -0.6f, half + 2.3f}, {0, 0, 1}, 6.6f, 2.6f},
                           {{3.9f, 4, half + 2.1f}, {0, 0, 1}, 5.4f, 2.3f},
                           {{7.6f, 9.5f, half + 1.8f}, {0, 0, 1}, 4.2f, 2.0f},
                           {{10.7f, 14.0f, half + 1.6f}, {0, 0.41f, 1}, 3.6f, 2.0f},
                           {{BAR_X, BAR_Y, half - 2.8f}, {0, 1, 0.41f}, 3.2f, 2.4f}};
    for (const Section& s : leg) path.push_back(s);
    for (size_t i = std::size(leg); i-- > 0;) {
      Section s = leg[i];
      s.at.z = -s.at.z, s.out.z = -s.out.z;
      path.push_back(s);
    }
  }
  gfx::Geometry body, inlay, neon;
  sweep(body, path, 0.55f);
  // A dark channel with a neon seam down the front and the back of each leg, round to the crossbar.
  const size_t n = path.size() / 2;
  for (const bool left : {false, true}) {
    std::vector<Section> leg(path.begin() + (left ? n : 0), path.begin() + (left ? 2 * n : n));
    if (left) std::reverse(leg.begin(), leg.end());
    leg.erase(leg.begin());
    leg.front() = mix(leg[0], leg[1], 0.25f);
    for (const float side : {-1.0f, 1.0f}) {
      sweep(inlay, seam(leg, side, 0.8f, 0.04f), 0.01f);
      sweep(neon, seam(leg, side, 0.2f, 0.09f), 0.02f);
    }
    // Panel joints round the bar.
    for (size_t i = 0; i + 1 < leg.size(); i++)
      for (const float t : {0.2f, 0.7f}) {
        Section a = mix(leg[i], leg[i + 1], t);
        const float len = glm::distance(leg[i].at, leg[i + 1].at);
        Section b = mix(leg[i], leg[i + 1], t + 0.14f / len);
        for (Section* s : {&a, &b}) s->depth += 0.05f, s->thick += 0.05f;
        const Section joint[] = {a, b};
        sweep(inlay, joint, 0.56f);
      }
    // The shoe that ties the foot to the deck's edge.
    const float s = left ? -1.0f : 1.0f;
    const float deck = float((left ? lineTop : lineBot + 1) * TILE_WORLD_SIZE) - origin.z;
    const Section shoe[] = {{{1.5f, -1.5f, deck - s * 0.6f}, {0, 1, 0}, 4.2f, 1.2f}, {{1.5f, -1.5f, s * (half + 2.2f)}, {0, 1, 0}, 5.6f, 1.9f}};
    sweep(inlay, shoe, 0.4f);
  }

  // 2. The crossbar's chequered fascia, front and back, between two neon hairlines.
  {
    constexpr float TILE = 0.88f;
    const float width = 2 * (half - 3.6f);
    const int cols = int(width / TILE) & ~1;
    const Section fascia[] = {{{BAR_X, BAR_Y, -cols * TILE / 2 - 0.25f}, {0, 1, 0}, 3.2f, 2}, {{BAR_X, BAR_Y, cols * TILE / 2 + 0.25f}, {0, 1, 0}, 3.2f, 2}};
    const Material lit = paint(0xf2f6ff, 0.22f, 0, 1);
    lit->emissive = glm::vec3(0.75f, 0.88f, 1.0f);  // backlit
    lit->emissiveIntensity = 0.55f;
    std::vector<glm::mat4> checks;
    for (const float side : {-1.0f, 1.0f}) {
      sweep(inlay, seam(fascia, side, 2.0f, 0.06f), 0.01f);
      for (const float edge : {-1.0f, 1.0f}) {
        auto hair = seam(fascia, side, 0.1f, 0.1f);
        for (Section& s : hair) s.at.y += edge * 0.98f;
        sweep(neon, hair, 0.02f);
      }
      for (int c = 0; c < cols; c++)
        for (int r = 0; r < 2; r++)
          if ((c + r) % 2 == 0)
            checks.push_back(at(BAR_X + side * 1.68f, BAR_Y + (r - 0.5f) * TILE, (c - (cols - 1) / 2.0f) * TILE));
    }
    add(gfx::boxGeometry(0.08f, TILE - 0.05f, TILE - 0.05f), lit, std::move(checks));
  }

  // 3. The signals: four LED projectors on one black pod, hung from the crossbar and nosed down at the grid.
  const glm::mat4 pod = glm::rotate(at(BAR_X - 0.4f, 14.7f, 0), 0.17f, glm::vec3(0, 0, 1));
  {
    const auto place = [&](const gfx::Geometry& from, gfx::Geometry& to) {
      gfx::Geometry g = from;
      g.applyMatrix4(pod);
      const uint32_t base = uint32_t(to.positions.size());
      to.positions.insert(to.positions.end(), g.positions.begin(), g.positions.end());
      to.normals.insert(to.normals.end(), g.normals.begin(), g.normals.end());
      for (const uint32_t i : g.indices) to.indices.push_back(base + i);
    };
    gfx::Geometry box, hairs;
    const float w = 1.5f * LAMP_PITCH + 2.3f;
    const Section bar[] = {{{0.5f, 0, -w - 1.3f}, {0, 1, 0}, 0.7f, 1.4f}, {{0.3f, 0, -w}, {0, 1, 0}, 1.8f, 4.3f},
                           {{0.3f, 0, w}, {0, 1, 0}, 1.8f, 4.3f}, {{0.5f, 0, w + 1.3f}, {0, 1, 0}, 0.7f, 1.4f}};
    sweep(box, bar, 0.4f);
    place(box, inlay);
    for (const float edge : {-1.0f, 1.0f}) {
      const Section hair[] = {{{-0.6f, edge * 1.72f, -w + 0.1f}, {0, 1, 0}, 0.1f, 0.09f}, {{-0.6f, edge * 1.72f, w - 0.1f}, {0, 1, 0}, 0.1f, 0.09f}};
      sweep(hairs, hair, 0.02f);
    }
    place(hairs, neon);
    // Hangers.
    for (const float z : {-7.35f, -2.45f, 2.45f, 7.35f}) {
      const Section strut[] = {{{BAR_X, 16.4f, z}, {0, 0, 1}, 0.7f, 0.28f}, {{BAR_X, 17.9f, z}, {0, 0, 1}, 1.5f, 0.28f}};
      sweep(body, strut, 0.08f);
    }

    std::array<glm::mat4, 4> lamp;
    for (int i = 0; i < 4; i++) {
      lamp[size_t(i)] = glm::scale(pod * at(0, 0, (float(i) - 1.5f) * LAMP_PITCH), glm::vec3(1.17f));
      gate.lamps[size_t(i)].pos = origin + glm::vec3(lamp[size_t(i)] * glm::vec4(-1.4f, 0, 0, 1));
    }
    const std::vector<glm::mat4> all(lamp.begin(), lamp.end());
    // Can and polished bezel, then the visor's outside.
    const glm::vec2 can[] = {{-0.5f, 1.78f}, {-1.15f, 1.78f}};
    add(lathe(can, 0, 2 * PI, 56), black, all);
    const glm::vec2 bezel[] = {{-1.15f, 1.80f}, {-1.27f, 1.72f}, {-1.27f, 1.52f}, {-1.12f, 1.42f}, {-0.86f, 1.38f}};
    add(lathe(bezel, 0, 2 * PI, 56), chrome, all);
    const glm::vec2 visor[] = {{-1.15f, 1.86f}, {-1.45f, -1.86f}, {-1.45f, -1.78f}};
    add(lathe(visor, 0.12f * PI, 0.88f * PI, 40, 1.25f), black, all, true);

    // LEDs in a hexagonal pack: the middle 7 run hottest, then the 12 round them.
    std::array<std::vector<glm::vec3>, 3> leds;
    constexpr float PITCH = 0.285f;
    for (int row = -5; row <= 5; row++)
      for (int col = -5; col <= 5; col++) {
        const glm::vec3 p(-0.93f, float(row) * PITCH * 0.866f, (float(col) + (row & 1 ? 0.5f : 0.0f)) * PITCH);
        const float r = std::hypot(p.y, p.z);
        if (r < 1.27f) leds[r < 1.1f * PITCH ? 0 : r < 2.1f * PITCH ? 1 : 2].push_back(p);
      }
    const gfx::Geometry led = gfx::Geometry(gfx::sphereGeometry(0.118f, 12, 8)).scale(0.8f, 1, 1);
    const glm::vec2 plate[] = {{-0.88f, 1.4f}, {-0.88f, 0.001f}};
    const glm::vec2 under[] = {{-1.45f, -1.78f}, {-1.15f, 1.78f}};
    for (size_t i = 0; i < 4; i++) {
      StartGate::Lamp& l = gate.lamps[i];
      l.plate = paint(0x04050a, 0.35f, 0.2f);
      l.hood = paint(0x0a0d14, 0.4f, 0.2f);
      for (size_t k = 0; k < leds.size(); k++) {
        std::vector<glm::mat4> spots;
        for (const glm::vec3& p : leds[k]) spots.push_back(lamp[i] * at(p.x, p.y, p.z));
        add(led, l.leds[k] = paint(0x566072, 0.15f, 0, 1), std::move(spots));
      }
      add(lathe(plate, 0, 2 * PI, 40), l.plate, {lamp[i]});
      add(lathe(under, 0.12f * PI, 0.88f * PI, 40, 1.25f), l.hood, {lamp[i]});
    }
  }

  // 4. The line: lacquered checks over the tile art's thin one, between two strips of light. It spans
  // the road like the cartridge's: the column of 0x9B tiles just before startX.
  {
    int32_t first = startTy, last = startTy;
    const auto chequered = [&](int32_t ty) { return track.tiles[size_t(ty & 511) * 1024 + size_t((startTx - 1) & 1023)] == 0x9b; };
    while (first > lineTop && chequered(first - 1)) first--;
    while (last < lineBot && chequered(last + 1)) last++;
    const float z0 = float(first * TILE_WORLD_SIZE) - origin.z, z1 = float((last + 1) * TILE_WORLD_SIZE) - origin.z;
    constexpr float X = -1, TOP = 0.03f;  // the tile art's centre; under the ships' contact shadows
    const float mid = (z0 + z1) / 2, wide = z1 - z0;
    add(gfx::boxGeometry(4.3f, 0.02f, wide), dark, {at(X, TOP - 0.018f, mid)});
    std::vector<glm::mat4> whites, blacks;
    for (int c = 0; c < int(std::lround(wide)); c++)
      for (int r = 0; r < 4; r++)
        ((c + r) % 2 ? whites : blacks).push_back(at(X + float(r) - 1.5f, TOP - 0.01f, z0 + float(c) + 0.5f));
    const gfx::Geometry check = gfx::boxGeometry(0.95f, 0.02f, 0.95f);
    add(check, white, std::move(whites));
    add(check, dark, std::move(blacks));
    add(gfx::boxGeometry(0.16f, 0.04f, wide), gate.line, {at(X - 2.3f, TOP, mid), at(X + 2.3f, TOP, mid)});
  }

  add(std::move(body), shell, {}, true);
  add(std::move(inlay), black, {}, true);
  add(std::move(neon), gate.neon);
  return gate;
}

std::vector<glm::vec3> StartGate::lightsOn() const {
  std::vector<glm::vec3> on;
  for (int i = 0; i < lit; i++) on.push_back(lamps[size_t(i)].pos);
  return on;
}

void updateStartGate(StartGate& gate, const RaceSession& session, double dt) {
  const int phase = session.raceStarted ? 0 : session.countdownPhase;
  if (phase != gate.phase) gate.phase = phase, gate.since = 0;
  else gate.since += dt;

  constexpr glm::vec3 RED(1.0f, 0.03f, 0.02f), AMBER(1.0f, 0.36f, 0.01f), GREEN(0.03f, 1.0f, 0.22f);
  const float t = float(gate.since), flash = std::exp(-t / 0.16f);
  gate.lit = std::clamp(4 - phase, 0, 4);
  gate.color = phase == 0 ? GREEN : phase == 1 ? AMBER : RED;
  // The greens calm down once the field has left.
  gate.level = (1 + 1.3f * flash) * (phase == 0 ? glm::mix(1.0f, 0.45f, glm::smoothstep(2.5f, 4.0f, t)) : 1.0f);

  for (int i = 0; i < 4; i++) {
    const StartGate::Lamp& l = gate.lamps[size_t(i)];
    const float on = i < gate.lit ? gate.level : 0;
    // The outer LEDs stay under the tone mapper's white, so their colour is pure; the middle ones burn
    // at the same luminance whatever the colour, over the bloom's threshold.
    const auto glow = [&](gfx::StandardMaterial& m, float gain) { m.emissive = gate.color, m.emissiveIntensity = on * gain; };
    glow(*l.leds[1], 2.2f);
    glow(*l.leds[2], 1.2f);
    glow(*l.plate, 0.35f);
    glow(*l.hood, 0.25f);
    gfx::StandardMaterial& hot = *l.leds[0];
    hot.emissive = glm::mix(gate.color, glm::vec3(1.0f, 0.75f, 0.35f), 0.14f);
    hot.emissiveIntensity = on * 6.0f / glm::dot(hot.emissive, glm::vec3(0.2126f, 0.7152f, 0.0722f));
  }

  // The seams beat with the lamps, go green with them, then settle back to blue.
  const float settle = phase == 0 ? glm::smoothstep(0.8f, 2.2f, t) : 0.0f;
  const bool waiting = phase >= 4;
  const auto seam = [&](gfx::StandardMaterial& m, float idle, float beat) {
    if (waiting) m.emissive = IDLE * idle;
    else if (phase == 0) m.emissive = glm::mix(gate.color * (idle * 0.7f + beat * flash), IDLE * idle, settle);
    else m.emissive = gate.color * (beat * (0.35f + 0.65f * flash));
    m.emissiveIntensity = 1;
  };
  seam(*gate.neon, 2.6f, 2.0f);
  seam(*gate.line, 2.2f, 2.6f);
}

StartGateMirror::StartGateMirror(gfx::Device& dev, const gfx::RenderTarget& target)
    : quad_(dev, gfx::planeGeometry(1, 1).rotateX(-PI / 2)) {
  gfx::PipelineDesc d;
  d.vert = FNERO_SHADER(gate_mirror_vert);
  d.frag = FNERO_SHADER(gate_mirror_frag);
  d.blending = gfx::Blending::normal;
  d.premultipliedAlpha = true;
  d.depthWrite = false;
  d.polygonOffsetFactor = d.polygonOffsetUnits = -2;
  pipeline_ = gfx::Pipeline(dev, d.target(target));
}

void StartGateMirror::draw(gfx::Pass& pass, const StartGate& gate) const {
  if (!gate.lit) return;
  struct {
    glm::vec4 lamp[4], colorLit;
  } u;
  for (size_t i = 0; i < 4; i++) u.lamp[i] = glm::vec4(gate.lamps[i].pos, LAMP_RADIUS);
  u.colorLit = glm::vec4(gate.color * gate.level * 1.4f, float(gate.lit));
  // From under the lamps to 160 units before them, as wide as the widest road.
  const glm::vec3 middle = (gate.lamps[0].pos + gate.lamps[3].pos) * 0.5f;
  const glm::mat4 road = glm::translate(glm::mat4(1.0f), {middle.x - 80, 0.055f, middle.z});
  pass.bind(pipeline_);
  pass.fragmentUniforms(1, u);
  pass.draw(quad_, glm::scale(road, {160, 1, 44}));
}

}  // namespace fnero
