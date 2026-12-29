#include "audio/spc_player.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>

namespace fnero {

namespace {
constexpr double SPC_RATE = 32000;
}

SoundProgram readSoundProgram(std::span<const uint8_t> rom, const TrackMetadata* track) {
  // DataView.getUint16 throws on an out-of-range offset.
  const auto getUint16 = [&](size_t at) -> int32_t {
    if (at + 2 > rom.size()) throw std::runtime_error("ROM too small for the SPC upload");
    return rom[at] | rom[at + 1] << 8;
  };
  SoundProgram program{0, std::vector<uint8_t>(0x10000)};
  std::vector<uint8_t>& ram = program.ram;
  // $00:F804 streams [length, destination, bytes...] starting at $01:8000.
  size_t offset = 0x8000;
  int32_t entry;
  while (true) {
    const size_t length = getUint16(offset);
    const size_t dest = getUint16(offset + 2);
    offset += 4;
    if (!length) {
      entry = static_cast<int32_t>(dest);
      break;
    }
    if (dest < 0x100 || dest + length > ram.size() || offset + length > 0x14b00 || offset + length > rom.size()) {
      throw std::runtime_error("Invalid SPC upload block");
    }
    std::copy_n(rom.begin() + offset, length, ram.begin() + dest);
    offset += length;
  }
  if (entry != 0x800 || ram[entry] != 0x20) throw std::runtime_error("Unsupported SPC driver");

  // $00:F7DE patches one byte in the driver's RAM when the venue changes.
  if (track) {
    // $9FBD uses an extended index for variants, including White Land II.
    const int32_t venue = track->descriptor & 15, variant = (track->descriptor >> 4) - 12;
    const int32_t key = venue >= 3 && venue != 6 && variant ? venue + variant + 4 : venue;
    const size_t selector = static_cast<size_t>(0x19e68 + key);
    if (venue < 0 || venue > 8 || selector >= rom.size()) throw std::runtime_error("Invalid SPC course selection");
    const int32_t index = rom[selector];
    const size_t patch = 0x14b00 + index * 9;
    if (index > 9 || getUint16(patch) != 1 || getUint16(patch + 2) != 0x7fe || patch + 4 >= rom.size()) {
      throw std::runtime_error("Invalid SPC course selection");
    }
    ram[0x7fe] = rom[patch + 4];
  }
  program.entry = entry;
  return program;
}

SpcPlayer::SpcPlayer(double sampleRate) : step(SPC_RATE / sampleRate) {}

// The host copies the cartridge upload into RAM before the first instruction.
uint8_t* SpcPlayer::boot(int32_t pc) {
  chip.init();
  chip.smp_regs().pc = static_cast<uint16_t>(pc);
  chip.smp_regs().sp = 0xef;
  return chip.smp_ram();
}

void SpcPlayer::ports(const Ports& values) {
  for (int port = 0; port < 4; port++) chip.write_port(0, port, values[port]);
}

const short* SpcPlayer::render(int32_t frames) {
  if (frames <= 0 || frames > 1024 || chip.play(2 * frames, pcm.data())) return nullptr;
  return pcm.data();
}

void SpcPlayer::message(const AudioMessage& msg) {
  if (msg.type == AudioMessage::Type::unload) {
    loaded = false;
    paused = true;
    return;
  }
  if (msg.type == AudioMessage::Type::pause) {
    paused = msg.paused;
    return;
  }
  if (msg.type == AudioMessage::Type::load) {
    uint8_t* start = boot(msg.program->entry);
    // Leave power-on I/O registers and the IPL area alone.
    std::memcpy(start + 0x100, msg.program->ram.data() + 0x100, 0xffc0 - 0x100);
    // The driver clears DSP state and input ports during its startup.
    for (int i = 0; i < 5; i++) render(1024);
    position = BLOCK;
    left = right = 0;
    paused = false;
    loaded = true;
  }
  if (!loaded) return;
  ports(msg.ports);
}

void SpcPlayer::fill(std::span<float> l, std::span<float> r) {
  if (paused || !loaded) {
    std::fill(l.begin(), l.end(), 0.0f);
    std::fill(r.begin(), r.end(), 0.0f);
    return;
  }
  for (size_t i = 0; i < l.size(); i++) {
    if (position >= BLOCK) {
      position -= BLOCK;
      if (!render(BLOCK)) {
        paused = true;
        std::fill(l.begin() + i, l.end(), 0.0f);
        std::fill(r.begin() + i, r.end(), 0.0f);
        return;
      }
    }
    const int32_t frame = static_cast<int32_t>(std::floor(position));
    const int32_t idx = frame * 2;
    const double frac = position - frame;
    const double prevL = frame == 0 ? left : pcm[idx - 2];
    const double prevR = frame == 0 ? right : pcm[idx - 1];
    l[i] = static_cast<float>((prevL + (pcm[idx] - prevL) * frac) / 32768);
    r[i] = static_cast<float>((prevR + (pcm[idx + 1] - prevR) * frac) / 32768);
    position += step;
    if (position >= BLOCK) {
      left = pcm[BLOCK * 2 - 2];
      right = pcm[BLOCK * 2 - 1];
    }
  }
}

}  // namespace fnero
