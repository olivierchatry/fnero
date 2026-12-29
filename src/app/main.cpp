// Port of src/main.ts (+ index.html): ROM boot, setup menu, Grand Prix championship flow, HUD,
// pause / results overlays and the fixed-timestep simulation loop with interpolated rendering.
//
// Command line (positional ROM path, then flags):
//   fnero [rom.sfc]                     ROM: argument, else env FNERO_ROM, else rom/F-Zero (Europe).sfc
//                                       in the current directory, else next to the executable, else the
//                                       build-time default (FNERO_DEFAULT_ROM), else the drop-file overlay.
//   --autoplay <track>                  skip the menu: Grand Prix race on track 0..14 (0..4 with BS F-Zero
//                                       Grand Prix 2) driven by the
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
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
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
#include "ui/menu.h"
#include "ui/snes_hud.h"
#include "ui/snes_menu.h"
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
        bestLaps_(savePath("best_laps.txt")),
        frame_(dev, {1, 1, dev.swapchainFormat, false}) {}
  ~App() { romDialog_->close(); }
  int run();

 private:
  std::string savePath(const std::string& file) const {  // empty: scripted runs keep records in memory only
    char* pref = capture() ? nullptr : SDL_GetPrefPath("fnero", "fnero");
    if (!pref) return {};
    std::string path = std::string(pref) + file;
    SDL_free(pref);
    return path;
  }
  std::string ghostPath(size_t track) const { return savePath("bs_ghost_" + std::to_string(track + 1) + ".bin"); }
  // The store's keys: the Satellaview's best laps are apart from the European ones, and its best races too.
  int32_t bestLapId(int32_t track) const { return track + (rom_->satellaview ? 100 : 0); }
  static int32_t bestRaceId(int32_t track) { return track + 200; }
  int32_t lastCourse() const { return rom_ ? int32_t(rom_->trackList.size()) - 1 : 0; }
  bool capture() const { return opt_.frames > 0; }

  // main.ts
  void boot();
  void loadRomFile(const std::string& path);
  void initializeRom(const std::string& path);
  void switchRom();
  void showPreview(std::unique_ptr<RaceSession> preview);
  void openMenu();
  void startRace(int32_t trackIdx, bool resetGp = false);
  void togglePause();
  void showRaceResult();
  void pauseInput(const ui::SnesMenuInput& in);
  void resultInput(const ui::SnesMenuInput& in);
  void updateHud(double dtSec);
  void showBanner(const std::string& text, double durationSec);
  void frameLoop(double nowMs);
  void handleAction(const UiAction& a);
  void handleKey(const SDL_KeyboardEvent& key);
  void handlePad(const SDL_GamepadButtonEvent& button);
  void menuInput(const ui::SnesMenuInput& in);
  ui::SnesMenuState snesMenuState() const;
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
  ui::SnesCanvas snesCanvas_;
  ui::SnesLayer snesLayer_{dev_};
  ui::SnesMenu snesMenu_;
  BestLapStore bestLaps_;
  gfx::RenderTarget frame_;  // window-sized: scene output + UI, blitted to the swapchain

  // App State
  std::unique_ptr<FZeroRomData> rom_;
  std::string romPath_;            // absolute
  std::vector<std::string> roms_;  // the games Tab switches between
  GameMode selectedMode_ = GameMode::grand_prix;
  int32_t selectedLeague_ = 0;
  int32_t selectedTrackIndex_ = 0;
  int32_t selectedMachine_ = 0;
  int32_t selectedRival_ = 0;  // SnesMenuState::rival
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
  bool bannerVisible_ = false;
  bool hudVisible_ = false;
  bool pauseVisible_ = false, pauseYes_ = false, gaveUp_ = false;
  double giveUpSince_ = -1;  // when YES was answered, while the race fades out
  RaceResultView result_;           // the championship bookkeeping of the finished race
  ui::SnesResultView snesResult_;   // what the cartridge's result screens show
  double resultSince_ = 0, uiNow_ = 0;  // when the current result screen began, the UI clock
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
  bannerVisible_ = true;
}

void App::loadRomFile(const std::string& path) {
  // The size is checked before reading (a dropped multi-GB file is refused at once), and every
  // failure, reading included, keeps the previous ROM and scene (codex final review, 5 and 12).
  try {
    initializeRom(path);
  } catch (const std::exception& err) {
    romStatus_ = std::string("Error: ") + err.what();
    romOverlay_ = true;
  }
}

