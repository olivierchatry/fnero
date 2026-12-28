// Port of src/main.ts (+ index.html): ROM boot, setup menu, Grand Prix championship flow, HUD,
// pause / results overlays and the fixed-timestep simulation loop with interpolated rendering.
//
// Command line (positional ROM path, then flags):
//   fnero [rom.sfc]                     ROM: argument, else env FNERO_ROM, else rom/F-Zero (Europe).sfc
//                                       in the current directory, else next to the executable, else the
//                                       build-time default (FNERO_DEFAULT_ROM), else the drop-file overlay.
//   --autoplay <track>                  skip the menu: Grand Prix race on track 0..14 driven by the
//                                       test autopilot (tests/simulation_test.cpp)
//   --machine <0..3> --camera <chase|classic|cockpit> --difficulty <name> --practice
//   --menu-tab practice                 open the menu on the Practice tab
//   --pause                             pause the race just before the screenshot
//   --frames N --screenshot out.png     run N frames at a fixed 1/60 s per frame, then write the final
//                                       frame (scene + UI) and check the HDR target for NaN/Inf
//   --no-vsync                          present immediately (timing runs)
//   --flow-test                         scripted menu/race/pause/menu clicks (smoke test, with --frames)
// Hidden demos (earlier tasks): --gfx-demo, --audio-demo [sec], --machines-demo, --venue-demo.
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <imgui.h>
#include <imgui_impl_sdl3.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <memory>
#include <mutex>
#include <numbers>
#include <optional>
#include <string>
#include <vector>

#include "audio/audio_demo.h"
#include "audio/fzero_audio.h"
#include "engine/fzero_physics.h"
#include "engine/fzero_race.h"
#include "game/championship.h"
#include "game/input_manager.h"
#include "game/rom_source.h"
#include "gfx/capture.h"
#include "gfx/demo.h"
#include "gfx/device.h"
#include "render/machines_demo.h"
#include "render/venue_demo.h"
#include "render/voxel_machines.h"
#include "render/voxel_scene.h"
#include "rom/fzero_rom_parser.h"
#include "rom/js_math.h"
#include "ui/hud.h"
#include "ui/machine_preview.h"
#include "ui/menu.h"
#include "ui/minimap.h"
#include "ui/theme.h"

namespace fnero {
namespace {

using ui::UiAction;

struct Options {
  std::string romPath;  // positional argument
  int frames = -1;
  std::string screenshot;
  int autoplay = -1;
  int machine = 0;
  std::optional<CameraMode> camera;
  std::optional<Difficulty> difficulty;
  bool practice = false;
  bool practiceTab = false;
  bool pause = false;
  bool noVsync = false;
  bool flowTest = false;
};

std::string upper(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::toupper(c)); });
  return s;
}

std::string fileName(const std::string& path) {
  const size_t slash = path.find_last_of("/\\");
  return slash == std::string::npos ? path : path.substr(slash + 1);
}

// The deterministic autopilot of tests/simulation_test.cpp ("matches the TS engine ..."): steer at the
// checkpoint two ahead, brake into hairpins, bank on sharp turns, S-Jet every 600 ticks.
PlayerInput autopilot(const RaceSession& s) {
  const RacerState& p = *s.player;
  const auto& cps = s.track->checkpoints;
  const int n = int(cps.size());
  const NearestCheckpoint info = findNearestCheckpoint(cps, p.x, p.y, p.checkpointIndex);
  const Checkpoint& target = cps[size_t((info.index + 2) % n)];
  const double diff = signedAngleDiff16(vectorToFZeroAngle(target.x - p.x, target.y - p.y), p.heading);
  PlayerInput input;
  input.gas = std::abs(diff) < 0x2000;
  input.brake = std::abs(diff) > 0x2800 && p.speed > 0x500;
  input.left = diff < -0x280;
  input.right = diff > 0x280;
  input.bankLeft = diff < -0x1200;
  input.bankRight = diff > 0x1200;
  input.boost = s.frameCount % 600 == 300;
  input.airGlide = true;
  return input;
}

class App {
 public:
  App(gfx::Device& dev, Options opt)
      : dev_(dev),
        romDialog_(std::make_shared<RomDialogInbox>()),
        opt_(std::move(opt)),
        scene_(dev, 1, 1),
        minimap_(164, 110),
        turntable_(dev),
        bestLaps_(opt_.frames > 0 ? std::string() : bestLapPath()),  // scripted runs: memory only
        frame_(dev, {1, 1, dev.swapchainFormat, false}) {}
  ~App() { romDialog_->close(); }
  int run();

 private:
  static std::string bestLapPath() {
    char* pref = SDL_GetPrefPath("fnero", "fnero");
    if (!pref) return {};
    std::string path = std::string(pref) + "best_laps.txt";
    SDL_free(pref);
    return path;
  }
  bool capture() const { return opt_.frames > 0; }

  // main.ts
  void boot();
  void loadRomFile(const std::string& path, const std::string& label);
  void initializeRom(std::vector<uint8_t> bytes, const std::string& sourceLabel);
  void loadPreview();
  void showPreview(std::unique_ptr<RaceSession> preview);
  void refreshMenuUI();
  void openMenu();
  void startRace(int32_t trackIdx, bool resetGp = false);
  void togglePause();
  void showRaceResult();
  void updateHud(double dtSec);
  void showBanner(const std::string& text, double durationSec);
  void frameLoop(double nowMs);
  void handleAction(const UiAction& a);
  void handleKey(const SDL_KeyboardEvent& key);
  void browseRom();

