#include "game/input_manager.h"

#include <algorithm>

namespace fnero {

InputManager::~InputManager() {
  if (pad) SDL_CloseGamepad(pad);
}

void InputManager::onKeyDown(SDL_Scancode code, bool) {
  // A held key repeats with `code` already in the set, so only a fresh press latches the S-Jet.
  if (!has(code) && (code == SDL_SCANCODE_SPACE || code == SDL_SCANCODE_LSHIFT || code == SDL_SCANCODE_RSHIFT)) {
    boostLatched = true;
  }
  keys.insert(code);
}

void InputManager::handleEvent(const SDL_Event& e) {
  switch (e.type) {
    case SDL_EVENT_KEY_DOWN: onKeyDown(e.key.scancode, e.key.repeat); break;
    case SDL_EVENT_KEY_UP: keys.erase(e.key.scancode); break;
    case SDL_EVENT_WINDOW_FOCUS_LOST: keys.clear(); break;  // window 'blur'
    case SDL_EVENT_GAMEPAD_ADDED:
      if (!pad) pad = SDL_OpenGamepad(e.gdevice.which);
      break;
    case SDL_EVENT_GAMEPAD_REMOVED:
      if (pad && SDL_GetGamepadID(pad) == e.gdevice.which) {
        SDL_CloseGamepad(pad);
        pad = nullptr;
        int count = 0;
        if (SDL_JoystickID* ids = SDL_GetGamepads(&count)) {  // navigator.getGamepads()[0]
          if (count > 0) pad = SDL_OpenGamepad(ids[0]);
          SDL_free(ids);
        }
      }
      break;
    default: break;
  }
}

PlayerInput InputManager::poll() {
  PlayerInput in;
  in.gas = has(SDL_SCANCODE_UP) || has(SDL_SCANCODE_W) || has(SDL_SCANCODE_Z);
  in.brake = has(SDL_SCANCODE_DOWN) || has(SDL_SCANCODE_S) || has(SDL_SCANCODE_X);
  in.left = has(SDL_SCANCODE_LEFT) || has(SDL_SCANCODE_A);
  in.right = has(SDL_SCANCODE_RIGHT) || has(SDL_SCANCODE_D);
  in.bankLeft = has(SDL_SCANCODE_Q) || has(SDL_SCANCODE_LEFTBRACKET) || has(SDL_SCANCODE_J);
  in.bankRight = has(SDL_SCANCODE_E) || has(SDL_SCANCODE_RIGHTBRACKET) || has(SDL_SCANCODE_L);
  in.boost = boostLatched || has(SDL_SCANCODE_SPACE) || has(SDL_SCANCODE_LSHIFT) || has(SDL_SCANCODE_RSHIFT);
  in.airGlide = has(SDL_SCANCODE_DOWN) || has(SDL_SCANCODE_S);
  in.airDive = has(SDL_SCANCODE_F) || has(SDL_SCANCODE_LCTRL);

  boostLatched = false;

  // Gamepad (SNES / Xbox / PlayStation layout)
  if (pad) {
    auto axis = [&](SDL_GamepadAxis a) { return std::clamp(SDL_GetGamepadAxis(pad, a) / 32767.0, -1.0, 1.0); };
    auto button = [&](SDL_GamepadButton b) { return SDL_GetGamepadButton(pad, b); };
    // Standard-mapping triggers are analog buttons; Chromium reports them pressed past the XInput
    // trigger threshold (30 / 255).
    auto trigger = [&](SDL_GamepadAxis a) { return axis(a) > 30.0 / 255.0; };
    const double axX = axis(SDL_GAMEPAD_AXIS_LEFTX);
    const double axY = axis(SDL_GAMEPAD_AXIS_LEFTY);
    if (axX < -0.25 || button(SDL_GAMEPAD_BUTTON_DPAD_LEFT)) in.left = true;
    if (axX > 0.25 || button(SDL_GAMEPAD_BUTTON_DPAD_RIGHT)) in.right = true;
    if (axY > 0.35 || button(SDL_GAMEPAD_BUTTON_DPAD_DOWN)) in.airGlide = true;
    if (axY < -0.35 || button(SDL_GAMEPAD_BUTTON_DPAD_UP)) in.airDive = true;

    if (button(SDL_GAMEPAD_BUTTON_SOUTH) || trigger(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER)) in.gas = true;   // A / R2
    if (button(SDL_GAMEPAD_BUTTON_WEST) || trigger(SDL_GAMEPAD_AXIS_LEFT_TRIGGER)) in.brake = true;   // X / L2
    if (button(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER)) in.bankLeft = true;                                // L1
    if (button(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER)) in.bankRight = true;                              // R1

    const bool gpBoost = button(SDL_GAMEPAD_BUTTON_EAST) || button(SDL_GAMEPAD_BUTTON_NORTH);  // B / Y
    if (gpBoost && !prevGamepadBoost) in.boost = true;
    prevGamepadBoost = gpBoost;
  }
  return in;
}

}  // namespace fnero