// The next game of the rom/ folder. Files that turn out not to be F-Zero are passed over.
void App::switchRom() {
  const size_t n = roms_.size(), here = size_t(std::find(roms_.begin(), roms_.end(), romPath_) - roms_.begin());
  for (size_t i = 1; i <= n; i++) {
    const std::string path = roms_[here == n ? i - 1 : (here + i) % n];
    if (path == romPath_) return;
    try {
      return initializeRom(path);
    } catch (const std::exception& err) {
      SDL_Log("fnero: skipped %s: %s", path.c_str(), err.what());
    }
  }
}

void App::initializeRom(const std::string& path) {
  // C++ only (codex final review, finding 5): stage the candidate. Everything that can reject a
  // malformed ROM runs before anything is switched over: decoding every course (they stay
  // cached, so a later race start or menu click cannot throw), building every hull, and the
  // preview session. A throw here leaves the previous ROM, session and scene untouched.
  auto parsed = std::make_unique<FZeroRomData>(parseFZeroRom(readRomFile(path)));
  const int32_t courses = int32_t(parsed->trackList.size());
  for (int32_t t = 0; t < courses; t++) parsed->decodeTrack(t);
  prewarmVoxelHovercrafts(*parsed);  // Task 12: every fine hull's meshes now, not on a menu or race frame
  const int32_t candidateHz = parsed->isPal ? 50 : 60;
  if (parsed->satellaview) {  // the player's own runs, where they beat the ones on the cartridge
    for (size_t t = 0; t < parsed->ghosts.size(); t++)
      if (std::optional<GhostRun> own = loadGhost(ghostPath(t)); own && own->timeSec < parsed->ghosts[t].timeSec)
        parsed->ghosts[t] = std::move(*own);
  }
  const int32_t course = selectedTrackIndex_ < courses ? selectedTrackIndex_ : 0;
  auto preview = std::make_unique<RaceSession>(createRaceSession(*parsed, course, selectedMachine_,
                                                                 GameMode::practice, Difficulty::standard, candidateHz, false));

  // Commit. The previous ROM stays alive until the session, scene and turntable have moved off it.
  std::unique_ptr<FZeroRomData> previous = std::move(rom_);
  std::unique_ptr<RaceSession> previousSession = std::move(activeSession_);
  rom_ = std::move(parsed);
  std::error_code ec;
  romPath_ = std::filesystem::canonical(path, ec).string();
  selectedTrackIndex_ = course;
  selectedLeague_ = course / 5;
  tickRateHz_ = candidateHz;
  romOverlay_ = false;

  openMenu();

  // Load Mute City I as a live 3D voxel background behind the setup menu!
  showPreview(std::move(preview));
  (void)previous;
  (void)previousSession;
}

// The course behind the title screen. It is not reloaded when the menu picks another one, except on the
// Satellaview's course screen: building a course takes a third of a second, and the select screen is opaque.
void App::showPreview(std::unique_ptr<RaceSession> preview) {
  // The scene holds references into the session: the old one stays alive until the scene moved on.
  scene_.loadRaceSession(*preview);
  activeSession_ = std::move(preview);
  sceneRendered_ = true;
}

void App::openMenu() {
  inMenu_ = true;
  resultShown_ = false;
  if (rom_) {
    audio_.unlock();  // no click needed first on the desktop: the title music starts with the menu
    audio_.load(rom_->rawRom);
  }
  const char* base = SDL_GetBasePath();
  roms_ = romFiles(romFolders(base ? base : "", FNERO_DEFAULT_ROM));
  hudVisible_ = false;
  pauseVisible_ = false;
  giveUpSince_ = -1;
  snesMenu_.reset();
}

constexpr double kGiveUpSec = 0.66;  // from YES to the results: the audio engine's giveUp()
constexpr double kLostSongSec = 1.4;  // from the explosion to the song of defeat: RaceSound
constexpr double kWreckSec = 4.6;     // and to the results, for the wreck to burn out
constexpr double kUnsetBestSec = 437.17;  // the Satellaview's BEST before a race is finished
constexpr double kIntroSec = 3.7;  // the cartridge's 185 PAL frames, the length of its jingle