  void resize();
  void drawUi(double nowSec);
  bool present();  // returns false on screenshot failure

  gfx::Device& dev_;
  // File dialog results arrive on another thread, possibly after the App is gone: the dialog
  // only holds a weak reference to this inbox (codex final review, finding 7).
  std::shared_ptr<RomDialogInbox> romDialog_;
  Options opt_;
  FZeroVoxelScene scene_;
  FZeroAudioEngine audio_;
  InputManager input_;
  ui::TrackMinimap minimap_;
  ui::MachineTurntablePreview turntable_;
  BestLapStore bestLaps_;
  gfx::RenderTarget frame_;  // window-sized: scene output + UI, blitted to the swapchain

  // App State
  std::unique_ptr<FZeroRomData> rom_;
  GameMode selectedMode_ = GameMode::grand_prix;
  int32_t selectedLeague_ = 0;
  int32_t selectedTrackIndex_ = 0;
  int32_t selectedMachine_ = 0;
  Difficulty selectedDifficulty_ = Difficulty::standard;
  int32_t tickRateHz_ = 60;
  GrandPrixState gp_;

  std::unique_ptr<RaceSession> activeSession_;
  bool inMenu_ = true;
  bool resultShown_ = false;
  std::string bannerText_;
  double bannerTimeout_ = 0;
  double lastTime_ = -1;
  double accumulator_ = 0;
  bool sceneRendered_ = false;

  // DOM state
  bool romOverlay_ = false;
  std::string romStatus_ = "Loading F-Zero (Europe).sfc...";
  ui::MenuView menu_;
  std::vector<ui::MapRect> thumbnail_;
  ui::HudView hud_;
  bool hudVisible_ = false;
  bool pauseVisible_ = false;
  std::string pauseSubtitle_;
  RaceResultView result_;
  std::vector<UiAction> actions_;

  int frameIndex_ = 0;
  bool running_ = true;
  int result_code_ = 0;
  bool screenshotWritten_ = false, hdrChecked_ = false;
  // Timing (logged at exit)
  double frameMsSum_ = 0, tickMsSum_ = 0;
  int64_t timedFrames_ = 0, ticks_ = 0;
};

void App::showBanner(const std::string& text, double durationSec) {
  bannerText_ = text;
  bannerTimeout_ = durationSec;
  hud_.banner = text;
  hud_.bannerVisible = true;
}

void App::loadRomFile(const std::string& path, const std::string& label) {
  // The size is checked before reading (a dropped multi-GB file is refused at once), and every
  // failure, reading included, keeps the previous ROM and scene (codex final review, 5 and 12).
  try {
    initializeRom(readRomFile(path), label);
  } catch (const std::exception& err) {
    romStatus_ = std::string("Error: ") + err.what();
    romOverlay_ = true;
  }
}

void App::initializeRom(std::vector<uint8_t> bytes, const std::string& sourceLabel) {
  // C++ only (codex final review, finding 5): stage the candidate. Everything that can reject a
  // malformed ROM runs before anything is switched over: decoding all 15 courses (they stay
  // cached, so a later race start or menu click cannot throw), building every hull, and the
  // preview session. A throw here leaves the previous ROM, session and scene untouched.
  auto parsed = std::make_unique<FZeroRomData>(parseFZeroRom(bytes));
  for (int32_t t = 0; t < 15; t++) parsed->decodeTrack(t);
  prewarmVoxelHovercrafts(*parsed);  // Task 12: every fine hull's meshes now, not on a menu or race frame
  const int32_t candidateHz = parsed->isPal ? 50 : 60;
  auto preview = std::make_unique<RaceSession>(createRaceSession(*parsed, selectedTrackIndex_, selectedMachine_,
                                                                 GameMode::practice, Difficulty::standard, candidateHz, false));

  // Commit. The previous ROM stays alive until the session, scene and turntable have moved off it.
  std::unique_ptr<FZeroRomData> previous = std::move(rom_);
  std::unique_ptr<RaceSession> previousSession = std::move(activeSession_);
  rom_ = std::move(parsed);
  const FZeroRomData& rom = *rom_;
  turntable_.forgetMachine();  // never compare a freed ROM's address with the new one
  tickRateHz_ = candidateHz;
  romOverlay_ = false;
  char crc[8];
  std::snprintf(crc, sizeof crc, "%04X", unsigned(rom.checksum) & 0xffffu);
  menu_.romBadge = rom.title + " (" + sourceLabel + ") \u2022 CRC 0x" + crc + " \u2022 15 TRACKS EXTRACTED";

  refreshMenuUI();
  openMenu();

  // Load Mute City I as a live 3D voxel background behind the setup menu!
  showPreview(std::move(preview));
  (void)previous;
  (void)previousSession;
}

// The practice preview session shown behind the menu (populateTrackGrid / league click handlers).
void App::loadPreview() {
  showPreview(std::make_unique<RaceSession>(createRaceSession(*rom_, selectedTrackIndex_, selectedMachine_,
                                                              GameMode::practice, Difficulty::standard, tickRateHz_, false)));
}

void App::showPreview(std::unique_ptr<RaceSession> preview) {
  // The scene holds references into the session: the old one stays alive until the scene moved on.
  scene_.loadRaceSession(*preview);
  activeSession_ = std::move(preview);
  sceneRendered_ = true;
}

