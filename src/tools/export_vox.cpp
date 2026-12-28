// Port of scripts/exportMachines.ts: fnero_export_vox [--fine] [rom] [outdir]
// --fine exports the render-only double-resolution hulls (Task 12) instead of the collision ones.
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

#include "render/vox_export.h"
#include "rom/fzero_rom_parser.h"
#include "rom/machine_hulls.h"

int main(int argc, char** argv) {
  using namespace fnero;
  bool fine = false;
  std::vector<std::string> args;
  for (int i = 1; i < argc; ++i) {
    if (std::string(argv[i]) == "--fine") fine = true;
    else args.emplace_back(argv[i]);
  }
  const std::string file = args.size() > 0 ? args[0] : FNERO_DEFAULT_ROM;
  const std::filesystem::path out = args.size() > 1 ? args[1] : "exports/vox";
  try {
    std::ifstream in(file, std::ios::binary);
    if (!in) throw std::runtime_error("cannot read " + file);
    const std::vector<uint8_t> bytes(std::istreambuf_iterator<char>(in), {});
    const FZeroRomData rom = parseFZeroRom(bytes);
    std::filesystem::create_directories(out);
    for (const auto& machine : rom.machines) {
      std::string name = machine.name;
      std::transform(name.begin(), name.end(), name.begin(),
                     [](unsigned char c) { return c == ' ' ? '-' : static_cast<char>(std::tolower(c)); });
      const std::string path = (out / (name + ".vox")).lexically_normal().string();
      const auto data = encodeVox(fine ? machineHullFine(rom, 4 + machine.id) : machineHull(rom, 4 + machine.id));
      std::ofstream output(path, std::ios::binary | std::ios::trunc);
      output.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
      output.close();
      if (!output) throw std::runtime_error("cannot write " + path);
      std::puts(path.c_str());
    }
  } catch (const std::exception& error) {
    std::fprintf(stderr, "%s\n", error.what());
    return 1;
  }
}
