// C++ only (codex final review, finding 10): the capture helpers report failures instead of
// passing an empty or partial image. The GPU paths are covered by the scripted capture with
// FNERO_FAULT_DOWNLOAD=1, which must exit non-zero.
#include <doctest/doctest.h>

#include <cstdint>
#include <filesystem>
#include <vector>

#include "gfx/capture.h"

using namespace fnero;

TEST_CASE("writePng and checkHalfFloat report failures") {
  const std::vector<uint8_t> pixel{1, 2, 3, 255};
  CHECK_FALSE(gfx::writePng("/nonexistent-dir/fnero/out.png", 1, 1, pixel.data()));
  CHECK_FALSE(gfx::writePng((std::filesystem::temp_directory_path() / "fnero_null.png").string(), 1, 1, nullptr));
  const std::filesystem::path ok = std::filesystem::temp_directory_path() / "fnero_capture_test.png";
  CHECK(gfx::writePng(ok.string(), 1, 1, pixel.data()));
  CHECK(std::filesystem::file_size(ok) > 8);
  std::filesystem::remove(ok);
  // An empty readback is zero values, which the capture treats as "not checked", not "clean".
  CHECK(gfx::checkHalfFloat({}).values == 0);
  const std::vector<uint8_t> nan{0x01, 0x7e, 0x00, 0x3c};  // NaN, 1.0
  const gfx::HalfFloatStats st = gfx::checkHalfFloat(nan);
  CHECK(st.values == 2);
  CHECK(st.nan == 1);
}