void App::refreshMenuUI() {
  if (!rom_) return;
  const FZeroRomData& rom = *rom_;
  menu_.rom = rom_.get();
  menu_.mode = selectedMode_;
  menu_.league = selectedLeague_;
  menu_.track = selectedTrackIndex_;
  menu_.difficulty = selectedDifficulty_;
  menu_.machine = selectedMachine_;

  // Practice track grid & ROM thumbnail
  const TrackMetadata& trMeta = rom.trackList[size_t(selectedTrackIndex_)];
  thumbnail_ = ui::trackThumbnail(rom.decodeTrack(selectedTrackIndex_), 160, 92);
  menu_.thumbnail = &thumbnail_;
  menu_.thumbMeta = std::string(leagueName(trMeta.league)) + " LEAGUE \u2022 " + upper(trMeta.venueName) +
                    (trMeta.hasWind ? " \u2022 GALE WIND" : "");
  menu_.thumbBest = "BEST LAP: " + formatTime(bestLaps_.load(selectedTrackIndex_));

  turntable_.setMachine(rom, selectedMachine_);
  menu_.showroom = turntable_.texture();

  menu_.hzLabel = tickRateHz_ == 60 ? "60Hz NTSC" : "50Hz PAL";
  menu_.muteLabel = audio_.muted ? "AUDIO OFF" : "AUDIO ON";
}

void App::openMenu() {
  inMenu_ = true;
  resultShown_ = false;
  if (rom_) audio_.load(rom_->rawRom);
  hudVisible_ = false;
  pauseVisible_ = false;
  turntable_.start();
  refreshMenuUI();
}

void App::startRace(int32_t trackIdx, bool resetGp) {
  if (!rom_) return;
  audio_.unlock();
  turntable_.stop();
  if (resetGp) gp_.reset();

  inMenu_ = false;
  resultShown_ = false;
  pauseVisible_ = false;
  hudVisible_ = true;

  auto session = std::make_unique<RaceSession>(createRaceSession(*rom_, trackIdx, selectedMachine_, selectedMode_,
                                                                 selectedDifficulty_, tickRateHz_, true));
  scene_.loadRaceSession(*session);
  activeSession_ = std::move(session);
  sceneRendered_ = true;
  minimap_.setTrack(*activeSession_->track);
  hud_.trackLabel = activeSession_->track->meta.name;
  hud_.hzPill = std::to_string(tickRateHz_) + "Hz";
  hud_.livesVisible = selectedMode_ == GameMode::grand_prix;
  hud_.lives = "SPARE \u00d7" + std::to_string(gp_.spareMachines);

  lastTime_ = -1;  // performance.now() at the next frame
  accumulator_ = 0;
  showBanner("3", 1.1);
  audio_.load(rom_->rawRom, &activeSession_->track->meta);
}

void App::togglePause() {
  if (!activeSession_ || inMenu_ || resultShown_) return;
  RaceSession& s = *activeSession_;
  s.paused = !s.paused;
  audio_.pause(s.paused);
  pauseSubtitle_ = s.track->meta.name + " \u2014 LAP " + std::to_string(std::min(5, s.player->lap)) + "/5";
  pauseVisible_ = s.paused;
}

void App::showRaceResult() {
  if (resultShown_ || !rom_) return;
  resultShown_ = true;
  const RaceSession& s = *activeSession_;
  const RacerState& p = *s.player;
  bestLaps_.saveIfFaster(s.track->meta.index, p.bestLapTime);
  result_ = buildRaceResult(p, s.mode, s.track->meta, rom_->trackList, rom_->machines[size_t(p.machineIndex)].name,
                            selectedLeague_, gp_);
}

