#include "engine/wall_collision.h"

#include <algorithm>
#include <cstdlib>

namespace fnero {
namespace {

// $0CC0–$0CC1. The high byte counts consecutive outer rail contacts.
// $0D50 supplies the two special scrape flags on otherwise driveable tiles.
constexpr int32_t INNER = 0x10;
constexpr int32_t FIRST = 0x120;
constexpr int32_t SECOND = 0x220;
constexpr int32_t SUSTAINED = 0x340;
constexpr int32_t OUTSIDE = 0xff80;

int32_t distance(int32_t a, int32_t b) {
  const int32_t d = std::abs(a - b);
  return std::min(d, 192 - d);
}

// $E6F8–$E7A5. Reflect across the segment only if it points closer
// to the target. Otherwise turn halfway back, rounding both angles
// down separately before adding them, including across north.
int32_t deflect(int32_t contact, int32_t incoming, int32_t segment, int32_t target) {
  if (contact == OUTSIDE) return target;
  if (contact != SUSTAINED) {
    const int32_t reflected = (2 * segment - incoming + 192) % 192;
    if (distance(reflected, target) <= distance(incoming, target)) return reflected;
  }
  const int32_t wrap = std::abs(target - incoming) >= 96 ? 96 : 0;
  return ((target >> 1) + (incoming >> 1) + wrap) % 192;
}

}  // namespace

void updateWallContact(RacerState& r, int32_t segment, int32_t target) {
  const int32_t tile = r.tileId, old = r.wallContact;
  int32_t contact = 0;
  if (!r.airborne || r.lowHop) {
    if (tile < 0x69) contact = INNER;
    else if (tile >= 0xd0) contact = OUTSIDE;
    else if (tile < 0x82 || tile == 0xa5) {
      if (old == OUTSIDE) contact = OUTSIDE;
      else if (old == FIRST) contact = SECOND;
      else if (old == SECOND || old == SUSTAINED) contact = SUSTAINED;
      else contact = FIRST;
    } else if (!r.airborne && tile == 0xa6) contact = 8;
    else if (!r.airborne && (tile == 0x9e || tile == 0xa1 || tile == 0xa2)) contact = 4;
  }
  r.wallContact = contact;
  if (contact < FIRST) return;
  if (contact != SECOND) r.speed = std::max(r.speed, contact == OUTSIDE ? 0x100 : 0x80);
  r.moveAngle = deflect(contact, toInt32(r.moveAngle) >> 8, segment, target) << 8;
}

int32_t wallSpin(const RacerState& r, int32_t segment) {
  if (!(r.wallContact & 0xc0) || r.speed < 0x800) return 0;
  const int32_t delta = ((toInt32(r.heading) >> 8) - segment - 1) & 255;
  return (delta < 0x30 || (delta >= 0x60 && delta < 0x90)) ? 0x140 : -0x140;
}

bool applyWallContact(RacerState& r, const MachinePhysics& machine, std::vector<RaceEvent>& events, int32_t side) {
  if (!r.wallContact || r.finished) return false;
  const bool destroyed = !r.invulnFrames && r.energy < 0;
  const bool hard = r.wallContact >= FIRST;
  if (hard) r.wallStunFrames = machine.wallStunFrames;
  if (!r.invulnFrames) {
    r.invulnFrames = hard ? 9 : 2;
    // $8837 checks the sign of the old power word before subtracting.
    if (!destroyed) {
      r.energy -= hard ? machine.damageWallSlam : machine.damageRailScrape;
    }
    RaceEvent e{hard ? RaceEventType::wall_slam : RaceEventType::rail_scrape, r.x, r.y, r.z, r.id, {}, {}, {}};
    e.side = side;
    e.intensity = hard ? 1 : 0.5;
    events.push_back(e);
  }
  if (r.speed >= machine.wallMinSpeed) r.speed -= 0x10;
  return destroyed;
}

}  // namespace fnero
