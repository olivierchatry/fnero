#include "audio/audio_demo.h"

#include <SDL3/SDL.h>

#include <cstdint>
#include <exception>
#include <fstream>
#include <iterator>
#include <vector>

#include "audio/fzero_audio.h"

namespace fnero {

int runAudioDemo(const char* romPath, double seconds) {
  std::ifstream file(romPath, std::ios::binary);
  const std::vector<uint8_t> bytes(std::istreambuf_iterator<char>(file), {});
  int rc = 1;
  try {
    const FZeroRomData rom = parseFZeroRom(bytes);
    FZeroAudioEngine audio;
    audio.load(rom.rawRom);
    audio.unlock();
    SDL_Delay(static_cast<Uint32>(seconds * 1000 / 2));
    audio.menuSelect();
    SDL_Delay(static_cast<Uint32>(seconds * 1000 / 2));
    const double rms = audio.outputRms();
    SDL_Log("audio demo: driver=%s, output RMS=%.5f", SDL_GetCurrentAudioDriver(), rms);
    rc = rms > 0 ? 0 : 1;
  } catch (const std::exception& error) {
    SDL_Log("audio demo (%s): %s", romPath, error.what());
  }
  SDL_Quit();
  return rc;
}

}  // namespace fnero