void App::updateHud(double dtSec) {
  const RaceSession& session = *activeSession_;
  const RacerState& p = *session.player;
  const bool gp = session.mode == GameMode::grand_prix;
  const int32_t total = gp ? GRAND_PRIX_FIELD_SIZE : int32_t(session.racers.size());

  hud_.rank = p.rank;
  hud_.rankSuffix = ordinalSuffix(p.rank);
  hud_.rankTotal = "/ " + std::to_string(total);

  if (gp) {
    const int32_t cutoff = LAP_RANK_CUTOFFS[size_t(std::min(4, std::max(0, p.lap - 1)))];
    hud_.safeVisible = true;
    hud_.safeText = "SAFE \u2264" + std::to_string(cutoff);
    hud_.safeDanger = p.rank > cutoff;
  } else {
    hud_.safeVisible = false;
  }

  hud_.lap = std::to_string(std::min(5, p.lap)) + " / 5";

  // S-Jet boost pips
  for (int i = 0; i < 3; i++) {
    hud_.pipActive[size_t(i)] = p.boostTimer > 0 && i == p.boostCharges;
    hud_.pipCharged[size_t(i)] = i < p.boostCharges;
  }

  // Energy bar
  hud_.energyPct = std::max(0.0, std::min(100.0, (double(p.energy) / MAX_ENERGY) * 100));
  hud_.powerWarn = p.energy > 0 && p.energy < LOW_ENERGY_THRESHOLD;

  // Surface indicator
  const bool wind = session.track->meta.hasWind;
  auto surfaceLabel = [&]() -> std::string {
    switch (p.surface) {
      case SurfaceType::road: return wind ? "GALE CROSSWIND" : "NORMAL TRACK";
      case SurfaceType::pit: return "\u26a1 PIT ZONE \u2014 RECHARGING \u26a1";
      case SurfaceType::dash: return "\U0001f525 DASH PLATE \u2014 HYPERSPEED \U0001f525";
      case SurfaceType::jump: return "\u25b2 JUMP PLATE \u2014 HOLD \u2193 TO GLIDE \u25b2";
      case SurfaceType::slip: return "\u2744 SLIP ZONE \u2014 LOW GRIP \u2744";
      case SurfaceType::rough: return "\u26a0 ROUGH TERRAIN \u2014 SLOWDOWN \u26a0";
      case SurfaceType::magnet_left:
      case SurfaceType::magnet_right:
        return wind ? "\U0001f4a8 DEATH WIND \u2014 CROSSWIND \U0001f4a8" : "\u26a1 MAGNET FIELD \u26a1";
      case SurfaceType::rail_inner: return "\u26a0 ENERGY GUARDRAIL \u26a0";
      default: return "TRACK";
    }
  };
  hud_.surface = p.airborne ? (p.airPitchMode == 1    ? "\u25b2 AIRBORNE \u2014 GLIDING \u25b2"
                               : p.airPitchMode == -1 ? "\u25bc AIRBORNE \u2014 DIVING \u25bc"
                                                      : "\u25b2 AIRBORNE \u2014 HOLD \u2193 TO GLIDE \u25b2")
                            : surfaceLabel();

  // Speedometer & Timers
  const int32_t kmh = speedToKmh(p.speed);
  std::string speed = std::to_string(kmh);
  if (speed.size() < 3) speed.insert(0, 3 - speed.size(), '0');
  hud_.speed = speed;
  hud_.speedBoosting = p.boostTimer > 0 || p.dashBoostActive || kmh >= 500;
  hud_.time = formatTime(p.raceTime);
  hud_.best = formatTime(p.bestLapTime ? p.bestLapTime : bestLaps_.load(session.track->meta.index));

  hud_.reverse = p.reverseWarning && !p.exploded;
  hud_.camPill = std::string("CAM: ") + cameraModeLabel(scene_.cameraMode) + " [C]";
  hud_.mutePill = audio_.muted ? "MUTED [M]" : "AUDIO ON [M]";

  // Countdown & announcement banner decay
  if (bannerTimeout_ > 0) {
    bannerTimeout_ -= dtSec;
    if (bannerTimeout_ <= 0) {
      hud_.bannerVisible = false;
      bannerText_.clear();
    }
  } else if (!bannerText_.empty()) {
    hud_.bannerVisible = false;
  }
}

void App::frameLoop(double now) {
  const double rawDt = lastTime_ < 0 ? 0 : std::max(0.0, std::min(0.05, (now - lastTime_) / 1000));
  lastTime_ = now;

  if (!activeSession_) return;
  RaceSession& session = *activeSession_;

  if (inMenu_) {
    // Live animated 3D voxel showcase behind the setup menu!
    RacerState& p = *session.player;
    const auto& cps = session.track->checkpoints;
    if (cps.empty()) return;  // the parser rejects such a course; never take a remainder by 0
    const double n = double(cps.size());
    const size_t idx = size_t(std::floor(std::fmod(now * 0.0012, n)));
    const size_t nextIdx = (idx + 1) % cps.size();
    const double frac = std::fmod(now * 0.0012, 1.0);
    p.x = cps[idx].x + (cps[nextIdx].x - cps[idx].x) * frac;
    p.y = cps[idx].y + (cps[nextIdx].y - cps[idx].y) * frac;
    const double dx = cps[nextIdx].x - cps[idx].x;
    const double dy = cps[nextIdx].y - cps[idx].y;
    const double rad = std::atan2(dx, -dy);
    const double norm = std::fmod(std::fmod(rad / (std::numbers::pi * 2), 1.0) + 1, 1.0);
    p.heading = std::fmod(jsRound(norm * 0xc000), double(0xc000));
    p.speed = 0x0550;
    scene_.syncSession(session, {}, rawDt);
    sceneRendered_ = true;
    return;
  }

  const double fixedStep = 1.0 / session.tickRateHz;
  if (session.paused) {
    // C++ only (codex final review, finding 13): a resize recreates the scene targets and a camera
    // change moves the view; draw the frozen pose again, without advancing simulation time.
    if (!sceneRendered_) {
      scene_.syncSession(session, {}, 0, accumulator_ / fixedStep);
      sceneRendered_ = true;
    }
    return;
  }
  accumulator_ += rawDt;
  std::vector<RaceEvent> allEvents;

  int steps = 0;
  while (accumulator_ >= fixedStep && steps < 4) {
    const PlayerInput polled = input_.poll();
    const PlayerInput inp = opt_.autoplay >= 0 ? autopilot(session) : polled;
    scene_.beforeTick();
    const auto t0 = std::chrono::steady_clock::now();
    const std::vector<RaceEvent> evs = stepRaceSession(session, inp);
    tickMsSum_ += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    ticks_++;
    audio_.update(session, evs, inp.gas);
    allEvents.insert(allEvents.end(), evs.begin(), evs.end());
    accumulator_ -= fixedStep;
    steps++;
  }

  // Handle HUD announcements for key race events
  for (const RaceEvent& ev : allEvents) {
    const bool mine = ev.racerId == session.player->id;
    if (ev.type == RaceEventType::countdown_tick) showBanner(std::to_string(session.countdownPhase), 0.9);
    else if (ev.type == RaceEventType::countdown_go) showBanner("GO!!", 0.9);
    else if (ev.type == RaceEventType::final_lap && mine) showBanner("FINAL LAP!", 1.8);
    else if (ev.type == RaceEventType::boost_start && mine) showBanner("S-JET!", 0.7);
    else if (ev.type == RaceEventType::race_finish && mine) showBanner("FINISH!!", 1.6);
  }

  scene_.syncSession(session, allEvents, rawDt, accumulator_ / fixedStep);
  sceneRendered_ = true;
  updateHud(rawDt);

  // Trigger results modal shortly after finish, rank-out, or explosion
  const RacerState& pl = *session.player;
  if (!resultShown_) {
    if (pl.exploded && pl.explodeTimer >= session.tickRateHz * 1.4) {
      showRaceResult();
    } else if (pl.rankedOut || (pl.finished && session.frameCount > 10)) {
      // Give a brief victory glide before showing results
      if (!pl.exploded && pl.lapTimes.size() >= 5) {
        if (bannerTimeout_ <= 0.25) showRaceResult();
      } else if (pl.rankedOut) {
        showRaceResult();
      }
    }
  }
}

