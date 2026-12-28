#include "game/rom_source.h"

namespace fnero {

namespace {
std::string fileNameOf(const std::string& path) {
  const size_t slash = path.find_last_of("/\\");
  return slash == std::string::npos ? path : path.substr(slash + 1);
}
}  // namespace

std::vector<RomCandidate> romCandidates(const std::string& cliPath, const char* env, const std::string& basePath,
                                        const std::string& buildDefault) {
  std::vector<RomCandidate> out;
  if (!cliPath.empty()) out.push_back({cliPath, fileNameOf(cliPath), true});
  if (env && *env) out.push_back({env, fileNameOf(env), true});
  out.push_back({BUNDLED_ROM, "EUROPE PAL", false});
  if (!basePath.empty()) out.push_back({basePath + BUNDLED_ROM, "EUROPE PAL", false});
  if (!buildDefault.empty()) out.push_back({buildDefault, "EUROPE PAL", false});
  return out;
}

void* RomDialogInbox::makeToken(const std::shared_ptr<RomDialogInbox>& inbox) {
  return new std::weak_ptr<RomDialogInbox>(inbox);
}

void RomDialogInbox::callback(void* token, const char* const* files, int) {
  // SDL calls this exactly once per dialog (selection, cancellation or error), possibly after
  // the game has shut down: the token is always freed here, the inbox only used if still alive.
  const std::unique_ptr<std::weak_ptr<RomDialogInbox>> owned(static_cast<std::weak_ptr<RomDialogInbox>*>(token));
  if (!files || !files[0]) return;  // error or cancelled
  const std::shared_ptr<RomDialogInbox> inbox = owned->lock();
  if (!inbox) return;
  std::lock_guard<std::mutex> lock(inbox->mutex_);
  if (!inbox->closed_) inbox->path_ = files[0];
}

std::optional<std::string> RomDialogInbox::take() {
  std::lock_guard<std::mutex> lock(mutex_);
  std::optional<std::string> path;
  path.swap(path_);
  return path;
}

void RomDialogInbox::close() {
  std::lock_guard<std::mutex> lock(mutex_);
  closed_ = true;
  path_.reset();
}

}  // namespace fnero
