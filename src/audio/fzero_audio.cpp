#include "audio/fzero_audio.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>

namespace fnero {

namespace {
constexpr int32_t QUANTUM = 128;  // Web Audio render quantum: messages apply between blocks
// The worklet gets messages in real time, so each port state lasts a sim tick (16.7 ms
// or more). Here a whole device buffer is rendered in one burst, so queued writes are
// spaced out instead. The driver misses some values held for only three 128-sample SPC
// blocks (12 ms); four (16 ms) is reliable and still under a tick.
constexpr double PORT_HOLD_SECONDS = 0.016;
}

FZeroAudioEngine::Output::Output(double sampleRate)
    : player(sampleRate),
      // menuSelect's 40 ms window.setTimeout, counted in device frames.
      releaseDelay(static_cast<int32_t>(sampleRate * 0.04)),
      // The extra frame covers rounding in SpcPlayer's resampling position.
      holdDelay(static_cast<int32_t>(std::ceil(sampleRate * PORT_HOLD_SECONDS)) + 1),
      // GainNode.setTargetAtTime with a 15 ms time constant.
      smoothing(static_cast<float>(1 - std::exp(-1 / (sampleRate * 0.015)))) {}

bool FZeroAudioEngine::Output::push(const Packet& packet) {
  const uint32_t at = tail.load(std::memory_order_relaxed);
  if (at - head.load(std::memory_order_acquire) == CAPACITY) return false;
  ring[at % CAPACITY] = packet;  // drops the slot's old program here, on the main thread
  tail.store(at + 1, std::memory_order_release);
  return true;
}

void FZeroAudioEngine::Output::send(Packet packet) {
  if (packet.message.type == AudioMessage::Type::load || packet.message.type == AudioMessage::Type::unload) {
    backlog.clear();  // the previous program's cues and pauses are obsolete
    currentGeneration.store(++generation, std::memory_order_release);
  }
  packet.generation = generation;
  flush();
  if (backlog.empty() && push(packet)) return;
  backlog.push_back(std::move(packet));
  if (backlog.size() > MAX_BACKLOG) {
    const auto transient = std::find_if(backlog.begin(), backlog.end() - 1, [](const Packet& p) {
      return p.message.type == AudioMessage::Type::ports && !p.menuRelease && !p.cancelRelease;
    });
    if (transient != backlog.end() - 1) backlog.erase(transient);
  }
}

void FZeroAudioEngine::Output::flush() {
  size_t sent = 0;
  while (sent < backlog.size() && push(backlog[sent])) sent++;
  backlog.erase(backlog.begin(), backlog.begin() + static_cast<std::ptrdiff_t>(sent));
}

void FZeroAudioEngine::Output::render(std::span<float> interleaved) {
  std::array<float, QUANTUM> l, r;
  double energy = 0;
  uint64_t count = 0;
  int frames = static_cast<int>(interleaved.size() / 2);
  float* out = interleaved.data();
  while (frames > 0) {
    for (uint32_t at = head.load(std::memory_order_relaxed); at != tail.load(std::memory_order_acquire); at++) {
      const Packet& packet = ring[at % CAPACITY];
      if (packet.generation != currentGeneration.load(std::memory_order_acquire)) {
        head.store(at + 1, std::memory_order_release);  // superseded by a later load
        continue;
      }
      if (packet.message.type == AudioMessage::Type::load ||
          packet.message.type == AudioMessage::Type::ports) {  // load and ports write the ports
        if (holdFrames > 0) break;  // stays queued, with everything behind it
        holdFrames = holdDelay;
      }
      player.message(packet.message);
      if (packet.cancelRelease) releaseFrames = -1;
      if (packet.menuRelease) {  // the cartridge holds its pause click for 4 PAL frames, 80 ms
        const int32_t port0 = packet.message.ports[0];
        releaseFrames = port0 & 0x30 ? releaseDelay * 2 : releaseDelay;
        releaseSong = port0 & 0x0f;
      }
      head.store(at + 1, std::memory_order_release);
    }
    if (releaseFrames == 0 && holdFrames == 0) {
      player.message({AudioMessage::Type::ports, nullptr, {releaseSong, 0, 0, 0}});
      releaseFrames = -1;
      holdFrames = holdDelay;
    }
    int n = std::min(frames, QUANTUM);
    if (releaseFrames > 0) {
      n = std::min(n, releaseFrames);
      releaseFrames -= n;
    }
    if (holdFrames > 0) {
      n = std::min(n, holdFrames);
      holdFrames -= n;
    }
    player.fill(std::span(l).first(n), std::span(r).first(n));
    const float target = muted.load(std::memory_order_relaxed) ? 0.0f : 1.0f;
    for (int i = 0; i < n; i++) {
      gain += (target - gain) * smoothing;
      out[i * 2] = l[i] * gain;
      out[i * 2 + 1] = r[i] * gain;
      energy += static_cast<double>(out[i * 2]) * out[i * 2] + static_cast<double>(out[i * 2 + 1]) * out[i * 2 + 1];
    }
    count += static_cast<uint64_t>(n) * 2;
    out += n * 2;
    frames -= n;
  }
  sumSquares.store(sumSquares.load(std::memory_order_relaxed) + energy, std::memory_order_relaxed);
  samples.store(samples.load(std::memory_order_relaxed) + count, std::memory_order_relaxed);
}

void SDLCALL FZeroAudioEngine::callback(void* userdata, SDL_AudioStream* stream, int additional, int) {
  constexpr int FRAME = 2 * sizeof(float);
  std::array<float, QUANTUM * 2> chunk;
  for (int frames = (additional + FRAME - 1) / FRAME; frames > 0; frames -= QUANTUM) {
    const int n = std::min(frames, QUANTUM);
    static_cast<Output*>(userdata)->render(std::span(chunk).first(n * 2));
    SDL_PutAudioStreamData(stream, chunk.data(), n * FRAME);
  }
}

FZeroAudioEngine::~FZeroAudioEngine() {
  if (stream) {
    SDL_DestroyAudioStream(stream);  // closes the device; no callback runs after this
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
  }
}

void FZeroAudioEngine::unlock() {
  if (stream) {
    if (SDL_AudioStreamDevicePaused(stream)) SDL_ResumeAudioStreamDevice(stream);
    return;
  }
  if (unavailable) return;
  if (SDL_InitSubSystem(SDL_INIT_AUDIO)) {
    // Run at the device's rate so that SpcPlayer does the only resampling, as in the TS.
    SDL_AudioSpec spec{};
    if (!SDL_GetAudioDeviceFormat(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr) || spec.freq <= 0) spec.freq = 48000;
    spec.format = SDL_AUDIO_F32;
    spec.channels = 2;
    output = std::make_unique<Output>(spec.freq);
    output->muted = muted;
    output->gain = muted ? 0.0f : 1.0f;
    stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, &FZeroAudioEngine::callback, output.get());
    if (!stream) SDL_QuitSubSystem(SDL_INIT_AUDIO);
  }
  if (!stream) {
    SDL_Log("Cartridge audio unavailable: %s", SDL_GetError());
    unavailable = true;
    output.reset();
    pending.clear();
    return;
  }
  for (const Packet& packet : pending) output->send(packet);
  pending.clear();
  SDL_ResumeAudioStreamDevice(stream);
}