void App::handleAction(const UiAction& a) {
  // menuOverlay capture listener: every <button> but START RACE and the mute chip plays the cursor sound.
  switch (a.kind) {
    case UiAction::toggleHz: case UiAction::tabGp: case UiAction::tabPractice: case UiAction::league:
    case UiAction::track: case UiAction::difficulty: case UiAction::machine:
      audio_.menuSelect();
      break;
    default: break;
  }
  switch (a.kind) {
    case UiAction::browseRom: browseRom(); break;
    case UiAction::toggleHz:
      tickRateHz_ = tickRateHz_ == 60 ? 50 : 60;
      refreshMenuUI();
      break;
    case UiAction::toggleMute:
      audio_.unlock();
      audio_.toggleMute();
      refreshMenuUI();
      break;
    case UiAction::tabGp:
      selectedMode_ = GameMode::grand_prix;
      selectedTrackIndex_ = selectedLeague_ * 5;
      refreshMenuUI();
      break;
    case UiAction::tabPractice:
      selectedMode_ = GameMode::practice;
      refreshMenuUI();
      break;
    case UiAction::league:
      selectedLeague_ = a.value;
      selectedTrackIndex_ = selectedLeague_ * 5;
      refreshMenuUI();
      if (rom_ && inMenu_) loadPreview();
      break;
    case UiAction::track:
      selectedTrackIndex_ = a.value;
      refreshMenuUI();
      if (rom_ && inMenu_) loadPreview();
      break;
    case UiAction::difficulty:
      selectedDifficulty_ = Difficulty(a.value);
      refreshMenuUI();
      break;
    case UiAction::machine:
      selectedMachine_ = a.value;
      refreshMenuUI();
      break;
    case UiAction::startRace:
      startRace(selectedMode_ == GameMode::grand_prix ? selectedLeague_ * 5 : selectedTrackIndex_, true);
      break;
    case UiAction::resume: togglePause(); break;
    case UiAction::pauseRetry:
    case UiAction::resultRetry:
      if (activeSession_) startRace(activeSession_->track->meta.index, false);
      break;
    case UiAction::pauseCam:
      scene_.cycleCameraMode();
      sceneRendered_ = false;  // redrawn by frameLoop, also while paused
      break;
    case UiAction::pauseMenu:
    case UiAction::resultMenu: openMenu(); break;
    case UiAction::resultPrimary:
      if (!activeSession_ || !rom_) break;
      startRace(resultPrimaryTrack(*activeSession_->player, selectedMode_, activeSession_->track->meta.index,
                                   selectedLeague_, gp_),
                false);
      break;
  }
}

// Global hotkeys (Camera, Restart, Mute, Pause). KeyboardEvent repeats included, as in the browser.
void App::handleKey(const SDL_KeyboardEvent& key) {
  if (inMenu_) return;
  const SDL_Scancode code = key.scancode;
  if (code == SDL_SCANCODE_C) {
    scene_.cycleCameraMode();
    sceneRendered_ = false;  // redrawn by frameLoop, also while paused
  } else if (code == SDL_SCANCODE_M) {
    audio_.unlock();
    audio_.toggleMute();
  } else if (code == SDL_SCANCODE_R && activeSession_) {
    startRace(activeSession_->track->meta.index, false);
  } else if (code == SDL_SCANCODE_ESCAPE || code == SDL_SCANCODE_P) {
    togglePause();
  }
}

void App::browseRom() {
  static const SDL_DialogFileFilter filters[] = {{"F-Zero SNES ROM", "sfc;smc;bin"}};
  SDL_ShowOpenFileDialog(&RomDialogInbox::callback, RomDialogInbox::makeToken(romDialog_), dev_.window, filters, 1,
                         nullptr, false);
}

void App::boot() {
  // C++ only (gemini final review, finding 8): argument, FNERO_ROM, ./rom/, <executable>/rom/,
  // the build-time default, then the drop-file overlay (game/rom_source.h).
  std::string basePath;
  if (const char* base = SDL_GetBasePath()) basePath = base;
  for (const RomCandidate& candidate : romCandidates(opt_.romPath, std::getenv("FNERO_ROM"), basePath, FNERO_DEFAULT_ROM)) {
    if (!candidate.explicitChoice && !std::ifstream(candidate.path, std::ios::binary)) continue;
    loadRomFile(candidate.path, candidate.label);
    return;
  }
  romStatus_ = "Drop your F-Zero (Europe).sfc SNES ROM to launch!";
  romOverlay_ = true;
}

