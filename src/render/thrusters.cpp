#include "render/thrusters.h"

#include <algorithm>
#include <cmath>
#include <numbers>

#include "gfx/device.h"
#include "shaders/thruster_halo_frag.h"
#include "shaders/thruster_halo_vert.h"
#include "shaders/thruster_mirror_frag.h"
#include "shaders/thruster_mirror_vert.h"
#include "shaders/thruster_nozzle_frag.h"
#include "shaders/thruster_nozzle_vert.h"
#include "shaders/thruster_plume_frag.h"
#include "shaders/thruster_plume_vert.h"
#include "shaders/thruster_trail_frag.h"
#include "shaders/thruster_trail_vert.h"

namespace fnero {

namespace {

const glm::dvec3 BOOST_TINT(0.12, 0.55, 1);  // new THREE.Color(0.12, 0.55, 1): linear already
// Idling reactor: a cool yellow pilot flame. The team hue is the hot, throttled-up state.
const glm::dvec3 PILOT_TINT(1, 0.72, 0.1);
const double PILOT_REACH = 0.45;  // flame length on idle, world units
const glm::dvec3 BACK(0, 0, 1);
const double EXIT_OPEN = 1, EXIT_SHUT = 0.54;  // iris exit, in rim radii
const double SEAL_INSET = 0.06;                // the seals slide under the flaps

// three's Color.js hue2rgb (called as hue2rgb(q, p, t) by setHSL, kept verbatim).
double hue2rgb(double p, double q, double t) {
  if (t < 0) t += 1;
  if (t > 1) t -= 1;
  if (t < 1.0 / 6) return p + (q - p) * 6 * t;
  if (t < 1.0 / 2) return q;
  if (t < 2.0 / 3) return p + (q - p) * 6 * (2.0 / 3 - t);
  return p;
}

// Color.setHSL in the working colour space.
glm::dvec3 colorFromHSL(double h, double s, double l) {
  h = std::fmod(std::fmod(h, 1) + 1, 1);  // euclideanModulo(h, 1)
  s = std::clamp(s, 0.0, 1.0);
  l = std::clamp(l, 0.0, 1.0);
  if (s == 0) return glm::dvec3(l);
  const double p = l <= 0.5 ? l * (1 + s) : l + s - (l * s);
  const double q = (2 * l) - p;
  return {hue2rgb(q, p, h + 1.0 / 3), hue2rgb(q, p, h), hue2rgb(q, p, h - 1.0 / 3)};
}

struct HSL {
  double h, s, l;
};

// Color.getHSL in the working colour space.
HSL getHSL(const glm::dvec3& c) {
  const double r = c.r, g = c.g, b = c.b;
  const double max = std::max({r, g, b}), min = std::min({r, g, b});
  double hue = 0, saturation = 0;
  const double lightness = (min + max) / 2.0;
  if (min != max) {
    const double delta = max - min;
    saturation = lightness <= 0.5 ? delta / (max + min) : delta / (2 - max - min);
    if (max == r) hue = (g - b) / delta + (g < b ? 6 : 0);
    else if (max == g) hue = (b - r) / delta + 2;
    else hue = (r - g) / delta + 4;
    hue /= 6;
  }
  return {hue, saturation, lightness};
}

}  // namespace

/** Plasma hue from the hull paint. Pure blue whitens to violet and pure yellow to cream: steer both clear. */
glm::dvec3 engineTint(uint32_t paint) {
  const HSL hsl = getHSL(colorFromHex(paint));
  const double deg = hsl.h * 360;
  const double hue = hsl.s < 0.2 || (deg > 195 && deg < 255) ? 208 : deg > 40 && deg < 80 ? 34 : deg;
  return colorFromHSL(hue / 360, 1, 0.5);
}

Thrusters::Thrusters(Object3D& root, Object3D& body, std::span<const Jet> specs, double unit, double scale,
                     uint32_t paint)
    : root_(&root), body_(&body) {
  base_ = engineTint(paint);
  color = tint = base_;
  uTime = 0, uPower = 0, uBoost = 0, uReach = 1;

  const size_t count = std::min<size_t>(specs.size(), MAX_JETS);
  for (size_t j = 0; j < count; j++) {
    const Jet& spec = specs[j];
    const double r = (spec.radius - 0.5) * unit;
    const double flame = std::min(r * scale, FLAME_RADIUS);
    radii.push_back(flame);
    ThrusterJet jet;
    jet.position = {spec.x * unit, (spec.y + 0.5) * unit, (spec.z + 0.5) * unit + 0.01};
    jet.scale = glm::dvec3(r);
    // The vertex shaders resize all three; only the flame and its halo follow the flame radius.
    jet.plume.scale = glm::dvec3(flame / (r * scale));
    jet.halo.scale = glm::dvec3(flame / (r * scale));
    jets.push_back(jet);
  }
  for (glm::dvec4& n : nozzles) n = {0, 0, 0, 1};  // new THREE.Vector4()
}

void Thrusters::update(double throttle, bool boost, double timeSec, double altitude, bool engaged) {
  Object3D& root = *root_;
  Object3D& body = *body_;
  const double dt = std::min(0.1, std::max(0.0, timeSec - last_));
  last_ = timeSec;
  // Ignition punch: the flame overshoots for a fraction of a second when a boost lights.
  kick_ = boost && !wasBoost_ ? 1 : kick_ * std::exp(-dt * 5);
  wasBoost_ = boost;
  boostMix_ += ((boost ? 1 : 0) - boostMix_) * (1 - std::exp(-dt * 10));
  // Reactor spool: off the throttle it never goes out, it drops to a yellow pilot flame. Throttling
  // up punches an ignition flash and heats it to the team hue; it stutters while crossing over.
  const bool on = engaged || boost;
  ignite_ = on && !wasOn_ ? 1 : ignite_ * std::exp(-dt * 14);
  wasOn_ = on;
  spool_ += ((on ? 1 : 0) - spool_) * (1 - std::exp(-dt * (on ? 16 : 9)));
  lit = glm::smoothstep(0.0, 1.0, spool_);
  const double sputter = 1 + 1.6 * lit * (1 - lit) * std::sin(timeSec * 157 + 3 * std::sin(timeSec * 41));
  const double glow = (0.3 + 0.7 * lit) * sputter + ignite_ * 1.4;
  const double t = std::min(1.2, std::max(0.0, throttle));
  const double flicker = 1 + 0.05 * std::sin(timeSec * 71) + 0.04 * std::sin(timeSec * 113 + 1.7);
  const double steady = 0.35 + t * 3.2 + boostMix_ * 2.4 + kick_ * 2.5;
  const glm::dvec3 hot = base_ + (BOOST_TINT - base_) * (boostMix_ * 0.85);  // Color.lerpColors
  tint = PILOT_TINT + (hot - PILOT_TINT) * lit;
  color = tint * glow;
  uTime = timeSec;
  uBoost = boostMix_;
  uPower = (0.35 + t * 0.65 + boostMix_ * 0.5 + kick_ * 0.9) * glow;
  // Never zero: the plume and mirror shaders divide by the reach.
  const double reach = PILOT_REACH + (steady - PILOT_REACH) * lit;
  uReach = std::max(0.05, (reach + ignite_ * 1.2) * flicker * sputter);
  // The iris snaps half shut with the throttle, then tightens with speed; the boost clamps it down.
  const double shut = std::min(1.0, lit * (0.55 + 0.3 * std::min(1.0, t)) + 0.15 * boostMix_);
  iris_ += (shut - iris_) * (1 - std::exp(-dt * 9));
  exitRadius = EXIT_OPEN + (EXIT_SHUT - EXIT_OPEN) * iris_;

  // Fresh world transforms: the caller has just moved the rig this frame.
  root.updateMatrixWorld();
  body.updateMatrixWorld(root.matrixWorld);
  // Thrust vectoring: the nozzles swing with the rudders and take the flame, trail and mirror along.
  // All of them stay on that one axis, whatever way the machine slides: the gas leaves with the speed
  // of the hull, so only the nozzle decides where it goes, and a jet never bends in a corner.
  const glm::dvec3 aim(std::sin(vectoring), 0, std::cos(vectoring));
  axis = transformDirection(aim, body.matrixWorld);
  exitCenter = aim * std::sqrt(PETAL_LENGTH * PETAL_LENGTH - (1 - exitRadius) * (1 - exitRadius));
  uDeck = root.position.y + 0.05;
  mirrorVisible = altitude >= -0.5;

  for (size_t j = 0; j < jets.size(); j++) {
    ThrusterJet& jet = jets[j];
    jet.updateMatrixWorld(body.matrixWorld);
    jet.plume.position = jet.halo.position = exitCenter;  // the flame leaves from the iris
    jet.plume.quaternion = quaternionFromUnitVectors(BACK, aim);
    nozzles[j] = glm::dvec4(glm::dvec3(jet.matrixWorld * glm::dvec4(exitCenter, 1)), radii[j]);
  }
}

void Thrusters::updateMatrixWorld() {
  for (ThrusterJet& jet : jets) {
    jet.updateMatrixWorld(body_->matrixWorld);
    jet.nozzle.updateMatrixWorld(jet.matrixWorld);
    jet.plume.updateMatrixWorld(jet.matrixWorld);
    jet.halo.updateMatrixWorld(jet.matrixWorld);
  }
}

glm::dmat4 Thrusters::petal(int i) const {
  const double angle = i * 2 * std::numbers::pi / PETALS, hinge = i % 2 ? 1 - SEAL_INSET : 1;
  const glm::dvec3 out(std::cos(angle), std::sin(angle), 0);
  const glm::dvec3 z = glm::normalize(exitCenter + out * (exitRadius - 1));
  const glm::dvec3 y = glm::normalize(out - z * glm::dot(out, z)), x = glm::cross(y, z);
  return {glm::dvec4(x, 0), glm::dvec4(y, 0), glm::dvec4(z, 0), glm::dvec4(out * hinge, 1)};
}

// --- GPU ------------------------------------------------------------------------------------------

ThrusterRenderer::ThrusterRenderer(gfx::Device& dev, const gfx::RenderTarget& target) {
  // THREE.ShaderMaterial({ transparent: true, premultipliedAlpha: true, depthWrite: false, ...extra })
  auto material = [&](gfx::ShaderSource vert, gfx::ShaderSource frag, gfx::Side side, float offset = 0) {
    gfx::PipelineDesc d;
    d.vert = vert;
    d.frag = frag;
    d.blending = gfx::Blending::normal;
    d.premultipliedAlpha = true;
    d.depthWrite = false;
    d.side = side;
    d.polygonOffsetFactor = d.polygonOffsetUnits = offset;
    return gfx::Pipeline(dev, d.target(target));
  };
  plume_ = material(FNERO_SHADER(thruster_plume_vert), FNERO_SHADER(thruster_plume_frag), gfx::Side::front);
  nozzle_ = material(FNERO_SHADER(thruster_nozzle_vert), FNERO_SHADER(thruster_nozzle_frag), gfx::Side::front);
  halo_ = material(FNERO_SHADER(thruster_halo_vert), FNERO_SHADER(thruster_halo_frag), gfx::Side::front);
  mirror_ = material(FNERO_SHADER(thruster_mirror_vert), FNERO_SHADER(thruster_mirror_frag), gfx::Side::double_side, -2);
  trail_ = material(FNERO_SHADER(thruster_trail_vert), FNERO_SHADER(thruster_trail_frag), gfx::Side::double_side);

  plumeGeo_ = gfx::Mesh(dev, gfx::boxGeometry(2, 2, 1).translate(0, 0, 0.5f));
  nozzleGeo_ = gfx::Mesh(dev, gfx::circleGeometry(1, 32));
  haloGeo_ = gfx::Mesh(dev, gfx::planeGeometry(8, 8));
  mirrorGeo_ = gfx::Mesh(dev, gfx::planeGeometry(1, 1).translate(0.5f, 0.5f, 0));
}

void ThrusterRenderer::draw(gfx::Pass& pass, Layer layer, const Thrusters& t, int jet) const {
  if (layer == mirror && !t.mirrorVisible) return;
  ThrusterUniforms u{};
  for (int i = 0; i < MAX_JETS; i++) u.uNozzle[i] = glm::vec4(t.nozzles[i]);
  u.uAxis = glm::vec3(t.axis);
  u.uTime = float(t.uTime);
  u.uTint = glm::vec3(t.tint);
  u.uPower = float(layer == mirror ? t.uPower * (0.25 + 0.75 * t.lit) : t.uPower);
  u.uBoost = float(t.uBoost);
  u.uReach = float(t.uReach);
  u.uDeck = float(t.uDeck);
  u.uJets = int32_t(t.jets.size());

  const gfx::Pipeline* pipeline = nullptr;
  const gfx::Mesh* mesh = nullptr;
  glm::mat4 model(1.0f);
  switch (layer) {
    case mirror: pipeline = &mirror_, mesh = &mirrorGeo_; break;
    case trail: pipeline = &trail_, mesh = &mirrorGeo_, model = glm::mat4(t.jets[jet].plume.matrixWorld); break;
    case nozzle: pipeline = &nozzle_, mesh = &nozzleGeo_, model = glm::mat4(t.jets[jet].nozzle.matrixWorld); break;
    case plume: pipeline = &plume_, mesh = &plumeGeo_, model = glm::mat4(t.jets[jet].plume.matrixWorld); break;
    case halo: pipeline = &halo_, mesh = &haloGeo_, model = glm::mat4(t.jets[jet].halo.matrixWorld); break;
  }
  pass.bind(*pipeline);
  pass.vertexUniforms(2, u);
  pass.fragmentUniforms(1, u);
  pass.draw(*mesh, model);
}

}  // namespace fnero