void FZeroAudioEngine::post(const Packet& packet) {
  if (stream) {
    output->send(packet);
  } else if (!unavailable) {
    pending.push_back(packet);
    if (pending.size() > 120) {  // before the device opens: drop the oldest transient cue only
      const auto transient = std::find_if(pending.begin(), pending.end() - 1, [](const Packet& p) {
        return p.message.type == AudioMessage::Type::ports && !p.menuRelease && !p.cancelRelease;
      });
      pending.erase(transient != pending.end() - 1 ? transient : pending.begin());
    }
  }
}

void FZeroAudioEngine::pump() {
  if (stream) output->flush();
}

bool FZeroAudioEngine::toggleMute() {
  muted = !muted;
  if (output) output->muted = muted;
  return muted;
}

void FZeroAudioEngine::load(std::span<const uint8_t> rom, const TrackMetadata* track, Ports ports) {
  pending.clear();
  race = RaceSound();
  previous = ports;
  clickTicks = 0;
  try {
    auto program = std::make_shared<const SoundProgram>(readSoundProgram(rom, track));
    post({{AudioMessage::Type::load, std::move(program), previous}, false, true});
  } catch (const std::exception& error) {
    // C++ only: unload, not just pause, so neither the previous program nor an unbooted chip
    // can be resumed or written to (codex final review, finding 4).
    post({{AudioMessage::Type::unload, nullptr, {}, true}, false, true});
    SDL_Log("Unsupported cartridge audio: %s", error.what());
  }
}

void FZeroAudioEngine::click(int32_t port0, int32_t port1) {
  const int32_t song = previous[0] & 0x0f;  // another number here would start that song over
  post({{AudioMessage::Type::ports, nullptr, {song | port0, port1, 0, 0}}, true});
  previous = {song, 0, 0, 0};  // what the release leaves; the race sends its engine again after a pause
}

void FZeroAudioEngine::menuSelect() {
  unlock();
  click(0, 0x40);
}

void FZeroAudioEngine::pause() { click(0x30, 0); }

void FZeroAudioEngine::giveUp(double sec) {  // the cartridge's 4, 25 and 4 PAL frames
  const int32_t song = previous[0] & 0x0f;
  write({sec < 0.08 ? song | 0xb0 : sec < 0.58 ? song | 0x80 : sec < 0.66 ? 0x80 : 5, 0, 0, 0});
}

void FZeroAudioEngine::write(const Ports& ports) {
  if (ports == previous) return;
  post({{AudioMessage::Type::ports, nullptr, ports}, false, true});  // no late click release over it
  previous = ports;
}

void FZeroAudioEngine::update(const RaceSession& session, const std::vector<RaceEvent>& events, bool gas) {
  pump();
  if (session.paused) return;
  Ports ports = race.frame(session, events, gas);
  if (clickTicks > 0) ports[0] |= 0x30, clickTicks--;
  write(ports);
}

double FZeroAudioEngine::outputRms() const {
  if (!output) return 0;
  const uint64_t n = output->samples.load(std::memory_order_relaxed);
  return n ? std::sqrt(output->sumSquares.load(std::memory_order_relaxed) / static_cast<double>(n)) : 0;
}

}  // namespace fnero