void App::resize() {
  int pw = 0, ph = 0, w = 0, h = 0;
  SDL_GetWindowSizeInPixels(dev_.window, &pw, &ph);
  SDL_GetWindowSize(dev_.window, &w, &h);
  pw = std::max(1, pw), ph = std::max(1, ph);
  if (uint32_t(pw) == frame_.width() && uint32_t(ph) == frame_.height()) return;
  frame_.setSize(uint32_t(pw), uint32_t(ph));
  // renderer.setPixelRatio(Math.min(devicePixelRatio, 1.5)) over the CSS-pixel viewport
  const double ratio = std::min(double(pw) / std::max(1, w), 1.5);
  scene_.resize(uint32_t(std::lround(w * ratio)), uint32_t(std::lround(h * ratio)));
  sceneRendered_ = false;
}

void App::drawUi(double nowSec) {
  dev_.imguiNewFrame();
  const ImVec2 viewport = ImGui::GetIO().DisplaySize;
  if (hudVisible_ && activeSession_) {
    ui::drawHud(ImGui::GetBackgroundDrawList(), viewport, hud_, minimap_, *activeSession_, nowSec);
  }
  const bool overlay = romOverlay_ || inMenu_ || pauseVisible_ || resultShown_;
  if (overlay) {
    ImGui::SetNextWindowPos({0, 0});
    ImGui::SetNextWindowSize(viewport);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
    ImGui::Begin("##overlay", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNav);
    if (romOverlay_) ui::drawRomOverlay(viewport, romStatus_, actions_);
    else if (inMenu_) ui::drawMenuOverlay(viewport, menu_, actions_);
    else if (resultShown_) ui::drawResultOverlay(viewport, result_, actions_);
    else if (pauseVisible_) ui::drawPauseOverlay(viewport, pauseSubtitle_, actions_);
    ImGui::End();
    ImGui::PopStyleVar(2);
  }
}

bool App::present() {
  bool ok = true;
  const bool lastFrame = capture() && frameIndex_ == opt_.frames - 1;
  bool acquired = dev_.beginFrame();
  // The screenshot frame waits for a swapchain (minimized / occluded window, display asleep): submit
  // the frame's scene work, then retry for up to ~2 s with a fresh command buffer.
  for (int attempt = 0; !acquired && lastFrame && attempt < 120; attempt++) {
    dev_.endFrame();
    SDL_Delay(16);
    SDL_PumpEvents();
    acquired = dev_.beginFrame();
  }
  if (!acquired && lastFrame) SDL_Log("fnero: no swapchain for the final frame; capturing the offscreen frame only");
  if (!acquired && !lastFrame) {
    dev_.renderImGui(nullptr);
    dev_.endFrame();
    return ok;
  }
  SDL_GPUCommandBuffer* cmd = dev_.cmd();
  if (sceneRendered_) {
    gfx::RenderTarget& out = scene_.output();
    SDL_GPUBlitInfo blit{};
    blit.source = {out.color.get(), 0, 0, 0, 0, out.width(), out.height()};
    blit.destination = {frame_.color.get(), 0, 0, 0, 0, frame_.width(), frame_.height()};
    blit.load_op = SDL_GPU_LOADOP_DONT_CARE;
    blit.filter = SDL_GPU_FILTER_LINEAR;
    SDL_BlitGPUTexture(cmd, &blit);
  } else {  // body { background: var(--bg-deep) }
    SDL_GPUColorTargetInfo color{};
    color.texture = frame_.color.get();
    color.clear_color = {7 / 255.0f, 11 / 255.0f, 24 / 255.0f, 1};
    color.load_op = SDL_GPU_LOADOP_CLEAR;
    color.store_op = SDL_GPU_STOREOP_STORE;
    SDL_EndGPURenderPass(SDL_BeginGPURenderPass(cmd, &color, 1, nullptr));
  }
  dev_.renderImGui(frame_.color.get());
  if (acquired) {
    SDL_GPUBlitInfo blit{};
    blit.source = {frame_.color.get(), 0, 0, 0, 0, frame_.width(), frame_.height()};
    blit.destination = {dev_.swapchain, 0, 0, 0, 0, dev_.swapchainWidth, dev_.swapchainHeight};
    blit.load_op = SDL_GPU_LOADOP_DONT_CARE;
    blit.filter = SDL_GPU_FILTER_LINEAR;
    SDL_BlitGPUTexture(cmd, &blit);
  }

  if (lastFrame && !opt_.screenshot.empty()) {
    std::vector<uint8_t> px = gfx::downloadTexture(dev_, frame_.color);
    // A failed readback is empty, never a black image that passes (codex final review, finding 10).
    const bool complete = px.size() == size_t(frame_.width()) * frame_.height() * 4;
    if (!complete) SDL_Log("fnero: screenshot readback FAILED (%zu bytes)", px.size());
    const bool bgra = dev_.swapchainFormat == SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM ||
                      dev_.swapchainFormat == SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM_SRGB;
    for (size_t i = 0; i < px.size(); i += 4) {
      if (bgra) std::swap(px[i], px[i + 2]);
      px[i + 3] = 255;
    }
    const bool written = complete && gfx::writePng(opt_.screenshot, frame_.width(), frame_.height(), px.data());
    SDL_Log("fnero: screenshot %s %s (%ux%u)", opt_.screenshot.c_str(), written ? "written" : "FAILED", frame_.width(),
            frame_.height());
    ok = written;
    screenshotWritten_ = written;
    if (sceneRendered_) {
      const gfx::RenderTarget& hdr = scene_.postFx().hdrTarget();
      const gfx::HalfFloatStats st = gfx::checkHalfFloat(gfx::downloadTexture(dev_, hdr.color));
      // Only a read of the whole target counts as checked (4 half floats per pixel).
      hdrChecked_ = st.values == uint64_t(hdr.width()) * hdr.height() * 4;
      SDL_Log("fnero: HDR target check %llu values%s, NaN %llu, Inf %llu, negative %llu, max %.3f",
              (unsigned long long)st.values, hdrChecked_ ? "" : " (readback FAILED)", (unsigned long long)st.nan,
              (unsigned long long)st.inf, (unsigned long long)st.negative, st.maxValue);
      if (st.nan || st.inf || !hdrChecked_) ok = false;
    } else {
      SDL_Log("fnero: no scene was rendered, so the HDR NaN check could not run");
    }
  }
  dev_.endFrame();
  return ok;
}

