#include "game/championship.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>

namespace fnero {

namespace {
// Write a sibling temp file and rename it over the original, so a failed or interrupted write
// keeps the previous records.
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
  if (it == entries_.end() || it->second.empty()) return std::nullopt;
  char* end;
  const double val = std::strtod(it->second.c_str(), &end);
  const bool number = *end == 0 || *end == '\r';
  return number && val > 0 && val < 600 ? std::optional(val) : std::nullopt;  // what the clock can show
}

void BestLapStore::saveIfFaster(int32_t trackIdx, std::optional<double> lapSec) {
  if (!lapSec) return;
  const std::optional<double> prev = load(trackIdx);
  if (!prev || *lapSec < *prev) {
    char text[32];
    std::snprintf(text, sizeof text, "%.3f", *lapSec);
    const std::map<std::string, std::string> before = entries_;
    entries_[key(trackIdx)] = text;
    if (!write()) entries_ = before;
  }
}

// Minutes, seconds and hundredths in BCD.
static std::string clockBytes(double sec) {
  const int cs = int(sec * 100 + 1e-6);
  std::string bytes;
  for (const int v : {cs / 6000, cs / 100 % 60, cs % 100}) bytes += char(v / 10 << 4 | v % 10);
  return bytes;
}

std::optional<GhostRun> loadGhost(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  std::vector<uint8_t> bytes(4 + 0xfefc + 1);  // the most the cartridge has room for, and one that is too many
  in.read(reinterpret_cast<char*>(bytes.data()), std::streamsize(bytes.size()));
  bytes.resize(size_t(in.gcount()));
  if (bytes.size() < 4) return std::nullopt;
  try {
    GhostRun run = readGhostRun(std::span(bytes).subspan(4), std::span(bytes).first(4));
    const size_t n = run.records.size();
    // A record every two ticks, on a clock that counts 0.9 s in 50 or 60 of them.
    const bool sameLength = run.timeSec > n * 0.03 - 0.05 && run.timeSec < n * 0.036 + 0.05;
    const bool clock = std::string(bytes.begin(), bytes.begin() + 3) == clockBytes(run.timeSec);
    if (!n || run.timeSec <= 0 || !sameLength || !clock || 4 + n * 8 != bytes.size()) return std::nullopt;
    return run;
  } catch (const std::exception& err) {
    std::fprintf(stderr, "fnero: ignored %s (%s)\n", path.c_str(), err.what());
    return std::nullopt;
  }
}

bool saveGhost(const std::string& path, const GhostRun& run) {
  std::string bytes = clockBytes(run.timeSec) + char(run.machine);
  for (const GhostRun::Record& r : run.records)
    for (const uint16_t v : {r.x, r.y, r.heading, r.sprite}) bytes += char(v & 255), bytes += char(v >> 8);
  return replaceFile(path, bytes);
}

bool applyRaceResult(const RacerState& p, GameMode mode, GrandPrixState& gp) {
  if (mode != GameMode::grand_prix) return false;
  const bool lost = p.exploded || p.rankedOut;
  if (lost) gp.spareMachines = std::max(0, gp.spareMachines - 1);
  if (lost || p.rank > 3) return gp.spareMachines > 0;
  gp.score += p.rank == 1 ? 1000 : p.rank == 2 ? 700 : 500;
  return gp.raceOffset < 4;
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
