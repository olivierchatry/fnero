// Port of tests/audio.test.ts, against the native SpcPlayer (no wasm, no audio device).
#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <numbers>
#include <set>
#include <unordered_map>
#include <utility>
#include <vector>

#include "audio/fzero_audio.h"
#include "audio/race_sound.h"
#include "audio/spc_player.h"
#include "engine/fzero_race.h"
#include "test_rom.h"

using namespace fnero;

namespace {

const FZeroRomData& audioRom() {
  static const FZeroRomData rom = parseFZeroRom(testRomBytes());
  return rom;
}

std::shared_ptr<const SoundProgram> program(const TrackMetadata& track) {
  return std::make_shared<const SoundProgram>(readSoundProgram(audioRom().rawRom, &track));
}

using Signature = std::pair<std::vector<float>, std::vector<float>>;

bool nonZero(float v) { return v != 0; }

}  // namespace

TEST_CASE("audio: plays one rank cue for a settled pass") {
  for (const int32_t hz : {50, 60}) {
    for (const GameMode mode : {GameMode::grand_prix, GameMode::practice}) {
      CAPTURE(hz);
      CAPTURE(static_cast<int>(mode));
      RaceSession s = createRaceSession(audioRom(), 0, 0, mode, Difficulty::standard, hz);
      s.raceStarted = true;
      RaceSound sound;
      std::vector<int> cues;
      for (int tick = 0; tick < hz * 8; tick++) {
        s.player->raceTime = static_cast<double>(tick) / hz;
        s.player->rank = tick < hz ? 15 : tick < hz * 4 ? 15 - tick % 2 : 14;
        if (sound.frame(s, {}, true)[0] & 0x20) cues.push_back(tick);
      }
      CHECK(cues.size() == (mode == GameMode::grand_prix ? 1u : 0u));
      if (!cues.empty()) CHECK(cues[0] > hz * 4);
    }
  }
}

TEST_CASE("audio: loads the PAL course selections and plays stereo sound from the cartridge") {
  const FZeroRomData& rom = audioRom();
  auto player = std::make_unique<SpcPlayer>(48000);
  const std::vector<uint8_t> bytes = rom.rawRom;
  const int selectors[] = {8, 9, 10, 17, 11, 8, 12, 13, 14, 15, 8, 17, 12, 13, 16};
  std::unordered_map<int, Signature> songs;
  for (const TrackMetadata& track : rom.trackList) {
    CAPTURE(track.name);
    const auto prog = program(track);
    const int selection = prog->ram[0x7fe];
    CHECK(selection == selectors[track.index]);
    player->message({AudioMessage::Type::load, prog, {6, 0, 0, 0}});
    std::vector<float> l(96000), r(l.size());
    player->fill(l, r);
    for (const auto* channel : {&l, &r}) {
      CHECK(std::any_of(channel->begin(), channel->end(), [](float v) { return std::abs(v) > 0.01; }));
    }
    const Signature signature{l, r};
    if (songs.count(selection)) CHECK((signature == songs.at(selection)));
    songs.insert_or_assign(selection, signature);
  }
  std::set<Signature> distinct;
  for (const auto& [selection, signature] : songs) distinct.insert(signature);
  CHECK(distinct.size() == 10);
  CHECK((rom.rawRom == bytes));
}

TEST_CASE("audio: responds to engine and impact commands and outputs silence on pause") {
  auto player = std::make_unique<SpcPlayer>(44100);
  const auto prog = program(audioRom().trackList[0]);
  std::vector<float> l(22050), r(l.size());
  const auto render = [&](Ports ports) {
    player->message({AudioMessage::Type::load, prog, ports});
    player->fill(l, r);
    return Signature{l, r};
  };
  const int32_t engine = 0x80 | enginePitch(0x700);
  const Signature silentEngine = render({6, 0, 0, 0});
  const Signature driving = render({6, engine, 0, 0});
  CHECK((driving != silentEngine));
  CHECK((render({6, engine, 3, 0}) != driving));
  player->message({AudioMessage::Type::pause, nullptr, {}, true});
  player->fill(l, r);
  CHECK_FALSE((std::any_of(l.begin(), l.end(), nonZero) || std::any_of(r.begin(), r.end(), nonZero)));
  player->message({AudioMessage::Type::pause, nullptr, {}, false});
  player->fill(l, r);
  CHECK((std::any_of(l.begin(), l.end(), nonZero) && std::any_of(r.begin(), r.end(), nonZero)));
}

