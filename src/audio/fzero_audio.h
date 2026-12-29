#pragma once
// Port of src/audio/fzeroAudio.ts. An SDL3 audio stream callback plays the role
// of the AudioWorklet; messages reach it through a lock-free SPSC ring.
#include <SDL3/SDL_audio.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

#include "audio/race_sound.h"
#include "audio/spc_player.h"
#include "engine/fzero_race.h"

namespace fnero {

// All methods belong to one thread (the main thread). Destroy before SDL_Quit().
class FZeroAudioEngine {
 public:
  FZeroAudioEngine() = default;
  ~FZeroAudioEngine();
  FZeroAudioEngine(const FZeroAudioEngine&) = delete;
  FZeroAudioEngine& operator=(const FZeroAudioEngine&) = delete;

  bool muted = false;  // change it with toggleMute()

  // Opens the audio device on first call. Failure is logged and leaves the engine silent.
  void unlock();
  bool toggleMute();  // returns the new `muted`
  // Hands queued messages to the audio thread when it has caught up. Call once per frame.
  void pump();
  // Songs (port 0): 1 start signals, 2 arrival on the grid, 4 menus, 5 results after giving up, 6 race.
  void load(std::span<const uint8_t> rom, const TrackMetadata* track = nullptr, Ports ports = {4, 0, 0, 0});
  void menuSelect();  // the cursor click; the song goes on
  // The cartridge's pause, also for each move of its cursor: a click, engine and effects off, the song goes on.
  void pause();
  void resume() { clickTicks = 4; }  // the same click over the race's sounds, which come back with update()
  void giveUp(double sec);           // each frame, `sec` after YES: click, fade out, then the results song
  void update(const RaceSession& session, const std::vector<RaceEvent>& events, bool gas);

  // Diagnostic: RMS of everything sent to the device so far (0 if none).
  double outputRms() const;

  // --- Audio-thread side. Public so that tests can drive it without a device. ---
  struct Packet {
    AudioMessage message{AudioMessage::Type::ports};
    bool menuRelease = false;  // start the menuSelect() release timer
    bool cancelRelease = false;
    uint32_t generation = 0;  // the load it belongs to; older ones are skipped (Output::send)
  };

  // Audio thread state, plus the ring that feeds it.
  struct Output {
    static constexpr uint32_t CAPACITY = 128;

    explicit Output(double sampleRate);
    bool push(const Packet& packet);  // main thread; false when the ring is full
    // Main thread, C++ only (codex final review, finding 8): delivery that never loses a load,
    // pause or unload while the device stalls. What does not fit in the ring waits in `backlog`
    // and goes out, in order, on the next send() or flush(). A load starts a new generation: the
    // backlog is dropped and the audio thread skips the older packets still in the ring, so the
    // new track starts without replaying the previous one's cues. When the backlog is full, the
    // oldest plain port write (a transient cue) is dropped; the newest one is always kept.
    void send(Packet packet);
    void flush();
    static constexpr size_t MAX_BACKLOG = 256;
    void render(std::span<float> interleaved);  // audio thread, stereo L/R

    std::array<Packet, CAPACITY> ring{};
    std::atomic<uint32_t> head{0};  // next to read, written by the audio thread
    std::atomic<uint32_t> tail{0};  // next to write, written by the main thread
    std::atomic<uint32_t> currentGeneration{0};  // written by the main thread before the load
    std::vector<Packet> backlog;  // main thread
    uint32_t generation = 0;      // main thread
    std::atomic<bool> muted{false};
    std::atomic<double> sumSquares{0};
    std::atomic<uint64_t> samples{0};

    SpcPlayer player;
    const int32_t releaseDelay;
    int32_t releaseFrames = -1;  // frames until the menu button release, -1 if none
    int32_t releaseSong = 4;     // the song that goes on after it
    const int32_t holdDelay;
    int32_t holdFrames = 0;  // frames before the SPC may be given another port state
    const float smoothing;
    float gain = 1;
  };

 private:
  static void SDLCALL callback(void* userdata, SDL_AudioStream* stream, int additional, int total);
  void post(const Packet& packet);
  void click(int32_t port0, int32_t port1);
  void write(const Ports& ports);

  std::unique_ptr<Output> output;
  SDL_AudioStream* stream = nullptr;
  bool unavailable = false;
  std::vector<Packet> pending;
  RaceSound race;
  Ports previous{0, 0, 0, 0};
  int32_t clickTicks = 0;  // ticks left of the resume click
};

}  // namespace fnero