int App::run() {
  ImGui::GetIO().IniFilename = nullptr;
  ui::loadFonts();
  ui::applyStyle();
  if (opt_.noVsync) {
    const SDL_GPUPresentMode mode =
        SDL_WindowSupportsGPUPresentMode(dev_.gpu, dev_.window, SDL_GPU_PRESENTMODE_IMMEDIATE) ? SDL_GPU_PRESENTMODE_IMMEDIATE
                                                                                                : SDL_GPU_PRESENTMODE_MAILBOX;
    SDL_SetGPUSwapchainParameters(dev_.gpu, dev_.window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, mode);
  }
  resize();
  boot();
  if (opt_.camera) while (scene_.cameraMode != *opt_.camera) scene_.cycleCameraMode();
  if (rom_) {
    selectedMachine_ = std::clamp(opt_.machine, 0, 3);
    if (opt_.difficulty) selectedDifficulty_ = *opt_.difficulty;
    if (opt_.practiceTab) handleAction({UiAction::tabPractice});
    refreshMenuUI();
    if (opt_.autoplay >= 0) {
      const int32_t track = std::clamp(opt_.autoplay, 0, 14);
      selectedMode_ = opt_.practice ? GameMode::practice : GameMode::grand_prix;
      selectedLeague_ = track / 5;
      selectedTrackIndex_ = track;
      startRace(track, true);
    }
  }

  const uint64_t startNs = SDL_GetTicksNS();
  for (frameIndex_ = 0; running_ && frameIndex_ != opt_.frames; frameIndex_++) {
    const auto frameStart = std::chrono::steady_clock::now();
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
      ImGui_ImplSDL3_ProcessEvent(&e);
      input_.handleEvent(e);
      switch (e.type) {
        case SDL_EVENT_QUIT:
          SDL_Log("fnero: quit requested at frame %d", frameIndex_);
          running_ = false;
          break;
        case SDL_EVENT_KEY_DOWN: handleKey(e.key); break;
        case SDL_EVENT_DROP_FILE:
          if (romOverlay_ || inMenu_) loadRomFile(e.drop.data, fileName(e.drop.data));
          break;
        default: break;
      }
    }
    if (const std::optional<std::string> path = romDialog_->take()) loadRomFile(*path, fileName(*path));
    audio_.pump();
    // UI clicks of the previous frame (applied once its GPU work was submitted).
    std::vector<UiAction> actions;
    actions.swap(actions_);
    for (const UiAction& a : actions) handleAction(a);
    if (opt_.pause && capture() && frameIndex_ == opt_.frames - 2) togglePause();
    if (opt_.flowTest) {  // scripted clicks through the whole flow (crash / resource-lifetime smoke test)
      static const std::vector<std::pair<int, UiAction>> script{
          {60, {UiAction::league, 1}},       {120, {UiAction::machine, 2}},  {180, {UiAction::startRace}},
          {420, {UiAction::pauseCam}},       {480, {UiAction::pauseRetry}},  {600, {UiAction::pauseMenu}},
          {660, {UiAction::tabPractice}},    {720, {UiAction::track, 9}},    {780, {UiAction::toggleHz}},
          {840, {UiAction::difficulty, 3}},  {900, {UiAction::startRace}},   {1100, {UiAction::resultMenu}},
          {1160, {UiAction::tabGp}},         {1220, {UiAction::league, 2}},  {1280, {UiAction::startRace}},
      };
      for (const auto& [at, action] : script)
        if (frameIndex_ == at) handleAction(action);
      if (frameIndex_ == 300) togglePause();
    }

    resize();
    const double nowMs = capture() ? frameIndex_ * 1000.0 / 60 : (SDL_GetTicksNS() - startNs) / 1e6;
    frameLoop(nowMs);
    if (inMenu_ && rom_) turntable_.frame(nowMs / 1000);
    drawUi(nowMs / 1000);
    if (!present()) result_code_ = 1;

    if (frameIndex_ > 0) {  // the first frame carries the load-time uploads
      frameMsSum_ += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - frameStart).count();
      timedFrames_++;
    }
  }
  SDL_WaitForGPUIdle(dev_.gpu);
  if (capture()) {  // a scripted run that did not do everything it was asked for fails
    if (frameIndex_ != opt_.frames) {
      SDL_Log("fnero: FAILED: scripted run stopped after %d of %d frames (quit event or signal)", frameIndex_, opt_.frames);
      result_code_ = 1;
    } else if (!opt_.screenshot.empty() && (!screenshotWritten_ || !hdrChecked_)) {
      SDL_Log("fnero: FAILED: scripted run ended without %s", !screenshotWritten_ ? "a screenshot" : "the HDR NaN check");
      result_code_ = 1;
    } else if ((opt_.autoplay >= 0 || opt_.flowTest) && !rom_) {
      // C++ only (codex final review, finding 14): the ROM prompt alone must not pass a race run.
      SDL_Log("fnero: FAILED: scripted run without a ROM (%s)", romStatus_.c_str());
      result_code_ = 1;
    } else if (opt_.autoplay >= 0 && !opt_.flowTest && (!activeSession_ || inMenu_)) {
      SDL_Log("fnero: FAILED: --autoplay ended without a race session");
      result_code_ = 1;
    }
  }
  if (timedFrames_ > 0) {
    SDL_Log("fnero: %lld frames, avg frame %.3f ms; %lld sim ticks, avg tick %.4f ms", (long long)timedFrames_,
            frameMsSum_ / double(timedFrames_), (long long)ticks_, ticks_ ? tickMsSum_ / double(ticks_) : 0.0);
  }
  if (activeSession_ && !inMenu_) {
    const RacerState& p = *activeSession_->player;
    SDL_Log("fnero: race state lap %d rank %d time %.2f finished %d exploded %d rankedOut %d results %d", p.lap, p.rank,
            p.raceTime, int(p.finished), int(p.exploded), int(p.rankedOut), int(resultShown_));
  }
  return result_code_;
}