// The device buffer makes the callback render many quanta in one burst, so two ticks'
// port writes can be queued together. The SPC must still act on each of them.
TEST_CASE("audio: queued port writes all reach the SPC") {
  const auto prog = program(audioRom().trackList[0]);
  const auto packet = [](Ports ports) {
    return FZeroAudioEngine::Packet{{AudioMessage::Type::ports, nullptr, ports}};
  };
  // Output of 0.25 s after queueing `first` then `second`, rendered in 1024-frame bursts.
  const auto run = [&](int32_t rate, size_t lead, Ports first, Ports second) {
    auto output = std::make_unique<FZeroAudioEngine::Output>(rate);
    output->push({{AudioMessage::Type::load, prog, {6, 0x9c, 0, 0}}});
    std::vector<float> settle((rate + lead) * 2), out(rate / 2);
    output->render(settle);
    output->push(packet(first));
    output->push(packet(second));
    for (size_t at = 0; at < out.size(); at += 2048) {
      output->render(std::span(out).subspan(at, std::min<size_t>(2048, out.size() - at)));
    }
    return out;
  };
  const Ports driving{6, 0x9c, 0, 0};
  const Ports rankChime{0x26, 0x9c, 0, 0};
  const Ports impact{6, 0x9c, 3, 0};
  for (const int32_t rate : {44100, 48000, 96000}) {
    // Shift the writes over 10 ms, against the SPC's blocks and the driver's polling.
    for (size_t lead = 0; lead < static_cast<size_t>(rate / 100); lead += rate / 2400) {
      CAPTURE(rate);
      CAPTURE(lead);
      const std::vector<float> without = run(rate, lead, driving, driving);
      CHECK((run(rate, lead, rankChime, driving) != without));
      CHECK((run(rate, lead, impact, driving) != without));
    }
  }
}

// C++ only (codex final review, finding 4): a port write to a chip that never booted a program
// used to spin the SPC forever, and a failed load left the previous program resumable.
TEST_CASE("audio: an unloaded player ignores port writes and stays silent until a load") {
  const auto prog = program(audioRom().trackList[0]);
  std::vector<float> l(4800), r(l.size());
  const auto silent = [&] { return !std::any_of(l.begin(), l.end(), nonZero) && !std::any_of(r.begin(), r.end(), nonZero); };
  // Failure before the first load: pause, then the menu selection (this call used to hang).
  auto player = std::make_unique<SpcPlayer>(48000);
  player->message({AudioMessage::Type::unload, nullptr, {}, true});
  player->message({AudioMessage::Type::pause, nullptr, {}, true});
  player->message({AudioMessage::Type::ports, nullptr, {4, 0x40, 0, 0}});
  player->message({AudioMessage::Type::pause, nullptr, {}, false});
  player->fill(l, r);
  CHECK(silent());
  // Failure after valid playback: the previous program can no longer be resumed.
  player->message({AudioMessage::Type::load, prog, {6, 0x9c, 0, 0}});
  player->fill(l, r);
  CHECK_FALSE(silent());
  player->message({AudioMessage::Type::unload, nullptr, {}, true});
  player->message({AudioMessage::Type::pause, nullptr, {}, false});
  player->message({AudioMessage::Type::ports, nullptr, {6, 0x9c, 3, 0}});
  player->fill(l, r);
  CHECK(silent());
  // Recovery.
  player->message({AudioMessage::Type::load, prog, {6, 0x9c, 0, 0}});
  player->fill(l, r);
  CHECK_FALSE(silent());
}

// C++ only (codex final review, finding 8): with the device stalled, the 128-slot ring fills up.
// A later load, pause or resume must still arrive, without another input change.
TEST_CASE("audio: a full ring never loses a track switch or a pause") {
  const FZeroRomData& rom = audioRom();
  const auto first = program(rom.trackList[0]), second = program(rom.trackList[1]);
  using Packet = FZeroAudioEngine::Packet;
  const auto ports = [](Ports p) { return Packet{{AudioMessage::Type::ports, nullptr, p}}; };
  const auto nonSilent = [](const std::vector<float>& v) { return std::any_of(v.begin(), v.end(), nonZero); };
  constexpr int32_t RATE = 48000;
  std::vector<float> settle(RATE / 2 * 2), out(RATE / 4 * 2);

  // Track switch: play the first track, stall with a full ring of its cues, switch.
  auto output = std::make_unique<FZeroAudioEngine::Output>(RATE);
  output->send({{AudioMessage::Type::load, first, {6, 0x9c, 0, 0}}});
  output->render(settle);
  for (int i = 0; i < 200; i++) output->send(ports({6, 0x80 | (i & 0x3f), 0, 0}));
  CHECK(output->backlog.size() == 200 - FZeroAudioEngine::Output::CAPACITY);
  output->send({{AudioMessage::Type::load, second, {6, 0x9c, 0, 0}}});
  CHECK(output->backlog.size() == 1);  // the stale cues are dropped, the load waits
  output->render(std::span(out).first(256));  // the device wakes: skips the stale ring
  output->flush();                           // next frame: the load goes out
  output->render(out);
  // The same as switching on an idle ring.
  auto reference = std::make_unique<FZeroAudioEngine::Output>(RATE);
  reference->send({{AudioMessage::Type::load, first, {6, 0x9c, 0, 0}}});
  reference->render(settle);
  std::vector<float> idle(256), expected(out.size());
  reference->render(idle);
  reference->send({{AudioMessage::Type::load, second, {6, 0x9c, 0, 0}}});
  reference->render(expected);
  CHECK(nonSilent(out));
  CHECK((out == expected));

  // Pause and resume behind a full ring of cues: both arrive, in order.
  output->send({{AudioMessage::Type::load, first, {6, 0x9c, 0, 0}}});
  output->render(settle);
  for (int i = 0; i < 300; i++) output->send(ports({6, 0x80 | (i & 0x3f), 0, 0}));
  output->send({{AudioMessage::Type::pause, nullptr, {}, true}});
  CHECK(output->backlog.size() <= FZeroAudioEngine::Output::MAX_BACKLOG);
  CHECK(output->backlog.back().message.type == AudioMessage::Type::pause);
  // Drain: every cue holds the ports for 16 ms, so give it the time, flushing once per "frame".
  std::vector<float> chunk(1600 * 2);
  for (int frame = 0; frame < 600; frame++) {
    output->flush();
    output->render(chunk);
  }
  CHECK(output->backlog.empty());
  output->render(out);
  CHECK_FALSE(nonSilent(out));
  output->send({{AudioMessage::Type::pause, nullptr, {}, false}});
  output->render(out);
  CHECK(nonSilent(out));
}

