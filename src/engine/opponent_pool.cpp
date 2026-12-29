#include "engine/opponent_pool.h"

#include <algorithm>
#include <cmath>

#include "engine/cpu_driver.h"
#include "engine/fzero_race.h"
#include "engine/hull_contact.h"

namespace fnero {
namespace {

// Index for TS `checkpoints[(gate + n) % n]`. A gate below -n would read
// `undefined` there and throw; wrap it instead of reading out of bounds.
int32_t wrapIndex(int32_t gate, int32_t n) { return ((gate % n) + n) % n; }

}  // namespace

OpponentPool::OpponentPool(std::vector<RacerState>& racers) {
  for (RacerState& r : racers)
    if (!r.isGhost) order.push_back(&r);
  std::stable_sort(order.begin(), order.end(), [](const RacerState* a, const RacerState* b) { return a->rank < b->rank; });
}

int32_t OpponentPool::localPlace() const {
  for (size_t i = 0; i < order.size(); i++) {
    if (order[i]->isPlayer) return static_cast<int32_t>(i) + 1;
  }
  return 0;
}

int32_t OpponentPool::gate(const RaceSession& s, const RacerState& r) const {
  return r.isPlayer ? playerGate : s.drivers.at(r.id).gate;
}

void OpponentPool::rank(const RaceSession& s) {
  // $E8E2 is stable. A tie between checkpoints retains the last passing order.
  std::stable_sort(order.begin(), order.end(),
                   [&](const RacerState* a, const RacerState* b) { return gate(s, *a) > gate(s, *b); });
  for (size_t i = 0; i < order.size(); i++) {
    order[i]->rank = static_cast<int32_t>(ahead.size() + i + 1);
  }
}

int32_t OpponentPool::threshold(const RaceSession& s) const {
  const auto& data = s.rom->rawRom;
  const RacerState& p = *s.player;
  const int32_t n = static_cast<int32_t>(s.track->checkpoints.size());
  const int32_t gate = wrapIndex(playerGate, n);
  const int32_t tight = data[0x5ec9 + std::max(0, std::min(4, p.lap - 1))];
  const int32_t row = s.track->checkpoints[gate].flags & 0x80 ? 3 : p.rank < 6 ? 0 : p.rank < tight ? 1 : 2;
  const int32_t ptr = 0x17bc2 + classOf(s.difficulty) * 8 + row * 2;
  return data[ptr] | (data[ptr + 1] << 8);
}

// $E1FA / $E226 wrap at the final gate ($AD). A placement three gates behind gate 0
// lands at $AD - 3 on the previous lap.
int32_t OpponentPool::offset(const RaceSession& s, int32_t gate, int32_t amount) const {
  const int32_t n = static_cast<int32_t>(s.track->checkpoints.size());
  const int32_t lap = static_cast<int32_t>(std::floor(double(gate) / n)), index = gate - lap * n + amount;
  if (index < 0) return lap * n + index - 1;
  if (index >= n - 1 && amount > 0) return (lap + 1) * n;
  return lap * n + index;
}

void OpponentPool::stage(RaceSession& s, const Placement& placement, int32_t gate) {
  RacerState& r = *placement.slot;
  const CpuDriver& old = s.drivers.at(r.id);
  CpuDriver driver(*s.rom, *s.track, r, s.difficulty, s.mode == GameMode::practice);
  driver.stage(r, s, gate, old);
  s.drivers.insert_or_assign(r.id, std::move(driver));
  r.spawnSerial++;
  pending = placement;
}

// $E295 validates one candidate per tick. While a point is visible or
// too close, move the candidate one gate farther in its search direction.
void OpponentPool::tryPlacement(RaceSession& s, Placement placement) {
  RacerState& r = *placement.slot;
  CpuDriver& driver = s.drivers.at(r.id);
  const Mode7View view = mode7View(r, s);
  const bool forward = placement.kind == PlacementKind::ahead;
  const bool far = view.distance >= (forward ? 0x1b00 : threshold(s));
  const bool sameGate = placement.nextBehind && driver.gate == gate(s, *placement.nextBehind);
  bool clear = onRoad(*s.track, r.x, r.y);
  if (clear) {
    for (const RacerState& other : s.racers) {
      if (&other != &r && !other.exploded && !other.aiPending && hullContact(*s.rom, r, other)) {
        clear = false;
        break;
      }
    }
  }
  if (!view.visible && (far || sameGate) && clear) {
    driver.release(r, s);
    pending.reset();
    rank(s);
  } else {
    const int32_t next = offset(s, driver.gate, forward ? 1 : -1);
    driver.stage(r, s, next, driver);
  }
}

void OpponentPool::setMachine(const RaceSession& s, RacerState& r, int32_t hero, bool lapped, bool bomb) {
  r.isHeroRival = hero != -1;
  r.aiLapped = lapped;
  r.aiStationary = false;
  r.aiIsExplosiveBumper = bomb;
  r.machineIndex = r.isHeroRival ? hero : lapped ? passCount & 1 : ++line & 1;
  r.paletteIndex = r.isHeroRival ? 4 + hero : lapped ? bomb ? 3 : 2 : r.machineIndex;
  r.name = r.isHeroRival ? s.rom->machines[hero].name : bomb ? "SNAIL BOMB" : "BUMPER";
}

void OpponentPool::recycleLeader(RaceSession& s) {
  RacerState& first = *order[0];
  const Mode7View view = mode7View(first, s);
  if (view.visible || view.distance < 0x1b00 || s.drivers.at(first.id).target().flags & 0x80) return;
  ahead.push_back(first.isHeroRival ? first.machineIndex : -1);
  int32_t hero = -1;
  if (!reserve.empty()) {
    hero = reserve.back();
    reserve.pop_back();
  }
  setMachine(s, first, hero);
  const RacerState& tail = *order[4 - lapped];
  stage(s, {&first, PlacementKind::behind}, offset(s, gate(s, tail), -3));
}

void OpponentPool::restoreLeader(RaceSession& s) {
  RacerState& last = *order[4 - lapped];
  if (mode7View(last, s).visible || s.drivers.at(last.id).target().flags & 0x80) return;
  if (last.isHeroRival) reserve.push_back(last.machineIndex);
  const int32_t hero = ahead.back();
  ahead.pop_back();
  setMachine(s, last, hero);
  stage(s, {&last, PlacementKind::ahead}, offset(s, gate(s, *order[0]), 3));
}

void OpponentPool::catchUp(RaceSession& s, int32_t place) {
  if (place < 0 || place >= int32_t(order.size())) return;
  RacerState& r = *order[place];
  if (r.aiLapped || s.player->reverseWarning) return;
  const int32_t n = static_cast<int32_t>(s.track->checkpoints.size());
  if (s.track->checkpoints[wrapIndex(playerGate, n)].flags & 0x80) return;
  if (lastCatch && lastCatch->id == r.id && lastCatch->gate == playerGate) return;
  if (gate(s, r) == playerGate) return;
  const Mode7View view = mode7View(r, s);
  if (view.visible || view.distance < 0xa00) return;
  lastCatch = LastCatch{r.id, playerGate};
  RacerState* nextBehind = place + 1 < int32_t(order.size()) ? order[place + 1] : nullptr;
  stage(s, {&r, PlacementKind::catchUp, nextBehind}, offset(s, playerGate, -1));
}

// $E0A5–$E1E5 adds slower, lapped traffic from lap two onward. It has
// its own palette, speed table, and a course/class-specific bomb delay.
void OpponentPool::passTraffic(RaceSession& s, RacerState& r) {
  const auto& data = s.rom->rawRom;
  const TrackMetadata& meta = s.track->meta;
  const int32_t delay =
      data[0x17bda + data[0x17ffa + meta.leagueIndex] + classOf(s.difficulty) * 5 + meta.trackInLeague];
  if (!passCount) cooldown = delay;
  const bool bomb = cooldown == 0;
  if (!bomb) {
    cooldown--;
  } else {
    cooldown = delay + (clock & 1) + (clock >> 7);
    bombPeriod--;
  }
  passCount++;
  setMachine(s, r, -1, true, bomb);
  // $C1 and $E1 both explode on contact. Every fourth bomb ($E1)
  // also holds both brakes ($DE55) and skips the $0800 launch.
  if (!bombPeriod) {
    bombPeriod = 4;
    r.aiStationary = true;
  }
  const int32_t spacing = data[0x6132 + ((-passCount) & 7)];
  const int32_t n = static_cast<int32_t>(s.track->checkpoints.size());
  stage(s, {&r, PlacementKind::ahead}, offset(s, playerGate - n, spacing));
}

void OpponentPool::chooseSlot(RaceSession& s) {
  if (s.player->exploded) return;
  const int32_t place = localPlace();
  if (s.mode == GameMode::practice) return catchUp(s, place);
  const auto& data = s.rom->rawRom;
  const int32_t lap = std::min(4, std::max(0, s.player->lap - 1));
  if (lapped < data[0x5fbe + lap]) {
    RacerState& last = *order[4 - lapped];
    if (!last.isPlayer) {
      if (mode7View(last, s).visible) return;
      if (last.isHeroRival) reserve.push_back(last.machineIndex);
      lapped++;
      return passTraffic(s, last);
    }
  }
  if (lapped && !(clock & 2)) {
    RacerState& r = *order[clock & 0x80 ? 4 : 3];
    if (r.aiLapped) {
      const Mode7View view = mode7View(r, s);
      const bool passed = gate(s, r) + int32_t(s.track->checkpoints.size()) < playerGate;
      if (!view.visible && view.distance >= (passed ? 0x400 : 0xff00)) {
        passTraffic(s, r);
      }
    }
    return;
  }
  const int32_t desired = data[0x5fbb + lapped];
  if (place > desired) return recycleLeader(s);
  if (place < desired && !ahead.empty()) return restoreLeader(s);
  catchUp(s, place);
}

PlayerCourse& OpponentPool::step(RaceSession& s, std::vector<RaceEvent>& events, double dt) {
  PlayerCourse& route = advancePlayerCourse(*s.player, *s.track, *s.rom);
  if (s.player->finished || s.player->rankedOut) return route;
  clock = route.clock;
  playerGate = route.gate;

  // In the cartridge the controllers run before recycling, and movement
  // follows it. A newly placed slot gets neither a second step nor a hit.
  for (RacerState& r : s.racers) {
    if (!r.isPlayer && !r.isGhost && !r.aiPending) s.drivers.at(r.id).prepare(r, s, events, dt);
  }
  const std::optional<Placement> placing = pending;
  if (placing) {
    tryPlacement(s, *placing);
  } else {
    rank(s);
    chooseSlot(s);
  }
  for (RacerState& r : s.racers) {
    if (r.isPlayer || r.isGhost || r.aiPending || (placing && &r == placing->slot)) continue;
    s.drivers.at(r.id).move(r, s);
  }
  return route;
}

}  // namespace fnero