std::optional<CameraMode> parseCamera(const std::string& s) {
  if (s == "chase") return CameraMode::chase;
  if (s == "classic") return CameraMode::classic;
  if (s == "cockpit") return CameraMode::cockpit;
  return std::nullopt;
}

std::optional<Difficulty> parseDifficulty(const std::string& s) {
  if (s == "beginner") return Difficulty::beginner;
  if (s == "standard") return Difficulty::standard;
  if (s == "expert") return Difficulty::expert;
  if (s == "master") return Difficulty::master;
  return std::nullopt;
}

}  // namespace
}  // namespace fnero

int main(int argc, char** argv) {
  if (argc > 1 && std::strcmp(argv[1], "--audio-demo") == 0) {  // Task 4: menu music check (audio/audio_demo.h)
    return fnero::runAudioDemo(FNERO_DEFAULT_ROM, argc > 2 ? std::atof(argv[2]) : 5.0);
  }
  if (fnero::hasVenueDemoFlag(argc, argv)) return fnero::runVenueDemo(argc, argv, FNERO_DEFAULT_ROM);  // Task 7 (render/venue_demo.h)
  if (fnero::hasMachinesDemoFlag(argc, argv)) return fnero::machinesDemoMain(argc, argv, FNERO_DEFAULT_ROM);  // Task 6 (render/machines_demo.h)
  fnero::Options opt;
  bool gfxDemo = false;
  for (int i = 1; i < argc; i++) {
    const std::string arg = argv[i];
    const bool hasValue = i + 1 < argc;
    if (arg == "--frames" && hasValue) opt.frames = std::atoi(argv[++i]);
    else if (arg == "--gfx-demo") gfxDemo = true;
    else if (arg == "--screenshot" && hasValue) opt.screenshot = argv[++i];
    else if (arg == "--autoplay" && hasValue) opt.autoplay = std::atoi(argv[++i]);
    else if (arg == "--machine" && hasValue) opt.machine = std::atoi(argv[++i]);
    else if (arg == "--camera" && hasValue) opt.camera = fnero::parseCamera(argv[++i]);
    else if (arg == "--difficulty" && hasValue) opt.difficulty = fnero::parseDifficulty(argv[++i]);
    else if (arg == "--practice") opt.practice = true;
    else if (arg == "--menu-tab" && hasValue) opt.practiceTab = std::string(argv[++i]) == "practice";
    else if (arg == "--pause") opt.pause = true;
    else if (arg == "--no-vsync") opt.noVsync = true;
    else if (arg == "--flow-test") opt.flowTest = true;
    else if (arg.rfind("--", 0) != 0) opt.romPath = arg;
    else SDL_Log("fnero: unknown option %s", arg.c_str());
  }

  if (gfxDemo) {  // Task 5: gfx layer smoke scene (see gfx/demo.h)
    if (!SDL_Init(SDL_INIT_VIDEO)) {
      SDL_Log("SDL_Init: %s", SDL_GetError());
      return 1;
    }
    int rc = 1;
    {
      fnero::gfx::Device dev;
      if (dev.init("fnero gfx demo", 1280, 720)) {
        dev.initImGui();
        rc = fnero::gfx::runGfxDemo(dev, {opt.frames, opt.screenshot});
      }
    }
    SDL_Quit();
    return rc;
  }

  // Scripted capture runs stay silent (the audio engine still runs, on SDL's dummy driver).
  if (opt.frames > 0) SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
  if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) {
    SDL_Log("SDL_Init: %s", SDL_GetError());
    return 1;
  }
  int rc = 1;
  {
    fnero::gfx::Device dev;
    if (dev.init("F-NERO \u2014 F-Zero SNES 3D Voxel Edition", 1280, 720)) {
      dev.initImGui();
      {
        fnero::App app(dev, std::move(opt));
        rc = app.run();
      }
    }
  }
  SDL_Quit();
  return rc;
}
