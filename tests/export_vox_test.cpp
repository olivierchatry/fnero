#include <doctest/doctest.h>

#include <string_view>

#include "js_digest.h"
#include "render/vox_export.h"
#include "rom/fzero_rom_parser.h"
#include "rom/machine_hulls.h"
#include "test_rom.h"

using namespace fnero;

TEST_CASE("exports the same .vox bytes as scripts/exportMachines.ts") {
  const FZeroRomData rom = parseFZeroRom(testRomBytes());
  REQUIRE(rom.machines[0].name == "BLUE FALCON");
  const auto data = encodeVox(machineHull(rom, 4 + rom.machines[0].id));
  CHECK(jsdigest::Sha256().update({reinterpret_cast<const char*>(data.data()), data.size()}).hex() ==
        "2fcf0245196e9ce2c6c20ea0bbe795cb03dcf94ea120a0621873598f3fe52a13");
}
