// C++ only (final review): ROM lookup order (gemini 8) and the file dialog inbox (codex 7).
#include <doctest/doctest.h>

#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "game/rom_source.h"

using namespace fnero;

TEST_CASE("looks for the ROM: argument, FNERO_ROM, ./rom, next to the executable, build default") {
  const std::vector<RomCandidate> all = romCandidates("/x/my.sfc", "/env/e.smc", "/app/bin/", "/src/public/rom/d.sfc");
  REQUIRE(all.size() == 5);
  CHECK(all[0].path == "/x/my.sfc");
  CHECK(all[0].label == "my.sfc");
  CHECK(all[0].explicitChoice);
  CHECK(all[1].path == "/env/e.smc");
  CHECK(all[1].explicitChoice);
  CHECK(all[2].path == "rom/F-Zero (Europe).sfc");
  CHECK_FALSE(all[2].explicitChoice);
  CHECK(all[3].path == "/app/bin/rom/F-Zero (Europe).sfc");
  CHECK(all[4].path == "/src/public/rom/d.sfc");
  CHECK(all[4].label == "EUROPE PAL");

  const std::vector<RomCandidate> none = romCandidates("", nullptr, "", "");
  REQUIRE(none.size() == 1);
  CHECK(none[0].path == "rom/F-Zero (Europe).sfc");
  CHECK(romCandidates("", "", "/b/", "").size() == 2);  // an empty FNERO_ROM is ignored
}

TEST_CASE("looks for the ROMs to switch between: every folder once, by name") {
  namespace fs = std::filesystem;
  CHECK(romFolders("/app/", "/src/rom/d.sfc") == std::vector<std::string>{"rom", "/app/rom", "/src/rom"});
  const fs::path dir = fs::temp_directory_path() / "fnero_roms_test";
  fs::remove_all(dir);
  fs::create_directories(dir / "folder.sfc");
  for (const char* name : {"b.smc", "a.sfc", "C.SFC", "notes.txt"}) std::ofstream(dir / name) << "x";
  std::vector<std::string> names;
  for (const std::string& path : romFiles({dir.string(), (dir / "missing").string(), (dir / ".").string()})) {
    CHECK(fs::path(path).is_absolute());
    names.push_back(fs::path(path).filename().string());
  }
  CHECK(names == std::vector<std::string>{"C.SFC", "a.sfc", "b.smc"});
  fs::remove_all(dir);
}

TEST_CASE("the file dialog answer reaches a live inbox and is dropped after teardown") {
  const char* files[] = {"/roms/F-Zero.sfc", nullptr};
  {
    auto inbox = std::make_shared<RomDialogInbox>();
    RomDialogInbox::callback(RomDialogInbox::makeToken(inbox), files, 0);
    CHECK(inbox->take() == std::optional<std::string>("/roms/F-Zero.sfc"));
    CHECK_FALSE(inbox->take());
    // Cancellation and error both release the token without an answer.
    const char* cancelled[] = {nullptr};
    RomDialogInbox::callback(RomDialogInbox::makeToken(inbox), cancelled, 0);
    RomDialogInbox::callback(RomDialogInbox::makeToken(inbox), nullptr, 0);
    CHECK_FALSE(inbox->take());
  }
  {
    // Completion after the game shut down: the inbox is gone, the token is still freed.
    void* token = nullptr;
    {
      auto inbox = std::make_shared<RomDialogInbox>();
      token = RomDialogInbox::makeToken(inbox);
      inbox->close();
    }
    RomDialogInbox::callback(token, files, 0);
  }
#ifndef __EMSCRIPTEN__  // The browser build has no threads.
  {
    // Completion on another thread, racing with teardown (run under ASan / TSan to see it).
    auto inbox = std::make_shared<RomDialogInbox>();
    void* token = RomDialogInbox::makeToken(inbox);
    std::thread dialog([token, &files] { RomDialogInbox::callback(token, files, 0); });
    inbox->close();
    inbox.reset();
    dialog.join();
  }
#endif
}