void App::startRace(int32_t trackIdx, bool resetGp) {
  if (!rom_) return;
  audio_.unlock();
  if (resetGp) gp_.reset();

  inMenu_ = false;
  resultShown_ = false;
  pauseVisible_ = false;
  giveUpSince_ = -1;
  gaveUp_ = false;
  hudVisible_ = true;
  scene_.hidePlayer = false;

  const bool choice = rom_->satellaview && selectedMode_ == GameMode::practice;
  auto session = std::make_unique<RaceSession>(createRaceSession(*rom_, trackIdx, selectedMachine_, selectedMode_,
                                                                 selectedDifficulty_, tickRateHz_,
                                                                 !choice || selectedRival_ != ui::kNoRival,
                                                                 choice ? std::optional(selectedRival_) : std::nullopt));
  scene_.loadRaceSession(*session);
  activeSession_ = std::move(session);
  sceneRendered_ = true;

  lastTime_ = -1;  // performance.now() at the next frame
  accumulator_ = 0;
  // The scripted flow shows the intro on its retry only: it needs its frames for racing.
  const bool intro = opt_.flowTest ? !resetGp : opt_.autoplay < 0;
  scene_.startIntro(intro ? kIntroSec : 0);
  if (intro) {  // the SNES intro: the camera circles down onto the grid, then the countdown starts
    showBanner((selectedMode_ == GameMode::grand_prix ? std::to_string(trackIdx % 5 + 1) + ". " : std::string()) +
                   activeSession_->track->meta.name,
               kIntroSec);
  }
  // The start signals are timed by the song itself: with the intro, they begin with the first simulation
  // tick (RaceSound), and the arrival jingle plays until then.
  audio_.load(rom_->rawRom, &activeSession_->track->meta, intro ? Ports{2, 0, 0, 0} : Ports{1, 1, 0, 0});
}

void App::togglePause() {
  if (!activeSession_ || inMenu_ || resultShown_) return;
  RaceSession& s = *activeSession_;
  // As on the cartridge, START does nothing before the green light or once the race is over.
  const RacerState& p = *s.player;
  if (p.exploded && p.explodeTimer >= s.tickRateHz * kLostSongSec) return showRaceResult();  // but for the wreck: seen enough
  if (giveUpSince_ >= 0 || (!s.paused && (!s.raceStarted || p.finished || p.exploded || p.rankedOut))) return;
  s.paused = !s.paused;
  if (s.paused) audio_.pause();
  else audio_.resume();
  pauseVisible_ = s.paused;
  pauseYes_ = false;
}

void App::showRaceResult() {
  if (resultShown_ || !rom_) return;
  resultShown_ = true;
  const RaceSession& s = *activeSession_;
  const RacerState& p = *s.player;
  const int32_t course = s.track->meta.index;
  bestLaps_.saveIfFaster(bestLapId(course), p.bestLapTime);
  if (rom_->satellaview && s.mode == GameMode::practice && p.finished && !p.exploded) {
    bestLaps_.saveIfFaster(bestRaceId(course), p.raceTime);
    if (s.ghost && p.rank == 1) {  // $02:FB0B: a run that beats the ghost takes its place
      GhostRun run = s.recording;
      run.machine = p.machineIndex, run.timeSec = p.raceTime;
      if (const std::string path = ghostPath(size_t(course)); !path.empty()) saveGhost(path, run);
      rom_->ghosts[size_t(course)] = std::move(run);
    }
  }
  RacerState counted = p;  // giving up costs a machine, as a rank-out does
  if (gaveUp_) counted.rankedOut = true;
  result_ = buildRaceResult(counted, s.mode, s.track->meta, rom_->trackList, rom_->machines[size_t(p.machineIndex)].name,
                            selectedLeague_, gp_);
  using R = ui::SnesResultView;
  const bool gp = s.mode == GameMode::grand_prix;
  R& v = snesResult_;
  v = {};
  v.end = gaveUp_ ? R::End::gaveUp : p.exploded ? R::End::destroyed : p.rankedOut ? R::End::rankedOut : R::End::finished;
  v.screen = v.end == R::End::rankedOut || v.end == R::End::destroyed ? R::Screen::lost : R::Screen::table;
  v.lapTimes = p.lapTimes;
  v.lapRanks = p.lapRanks;
  if (v.end == R::End::rankedOut && !p.lapTimes.empty())
    v.cutoff = LAP_RANK_CUTOFFS[size_t(std::min<size_t>(4, p.lapTimes.size() - 1))];
  v.total = p.raceTime;
  v.finalRank = p.rank;
  v.rowsShown = 0;
  v.gameOver = gp && v.end != R::End::finished && !result_.primaryVisible;
  v.score = gp ? gp_.score : 0;
  v.spares = gp ? gp_.spareMachines : -1;
  v.machine = p.machineIndex;
  resultSince_ = uiNow_;
}

