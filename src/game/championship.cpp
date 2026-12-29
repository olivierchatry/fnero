#include "game/championship.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace fnero {

namespace {
// Write a sibling temp file and rename it over the original, so a failed or interrupted write
// keeps the previous records (like a failed localStorage.setItem).
bool replaceFile(const std::string& path, const std::string& content) {
  const std::string tmp = path + ".tmp";
  bool ok = false;
  {
    std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
    out << content;
    out.flush();
    ok = out.good();
    out.close();
    ok = ok && !out.fail();
  }
  std::error_code ec;
  if (ok) std::filesystem::rename(tmp, path, ec);
  if (!ok || ec) {
    std::fprintf(stderr, "fnero: could not save %s (%s)\n", path.c_str(), ec ? ec.message().c_str() : "write failed");
    std::error_code ignored;
    if (!std::filesystem::is_directory(tmp, ignored)) std::filesystem::remove(tmp, ignored);
    return false;
  }
  return true;
}
}  // namespace

std::string formatTime(std::optional<double> sec) {
  if (!sec || !std::isfinite(*sec)) return "--'--\"--";
  const double total = std::floor(*sec * 100 + 1e-6);  // the clock adds up steps that binary cannot hold exactly
  const double mins = std::floor(total / 6000);
  const double secs = std::floor(std::fmod(total, 6000) / 100);
  const double cs = std::fmod(total, 100);
  char buf[64];
  std::snprintf(buf, sizeof buf, "%.0f'%02.0f\"%02.0f", mins, secs, cs);
  return buf;
}

const char* ordinalSuffix(int32_t n) {
  if (n % 100 >= 11 && n % 100 <= 13) return "TH";
  if (n % 10 == 1) return "ST";
  if (n % 10 == 2) return "ND";
  if (n % 10 == 3) return "RD";
  return "TH";
}

std::string jsToFixed(double x, int digits) {
  if (!std::isfinite(x)) return std::isnan(x) ? "NaN" : x > 0 ? "Infinity" : "-Infinity";
  const bool negative = x < 0;
  // The exact decimal expansion (far more digits than a double distinguishes), then round half up
  // on the magnitude, which is what "pick the larger n" means for ties in the spec.
  char buf[512];
  std::snprintf(buf, sizeof buf, "%.40f", std::abs(x));
  std::string s = buf;
  const size_t dot = s.find('.');
  const bool up = s[dot + 1 + digits] >= '5';
  s.resize(digits > 0 ? dot + 1 + digits : dot);
  if (up) {
    int i = int(s.size()) - 1;
    for (; i >= 0; i--) {
      if (s[i] == '.') continue;
      if (s[i] == '9') {
        s[i] = '0';
      } else {
        s[i]++;
        break;
      }
    }
    if (i < 0) s.insert(s.begin(), '1');
  }
  return (negative ? "-" : "") + s;  // spec: x < 0 -> "-" + toFixed(-x), so -0.0001 gives "-0.000"
}

const char* leagueName(League league) {
  switch (league) {
    case League::KNIGHT: return "KNIGHT";
    case League::QUEEN: return "QUEEN";
    case League::KING: return "KING";
    case League::ACE: return "ACE";
  }
  return "";
}

BestLapStore::BestLapStore(std::string path) : path_(std::move(path)) { read(); }

std::string BestLapStore::key(int32_t trackIdx) { return "fnero_best_lap_t" + std::to_string(trackIdx); }

void BestLapStore::read() {
  entries_.clear();
  if (path_.empty()) return;
  std::ifstream in(path_);
  std::string line;
  while (std::getline(in, line)) {
    const size_t eq = line.find('=');
    if (eq == std::string::npos) continue;
    entries_[line.substr(0, eq)] = line.substr(eq + 1);
  }
}

bool BestLapStore::write() const {
  if (path_.empty()) return true;
  std::string text;
  for (const auto& [k, v] : entries_) text += k + '=' + v + '\n';
  return replaceFile(path_, text);
}

std::optional<double> BestLapStore::load(int32_t trackIdx) const {
  const auto it = entries_.find(key(trackIdx));
  if (it == entries_.end() || it->second.empty()) return std::nullopt;  // if (!raw) return null
  char* end = nullptr;
  const double val = std::strtod(it->second.c_str(), &end);  // parseFloat (no number -> NaN)
  if (end == it->second.c_str()) return std::nullopt;
  return std::isfinite(val) ? std::optional<double>(val) : std::nullopt;
}

void BestLapStore::saveIfFaster(int32_t trackIdx, std::optional<double> lapSec) {
  if (!lapSec) return;
  const std::optional<double> prev = load(trackIdx);
  if (!prev || *lapSec < *prev) {
    const std::map<std::string, std::string> before = entries_;
    entries_[key(trackIdx)] = jsToFixed(*lapSec, 3);
    if (!write()) entries_ = before;  // setItem threw: storage keeps the old value
  }
}

