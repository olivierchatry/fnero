#pragma once
// Port of src/engine/opponentPool.ts.
#include <cstdint>
#include <optional>
#include <vector>

#include "engine/course.h"
#include "engine/fzero_physics.h"

namespace fnero {

struct RaceSession;  // engine/fzero_race.h

// $DECE–$E2C3. There are four live CPU slots in the Grand Prix. A slot
// number is a memory address in the original game, not a racer's identity.
// Holds pointers into RaceSession::racers, which must not be resized.
class OpponentPool {
 public:
  explicit OpponentPool(std::vector<RacerState>& racers);

  int32_t leadersAway() const { return static_cast<int32_t>(ahead.size()); }
  int32_t localPlace() const;

  PlayerCourse& step(RaceSession& s, std::vector<RaceEvent>& events, double dt);

 private:
  enum class PlacementKind { catchUp, behind, ahead };
  struct Placement {
    RacerState* slot;
    PlacementKind kind;
    RacerState* nextBehind = nullptr;
  };
  struct LastCatch {
    int32_t id;
    int32_t gate;
  };

  int32_t gate(const RaceSession& s, const RacerState& r) const;
  void rank(const RaceSession& s);
  int32_t threshold(const RaceSession& s) const;
  int32_t offset(const RaceSession& s, int32_t gate, int32_t amount) const;
  void stage(RaceSession& s, const Placement& placement, int32_t gate);
  void tryPlacement(RaceSession& s, Placement placement);
  void setMachine(const RaceSession& s, RacerState& r, int32_t hero, bool lapped = false, bool bomb = false);
  void recycleLeader(RaceSession& s);
  void restoreLeader(RaceSession& s);
  void catchUp(RaceSession& s, int32_t place);
  void passTraffic(RaceSession& s, RacerState& r);
  void chooseSlot(RaceSession& s);

  std::vector<RacerState*> order;
  std::vector<int32_t> ahead;    // $1100/$1118, -1 denotes a bumper
  std::vector<int32_t> reserve;  // $10E1, displaced main rivals
  std::optional<Placement> pending;
  std::optional<LastCatch> lastCatch;
  int32_t lapped = 0;
  int32_t line = 0;
  int32_t passCount = 0;
  int32_t cooldown = 0;
  int32_t bombPeriod = 4;
  int32_t clock = 0x7e;  // $51 on the PAL opening grid
  int32_t playerGate = -1;
};

}  // namespace fnero