void App::updateHud(double dtSec) {
  // Announcement banner decay
  if (bannerTimeout_ > 0) {
    bannerTimeout_ -= dtSec;
    if (bannerTimeout_ <= 0) {
      bannerVisible_ = false;
      bannerText_.clear();
    }
  } else if (!bannerText_.empty()) {
    bannerVisible_ = false;
  }
}

void App::frameLoop(double now) {
  if (inMenu_ && activeSession_ && snesMenu_.screen() == ui::SnesMenu::Screen::course &&
      activeSession_->track->meta.index != selectedTrackIndex_) {  // the course being chosen is the one behind
    showPreview(std::make_unique<RaceSession>(createRaceSession(*rom_, selectedTrackIndex_, selectedMachine_, GameMode::practice,
                                                                Difficulty::standard, tickRateHz_, false)));
  }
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
    if (giveUpSince_ >= 0) {  // the race stays frozen, and none of its sounds goes on behind the results
      const double sec = now / 1000 - giveUpSince_;
      audio_.giveUp(sec);
      if (sec >= kGiveUpSec) {
        giveUpSince_ = -1;
        pauseVisible_ = false;
        gaveUp_ = true;
        showRaceResult();
      }
    }
    // C++ only (codex final review, finding 13): a resize recreates the scene targets and a camera
    // change moves the view; draw the frozen pose again, without advancing simulation time.
    if (!sceneRendered_) {
      scene_.syncSession(session, {}, 0, accumulator_ / fixedStep);
      sceneRendered_ = true;
    }
    return;
  }
  if (scene_.introActive()) {  // the simulation (and the countdown) waits for the intro camera
    scene_.syncSession(session, {}, rawDt, 0);
    sceneRendered_ = true;
    updateHud(rawDt);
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
    if (ev.type == RaceEventType::final_lap && mine) showBanner("FINAL LAP!", 1.8);
    else if (ev.type == RaceEventType::boost_start && mine) showBanner("S-JET!", 0.7);
    else if (ev.type == RaceEventType::race_finish && mine) showBanner("FINISH!!", 1.6);
  }

  scene_.syncSession(session, allEvents, rawDt, accumulator_ / fixedStep);
  sceneRendered_ = true;
  updateHud(rawDt);

  // Trigger results modal shortly after finish, rank-out, or explosion
  const RacerState& pl = *session.player;
  if (!resultShown_) {
    if (pl.exploded && pl.explodeTimer >= session.tickRateHz * kWreckSec) {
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
    case UiAction::track: case UiAction::difficulty: case UiAction::machine: case UiAction::rival:
      audio_.menuSelect();
      break;
    default: break;
  }
  switch (a.kind) {
    case UiAction::browseRom: browseRom(); break;
    case UiAction::switchRom: switchRom(); break;
    case UiAction::toggleHz:
      tickRateHz_ = tickRateHz_ == 60 ? 50 : 60;
      break;
    case UiAction::toggleMute:
      audio_.unlock();
      audio_.toggleMute();
      break;
    case UiAction::tabGp:
      selectedMode_ = GameMode::grand_prix;
      selectedTrackIndex_ = selectedLeague_ * 5;
      break;
    case UiAction::tabPractice:
      selectedMode_ = GameMode::practice;
      break;
    case UiAction::league:
      selectedLeague_ = std::min(a.value, lastCourse() / 5);
      selectedTrackIndex_ = selectedLeague_ * 5;
      break;
    case UiAction::track:
      selectedTrackIndex_ = std::min(a.value, lastCourse());
      break;
    case UiAction::rival:
      selectedRival_ = a.value;
      break;
    case UiAction::difficulty:
      selectedDifficulty_ = Difficulty(a.value);
      break;
    case UiAction::machine:
      selectedMachine_ = a.value;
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

void App::menuInput(const ui::SnesMenuInput& in) {
  if (!rom_ || romOverlay_) return;
  snesMenu_.update(in, snesMenuState(), actions_);
  if (in.confirm || in.back) audio_.menuSelect();
}

ui::SnesMenuState App::snesMenuState() const {
  return {selectedMode_, selectedLeague_, selectedTrackIndex_, selectedMachine_, selectedDifficulty_, tickRateHz_,
          audio_.muted, rom_->satellaview,
          std::any_of(roms_.begin(), roms_.end(), [&](const std::string& r) { return r != romPath_; }), selectedRival_};
}

void App::handlePad(const SDL_GamepadButtonEvent& b) {
  ui::SnesMenuInput in;
  in.up = b.button == SDL_GAMEPAD_BUTTON_DPAD_UP;
  in.down = b.button == SDL_GAMEPAD_BUTTON_DPAD_DOWN;
  in.left = b.button == SDL_GAMEPAD_BUTTON_DPAD_LEFT;
  in.right = b.button == SDL_GAMEPAD_BUTTON_DPAD_RIGHT;
  in.confirm = b.button == SDL_GAMEPAD_BUTTON_SOUTH || b.button == SDL_GAMEPAD_BUTTON_START;
  in.back = b.button == SDL_GAMEPAD_BUTTON_EAST || b.button == SDL_GAMEPAD_BUTTON_BACK;
  if (inMenu_) menuInput(in);
  else if (pauseVisible_) {  // only START answers, as on the cartridge: the gas button may be held
    in.confirm = b.button == SDL_GAMEPAD_BUTTON_START;
    in.back = false;
    pauseInput(in);
  }
  else if (resultShown_) resultInput(in);
  else if (b.button == SDL_GAMEPAD_BUTTON_START) togglePause();
}

// GIVE UP ? YES / NO. Giving up ends the race on the result screens, at the price of a machine.
void App::pauseInput(const ui::SnesMenuInput& in) {
  if (giveUpSince_ >= 0) return;
  if (in.left || in.right) {
    if (pauseYes_ == in.left) return;
    pauseYes_ = in.left;
    audio_.pause();
  } else if (in.back) {
    togglePause();
  } else if (in.confirm) {
    if (pauseYes_) giveUpSince_ = uiNow_;
    else togglePause();
  }
}

// YOU LOST -> the lap table -> next race, or TRY AGAIN / END GAME.
void App::resultInput(const ui::SnesMenuInput& in) {
  using R = ui::SnesResultView;
  R& r = snesResult_;
  if (r.screen == R::Screen::choice && (in.up || in.down) && !r.gameOver) {
    r.tryAgain = !r.tryAgain;
    audio_.menuSelect();
    return;
  }
  if (!in.confirm) return;
  audio_.menuSelect();
  const bool gp = activeSession_ && activeSession_->mode == GameMode::grand_prix;
  if (r.screen == R::Screen::lost) {
    r.screen = R::Screen::table, resultSince_ = uiNow_;
  } else if (r.screen == R::Screen::table) {
    if (r.rowsShown < int(r.lapTimes.size())) r.rowsShown = 5;  // first press shows the whole table
    else if (gp && r.end == R::End::finished) handleAction({result_.primaryVisible ? UiAction::resultPrimary : UiAction::resultMenu});
    else r.screen = R::Screen::choice;
  } else if (r.gameOver || !r.tryAgain) {
    handleAction({UiAction::resultMenu});
  } else {  // a Grand Prix retry spends the spare machine buildRaceResult already took
    handleAction({gp ? UiAction::resultPrimary : UiAction::resultRetry});
  }
}

// Global hotkeys (Camera, Restart, Mute, Pause). KeyboardEvent repeats included, as in the browser.
void App::handleKey(const SDL_KeyboardEvent& key) {
  if (inMenu_) {  // the cartridge menus: arrows / WASD, Enter / Space / Z, Esc / Backspace / X
    const SDL_Scancode k = key.scancode;
    ui::SnesMenuInput in;
    in.up = k == SDL_SCANCODE_UP || k == SDL_SCANCODE_W;
    in.down = k == SDL_SCANCODE_DOWN || k == SDL_SCANCODE_S;
    in.left = k == SDL_SCANCODE_LEFT || k == SDL_SCANCODE_A;
    in.right = k == SDL_SCANCODE_RIGHT || k == SDL_SCANCODE_D;
    in.confirm = k == SDL_SCANCODE_RETURN || k == SDL_SCANCODE_KP_ENTER || k == SDL_SCANCODE_SPACE || k == SDL_SCANCODE_Z;
    in.back = k == SDL_SCANCODE_ESCAPE || k == SDL_SCANCODE_BACKSPACE || k == SDL_SCANCODE_X;
    in.hz = k == SDL_SCANCODE_H;
    in.mute = k == SDL_SCANCODE_M;
    in.loadRom = k == SDL_SCANCODE_L;
    in.switchRom = k == SDL_SCANCODE_TAB && !key.repeat;
    menuInput(in);
    return;
  }
  const SDL_Scancode code = key.scancode;
  if (pauseVisible_ || resultShown_) {  // the cartridge's pause question and result screens
    if (key.repeat) return;
    ui::SnesMenuInput in;
    in.up = code == SDL_SCANCODE_UP || code == SDL_SCANCODE_W;
    in.down = code == SDL_SCANCODE_DOWN || code == SDL_SCANCODE_S;
    in.left = code == SDL_SCANCODE_LEFT || code == SDL_SCANCODE_A;
    in.right = code == SDL_SCANCODE_RIGHT || code == SDL_SCANCODE_D;
    in.confirm = code == SDL_SCANCODE_RETURN || code == SDL_SCANCODE_KP_ENTER ||
                 (resultShown_ && (code == SDL_SCANCODE_SPACE || code == SDL_SCANCODE_Z));  // Z is the gas
    in.back = code == SDL_SCANCODE_ESCAPE || code == SDL_SCANCODE_P;  // never gives up
    if (pauseVisible_ && in != ui::SnesMenuInput{}) return pauseInput(in);
    if (resultShown_ && in != ui::SnesMenuInput{}) return resultInput(in);
  }
  if (code == SDL_SCANCODE_C) {
    scene_.cycleCameraMode();
    sceneRendered_ = false;  // redrawn by frameLoop, also while paused
  } else if (code == SDL_SCANCODE_M) {
    audio_.unlock();
    audio_.toggleMute();
  } else if (code == SDL_SCANCODE_R && activeSession_) {
    startRace(activeSession_->track->meta.index, false);
  } else if (!key.repeat && (code == SDL_SCANCODE_ESCAPE || code == SDL_SCANCODE_P || code == SDL_SCANCODE_RETURN ||
                             code == SDL_SCANCODE_KP_ENTER)) {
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
    loadRomFile(candidate.path);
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
  uiNow_ = nowSec;
  const ImVec2 viewport = ImGui::GetIO().DisplaySize;
  const bool menu = inMenu_ && rom_ && !romOverlay_, hud = hudVisible_ && activeSession_ && rom_;
  if (menu || hud) {  // the cartridge menus and race HUD, pixel for pixel
    int pw = 0, ph = 0;
    SDL_GetWindowSizeInPixels(dev_.window, &pw, &ph);
    snesLayer_.layout(snesCanvas_, pw, ph);
    snesCanvas_.clear();
    if (hud && resultShown_) {
      using R = ui::SnesResultView;
      R& r = snesResult_;
      if (r.screen == R::Screen::lost && nowSec - resultSince_ > 3) r.screen = R::Screen::table, resultSince_ = nowSec;
      if (r.screen == R::Screen::table) r.rowsShown = std::max(r.rowsShown, int((nowSec - resultSince_) / 0.4));
      ui::drawSnesResult(snesCanvas_, *rom_, r, nowSec);
    } else if (hud) {
      const RaceSession& s = *activeSession_;
      const RacerState& p = *s.player;
      const bool gp = s.mode == GameMode::grand_prix;
      ui::SnesHudView v;
      v.score = gp ? gp_.score : 0;
      v.rank = p.rank;
      v.safeCutoff = gp ? LAP_RANK_CUTOFFS[size_t(std::clamp(p.lap - 1, 0, 4))] : 0;
      v.energy = double(p.energy) / MAX_ENERGY;
      v.speedKmh = speedToKmh(p.speed);
      v.raceTimeSec = p.raceTime;
      v.spares = gp ? gp_.spareMachines : -1;
      v.machine = p.machineIndex;
      v.boostCharges = p.boostCharges;
      v.recordSec = s.ghost ? s.ghost->timeSec : bestLaps_.load(bestRaceId(s.track->meta.index)).value_or(kUnsetBestSec);
      if (bannerVisible_ && !pauseVisible_) v.banner = bannerText_;
      ui::drawSnesHud(snesCanvas_, *rom_, v, s);
      if (pauseVisible_) ui::drawSnesPause(snesCanvas_, *rom_, pauseYes_, nowSec);
    }
    if (menu) {
      snesMenu_.draw(snesCanvas_, snesLayer_.originX(), snesLayer_.originY(), *rom_, snesMenuState(), nowSec);
      scene_.hidePlayer = snesMenu_.showsTrack();
    }
    snesLayer_.present(snesCanvas_, ImGui::GetBackgroundDrawList(), ImGui::GetIO().DisplayFramebufferScale.x);
    if (giveUpSince_ >= 0)  // black after 30 PAL frames
      ImGui::GetBackgroundDrawList()->AddRectFilled(
          {0, 0}, viewport, IM_COL32(0, 0, 0, int(255 * std::clamp((nowSec - giveUpSince_) / 0.6, 0.0, 1.0))));
  }
  if (romOverlay_) {
    ImGui::SetNextWindowPos({0, 0});
    ImGui::SetNextWindowSize(viewport);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
    ImGui::Begin("##overlay", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNav);
    ui::drawRomOverlay(viewport, romStatus_, actions_);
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
    if (opt_.autoplay >= 0) {
      const int32_t track = std::clamp(opt_.autoplay, 0, lastCourse());
      selectedMode_ = opt_.practice ? GameMode::practice : GameMode::grand_prix;
      selectedLeague_ = track / 5;
      selectedTrackIndex_ = track;
      startRace(track, true);
    }
  }

  const auto receiveRom = [this](const std::string& path, bool load) {
    if (load) loadRomFile(path);
#ifdef __EMSCRIPTEN__
    // SDL keeps a copy per drop or selection in MEMFS, even for rejected files. The parser owns its bytes now.
    const auto dir = std::filesystem::path(path).parent_path();
    if (dir.parent_path() == "/tmp/filedrop" || dir.parent_path() == "/tmp/filedialog") {
      std::error_code ec;
      std::filesystem::remove(path, ec);
      std::filesystem::remove(dir, ec);
    }
#endif
  };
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
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN: handlePad(e.gbutton); break;
        case SDL_EVENT_DROP_FILE: receiveRom(e.drop.data, romOverlay_ || inMenu_); break;
        default: break;
      }
    }
    if (const std::optional<std::string> path = romDialog_->take()) receiveRom(*path, true);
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
      if (frameIndex_ == 400) togglePause();  // the race starts at frame 394
      ui::SnesMenuInput yes, start;
      yes.left = start.confirm = true;
      if (frameIndex_ == 425) pauseInput(yes);
      if (frameIndex_ == 430) pauseInput(start);  // the results show from frame 470, then the retry
    }

    resize();
    const double nowMs = capture() ? frameIndex_ * 1000.0 / 60 : (SDL_GetTicksNS() - startNs) / 1e6;
    frameLoop(nowMs);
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
    } else if (opt_.pause && !pauseVisible_) {
      SDL_Log("fnero: FAILED: --pause needs a race past its green light on the last frames");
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
  SDL_Log("fnero: audio output RMS %.4f", audio_.outputRms());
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
  const bool initialized = SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD);
  if (!initialized) SDL_Log("SDL_Init: %s", SDL_GetError());
  int rc = 1;
  {
    fnero::gfx::Device dev;
    const bool ready = initialized && dev.init("F-NERO \u2014 F-Zero SNES 3D Voxel Edition", 1280, 720);
#ifdef __EMSCRIPTEN__
    // navigator.gpu can exist without a usable adapter. Asyncify may have yielded while SDL checked.
    EM_ASM({ Module['onVideoInit']?.(!!$0); }, ready);
#endif
    if (ready) {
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
