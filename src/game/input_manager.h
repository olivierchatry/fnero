#pragma once
// Port of src/game/inputManager.ts: keyboard (physical keys, like KeyboardEvent.code) and the first
// gamepad, mapped exactly as the README "Controls" table.
//
// Contract:
// - handleEvent() for every SDL event (key down/up, window focus loss, gamepad hot-plug). The TS
//   window listeners are always on, so call it in the menu too: a boost press there latches.
// - poll() once per simulation tick, as main.ts does; it clears the boost latch.
// - Gamepad indices follow the browser's standard mapping, SDL's positional face buttons:
//   0 south (A), 1 east (B), 2 west (X), 3 north (Y), 4/5 shoulders, 6/7 triggers, 12-15 D-pad.
#include <SDL3/SDL.h>

#include <unordered_set>

#include "engine/fzero_physics.h"

namespace fnero {

class InputManager {
 public:
  InputManager() = default;
  ~InputManager();
  InputManager(const InputManager&) = delete;
  InputManager& operator=(const InputManager&) = delete;

  void handleEvent(const SDL_Event& e);
  PlayerInput poll();

 private:
  void onKeyDown(SDL_Scancode code, bool repeat);
  bool has(SDL_Scancode code) const { return keys.count(code) != 0; }

  std::unordered_set<int> keys;
  bool boostLatched = false;
  bool prevGamepadBoost = false;
  SDL_Gamepad* pad = nullptr;
};

}  // namespace fnero
