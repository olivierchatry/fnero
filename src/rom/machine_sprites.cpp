#include "rom/machine_sprites.h"

#include <stdexcept>

namespace fnero {

std::vector<SpriteFrame> decodeMachineSprites(std::span<const uint8_t> rom, int machine) {
  // The 13 full-size entries at $02:FDCB occupy $8000..$A3FF in banks $08..$0B.
  // Each half-frame is $180 bytes. All four machines use the same layout.
  // C++ only (ROM hardening): the 13 frames span $8000..$A3FF of the machine's bank.
  if (machine < 0 || machine > 3 || rom.size() < static_cast<size_t>(8 + machine) * 0x8000 + 0x2400)
    throw std::runtime_error("decodeMachineSprites: ROM too small or invalid machine");
  int base = (8 + machine) * 0x8000;
  std::vector<SpriteFrame> views;
  for (int view = REAR; view <= FRONT; view++) {
    const bool mirror = view == REAR || view == FRONT;
    const int columns = mirror ? 3 : 6;
    SpriteFrame pixels{};
    for (int y = 0; y < FRAME_HEIGHT; y++) {
      // DMA fills the two VRAM tile rows separately, so the four strips
      // in the source are ordered 0, 2, 1, 3.
      const int strip = (y >> 4) + ((y >> 3) & 1) * 2;
      for (int column = 0; column < columns; column++) {
        const int row = base + (strip * columns + column) * 32 + (y & 7) * 2;
        const int lo = rom[row], hi = rom[row + 1], lo2 = rom[row + 16], hi2 = rom[row + 17];
        for (int bit = 7; bit >= 0; bit--) {
          const int x = column * 8 + 7 - bit;
          const int color = ((lo >> bit) & 1) | ((hi >> bit) & 1) << 1 |
                            ((lo2 >> bit) & 1) << 2 | ((hi2 >> bit) & 1) << 3;
          pixels[y * FRAME_WIDTH + x] = static_cast<uint8_t>(color);
          if (mirror) pixels[y * FRAME_WIDTH + FRAME_WIDTH - 1 - x] = static_cast<uint8_t>(color);
        }
      }
    }
    views.push_back(pixels);
    base += columns * 4 * 32;
  }
  return views;
}

}  // namespace fnero
