#pragma once
// Port of src/audio/spcPlayer.ts. The TS module instantiates spc.wasm; here the
// same blargg sources (third_party/spc) are linked and called directly.
#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

#include "Snes_Spc.h"
#include "rom/fzero_rom_parser.h"

namespace fnero {

/** The IPL upload stored by the cartridge, with its per-course patch applied. */
struct SoundProgram {
  int32_t entry;
  std::vector<uint8_t> ram;  // 0x10000 bytes
};

// Throws std::runtime_error on an unsupported driver or course selection.
SoundProgram readSoundProgram(std::span<const uint8_t> rom, const TrackMetadata* track = nullptr);

using Ports = std::array<int32_t, 4>;

struct AudioMessage {
  // unload (C++ only): the cartridge's program failed to load. Forget the previous one, so that a
  // later pause(false) cannot resume it, and ignore port writes until the next successful load.
  // pause: stops the chip. The game no longer sends it: the cartridge's pause keeps the song going.
  enum class Type { load, ports, pause, unload };
  Type type;
  // load only. Shared so that taking a message on the audio thread never allocates or frees.
  std::shared_ptr<const SoundProgram> program{};
  Ports ports{};  // load and ports
  bool paused = false;  // pause only
};

/** Stereo SPC output, linearly resampled to the audio device's clock. */
class SpcPlayer {
 public:
  explicit SpcPlayer(double sampleRate);
  SpcPlayer(const SpcPlayer&) = delete;
  SpcPlayer& operator=(const SpcPlayer&) = delete;

  void message(const AudioMessage& msg);
  // l and r have the same length.
  void fill(std::span<float> l, std::span<float> r);

 private:
  static constexpr int32_t BLOCK = 128;

  // bridge.cpp: boot, ports, render.
  uint8_t* boot(int32_t pc);
  void ports(const Ports& values);
  const short* render(int32_t frames);

  Snes_Spc chip{};
  std::array<short, 2048> pcm{};
  const double step;
  double position = BLOCK;
  int32_t left = 0;
  int32_t right = 0;
  bool paused = true;
  // C++ only: no program booted. Writing a port to a chip that was never booted runs its CPU
  // without its cycle table, which never returns (codex final review, finding 4).
  bool loaded = false;
};

}  // namespace fnero
