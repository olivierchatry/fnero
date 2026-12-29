#pragma once
// C++ only (final review): where the game looks for the ROM, and the inbox that carries a file
// dialog's answer back to the main thread. Pure logic, no window, so the doctests drive it.
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace fnero {

/** The ROM file shipped next to the game: `rom/F-Zero (Europe).sfc`. */
inline constexpr const char* BUNDLED_ROM = "rom/F-Zero (Europe).sfc";

struct RomCandidate {
  std::string path;
  std::string label;  // menu badge: the file name, or "EUROPE PAL" for the bundled ROM
  bool explicitChoice;  // named by the user: a missing file is an error, not a reason to look further
};

/**
 * The ROM lookup order: the command-line argument, then env FNERO_ROM, then
 * `rom/F-Zero (Europe).sfc` in the current directory, then the same next to the executable
 * (`basePath`, SDL_GetBasePath(), with its trailing separator), then the build-time default
 * (FNERO_DEFAULT_ROM). The caller loads the first one that exists (an explicit choice is loaded
 * or reported even when missing) and shows the drop-file overlay when none does.
 */
std::vector<RomCandidate> romCandidates(const std::string& cliPath, const char* env, const std::string& basePath,
                                        const std::string& buildDefault);

/** The folders those lookups search for the bundled ROM. */
std::vector<std::string> romFolders(const std::string& basePath, const std::string& buildDefault);

/** Every .sfc / .smc file in `folders`, sorted by name, as absolute paths. Missing folders are skipped. */
std::vector<std::string> romFiles(const std::vector<std::string>& folders);

/** Mailbox for SDL_ShowOpenFileDialog, whose callback may run on another thread, at any time. */
class RomDialogInbox {
 public:
  /** The dialog's userdata: owns a weak reference, released by the callback (call it exactly once). */
  static void* makeToken(const std::shared_ptr<RomDialogInbox>& inbox);
  /** SDL_DialogFileCallback. Ignores the answer once the inbox is gone or closed. */
  static void callback(void* token, const char* const* files, int filter);

  std::optional<std::string> take();  // main thread
  void close();                       // no more answers (teardown)

 private:
  std::mutex mutex_;
  std::optional<std::string> path_;
  bool closed_ = false;
};

}  // namespace fnero
