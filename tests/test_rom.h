#pragma once
// Shared ROM loader for the test suites: env FNERO_ROM, else FNERO_DEFAULT_ROM.
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <vector>

inline const char* testRomPath() {
  const char* env = std::getenv("FNERO_ROM");
  return env ? env : FNERO_DEFAULT_ROM;
}

inline const std::vector<uint8_t>& testRomBytes() {
  static const std::vector<uint8_t> bytes = [] {
    std::ifstream f(testRomPath(), std::ios::binary);
    if (!f) throw std::runtime_error("ROM not found; set FNERO_ROM");
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(f), {});
  }();
  return bytes;
}