std::optional<GhostRun> loadGhost(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  std::vector<uint8_t> bytes(4 + 0xfefc);  // the most the cartridge has room for
  in.read(reinterpret_cast<char*>(bytes.data()), std::streamsize(bytes.size()));
  bytes.resize(size_t(in.gcount()));
  if (bytes.size() < 12) return std::nullopt;
  try {
    return readGhostRun(std::span(bytes).subspan(4), std::span(bytes).first(4));
  } catch (const std::exception& err) {
    std::fprintf(stderr, "fnero: ignored %s (%s)\n", path.c_str(), err.what());
    return std::nullopt;
  }
}

bool saveGhost(const std::string& path, const GhostRun& run) {
  const int cs = int(run.timeSec * 100 + 1e-6);
  std::string bytes;
  for (const int v : {cs / 6000, cs / 100 % 60, cs % 100}) bytes += char(v / 10 << 4 | v % 10);
  bytes += char(run.machine);
  for (const GhostRun::Record& r : run.records)
    for (const uint16_t v : {r.x, r.y, r.heading, r.sprite}) bytes += char(v & 255), bytes += char(v >> 8);
  return replaceFile(path, bytes);
}

RaceResultView buildRaceResult(const RacerState& p, GameMode mode, const TrackMetadata& track,
                               const std::vector<TrackMetadata>& trackList, const std::string& machineName,
                               int32_t selectedLeague, GrandPrixState& gp) {
  RaceResultView v;
  const bool isGp = mode == GameMode::grand_prix;
  const bool qualified = !p.exploded && !p.rankedOut && (!isGp || p.rank <= 3);
  const std::string rank = std::to_string(p.rank);

  if (p.exploded) {
    v.kicker = p.fellOut ? "OUT OF BOUNDS" : "MACHINE DESTROYED";
    v.title = "CRASH OUT!";
    v.titleColor = 0xff3855;
    if (isGp) gp.spareMachines = std::max(0, gp.spareMachines - 1);
  } else if (p.rankedOut) {
    v.kicker = "GRAND PRIX CUTOFF MISSED";
    v.title = "RANKED OUT (" + rank + ordinalSuffix(p.rank) + ")";
    v.titleColor = 0xff8833;
    if (isGp) gp.spareMachines = std::max(0, gp.spareMachines - 1);
  } else {
    v.kicker = track.name;
    v.title = rank + ordinalSuffix(p.rank) + " PLACE!";
    v.titleColor = p.rank == 1 ? 0xffd43b : 0x22e6ff;
    if (isGp && qualified) gp.score += p.rank == 1 ? 1000 : p.rank == 2 ? 700 : 500;
  }

  v.summaryLines.push_back("MACHINE: <b>" + machineName + "</b>");
  v.summaryLines.push_back("TOTAL TIME: <b>" + formatTime(p.raceTime) + "</b> \u2022 BEST LAP: <b>" +
                           formatTime(p.bestLapTime) + "</b>");
  if (isGp) {
    v.summaryLines.push_back("LEAGUE: <b>" + std::string(leagueName(track.league)) + "</b> (" +
                             std::to_string(gp.raceOffset + 1) + "/5) \u2022 SCORE: <b>" + std::to_string(gp.score) +
                             "</b> \u2022 SPARES: <b>" + std::to_string(gp.spareMachines) + "</b>");
  }
  for (size_t i = 0; i < 5; i++)
    if (i < p.lapTimes.size()) v.splits[i] = p.lapTimes[i];

  if (isGp && qualified && gp.raceOffset < 4) {
    v.primaryLabel = "NEXT: " + trackList[size_t(selectedLeague * 5 + gp.raceOffset + 1)].name;
    v.primaryVisible = true;
  } else if (isGp && qualified && gp.raceOffset == 4) {
    v.title = std::string(leagueName(track.league)) + " CHAMPION!";
    v.primaryVisible = false;
  } else if (isGp && !qualified && gp.spareMachines > 0) {
    v.primaryLabel = "USE SPARE (\u00d7" + std::to_string(gp.spareMachines) + ")";
    v.primaryVisible = true;
  } else {
    v.primaryVisible = false;
  }
  return v;
}

int32_t resultPrimaryTrack(const RacerState& p, GameMode selectedMode, int32_t currentTrack, int32_t selectedLeague,
                           GrandPrixState& gp) {
  const bool qualified = !p.exploded && !p.rankedOut && p.rank <= 3;
  if (selectedMode == GameMode::grand_prix && qualified && gp.raceOffset < 4) {
    gp.raceOffset++;
    return selectedLeague * 5 + gp.raceOffset;
  }
  return currentTrack;
}

}  // namespace fnero