// The start signals come from the song, the lights from the simulation. The jingle of the arrival on the
// grid plays first, so the signals must begin with the first tick, not with the load.
TEST_CASE("audio: the start signals sound with the lights after the arrival jingle") {
  constexpr int32_t RATE = 48000;
  for (const int32_t hz : {50, 60}) {
    CAPTURE(hz);
    RaceSession s = createRaceSession(audioRom(), 0, 0, GameMode::grand_prix, Difficulty::standard, hz);
    auto output = std::make_unique<FZeroAudioEngine::Output>(RATE);
    output->send({{AudioMessage::Type::load, program(audioRom().trackList[0]), {2, 0, 0, 0}}});
    std::vector<float> jingle(static_cast<size_t>(RATE * 3.7) * 2), tick(static_cast<size_t>(RATE / hz) * 2);
    output->render(jingle);
    // Loudness of one signal note in a tick: 1174 Hz for the three red lights, 1395 Hz for the green one.
    const auto level = [&](double freq) {
      double re = 0, im = 0;
      for (size_t i = 0; i < tick.size() / 2; i++) {
        const double a = 2 * std::numbers::pi * freq * static_cast<double>(i) / RATE;
        re += tick[i * 2] * std::cos(a), im += tick[i * 2] * std::sin(a);
      }
      return std::hypot(re, im) / static_cast<double>(tick.size() / 2);
    };
    constexpr double SOUNDING = 0.014;  // the signals reach 0.02, the idling engines under 0.013
    RaceSound sound;
    std::vector<int> lights;
    std::vector<bool> red, green;
    for (int n = 0; n < hz * 4; n++) {
      const std::vector<RaceEvent> events = stepRaceSession(s, {});
      for (const RaceEvent& e : events)
        if (e.type == RaceEventType::countdown_tick || e.type == RaceEventType::countdown_go) lights.push_back(n);
      output->send({{AudioMessage::Type::ports, nullptr, sound.frame(s, events, false)}});
      output->render(tick);
      red.push_back(level(1174) > SOUNDING);
      green.push_back(level(1395) > SOUNDING);
    }
    REQUIRE(lights.size() == 4);
    for (size_t i = 0; i < 4; i++) {  // silent up to 60 ms before the light, sounding within 60 ms after it
      CAPTURE(i);
      const auto heard = (i < 3 ? red : green).begin() + lights[i];
      const int near = hz * 6 / 100, before = std::min(lights[i], hz * 4 / 10);
      CHECK(std::find(heard - before, heard - near, true) == heard - near);
      CHECK(std::find(heard - near, heard + near, true) != heard + near);
    }
  }
}

// The click used to end on the menu song: the race song started over after a pause.
TEST_CASE("audio: a cursor or pause click leaves the song playing") {
  const auto prog = program(audioRom().trackList[0]);
  constexpr int32_t RATE = 48000;
  // The click, then what follows it once `held` seconds have passed: released by hand or by the engine.
  const auto run = [&](Ports click, double held, bool byEngine) {
    auto output = std::make_unique<FZeroAudioEngine::Output>(RATE);
    std::vector<float> settle(RATE * 3 * 2), down(static_cast<size_t>(std::lround(RATE * held)) * 2), out(RATE * 2);
    output->send({{AudioMessage::Type::load, prog, {6, 0x9c, 0, 0}}});
    output->render(settle);
    output->send({{AudioMessage::Type::ports, nullptr, click}, byEngine});
    output->render(down);
    if (!byEngine) output->send({{AudioMessage::Type::ports, nullptr, {6, 0, 0, 0}}});
    output->render(out);
    CHECK(std::any_of(out.begin(), out.end(), nonZero));
    return out;
  };
  for (const auto& [click, held] : {std::pair{Ports{6, 0x40, 0, 0}, 0.04}, std::pair{Ports{0x36, 0, 0, 0}, 0.08}})
    CHECK((run(click, held, true) == run(click, held, false)));
}
