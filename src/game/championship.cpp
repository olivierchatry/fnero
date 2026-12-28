#include "game/championship.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace fnero {

std::string formatTime(std::optional<double> sec) {
  if (!sec || !std::isfinite(*sec)) return "--'--\"--";
  const double mins = std::floor(*sec / 60);
  const double rem = std::fmod(*sec, 60);
  const double secs = std::floor(rem);
  const double cs = std::floor((rem - secs) * 100);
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
  // Write a sibling temp file and rename it over the original, so a failed or interrupted write
  // keeps the previous records (like a failed localStorage.setItem).
  const std::string tmp = path_ + ".tmp";
  bool ok = false;
  {
    std::ofstream out(tmp, std::ios::trunc);
    for (const auto& [k, v] : entries_) out << k << '=' << v << '\n';
    out.flush();
    ok = out.good();
    out.close();
    ok = ok && !out.fail();
  }
  std::error_code ec;
  if (ok) std::filesystem::rename(tmp, path_, ec);
  if (!ok || ec) {
    std::fprintf(stderr, "fnero: could not save best laps to %s (%s)\n", path_.c_str(),
                 ec ? ec.message().c_str() : "write failed");
    std::error_code ignored;
    if (!std::filesystem::is_directory(tmp, ignored)) std::filesystem::remove(tmp, ignored);
    return false;
  }
  return true;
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
