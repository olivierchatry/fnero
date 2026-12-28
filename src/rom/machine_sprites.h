#pragma once
// Port of src/rom/machineSprites.ts.
#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace fnero {

// Largest OBJ layout ($00:FB65) is six 16x16 objects. The cartridge stores
// only one side of the turn, and mirrors the half-width end views ($00:FC8A).
inline constexpr int FRAME_WIDTH = 48;
inline constexpr int FRAME_HEIGHT = 32;
inline constexpr int REAR = 0, SIDE = 8, FRONT = 12;

// Top-left origin, row-major SNES palette indices. Only index 0 is transparent.
using SpriteFrame = std::array<uint8_t, FRAME_WIDTH * FRAME_HEIGHT>;

// Returns the 13 views REAR..FRONT of machine 0..3.
std::vector<SpriteFrame> decodeMachineSprites(std::span<const uint8_t> rom, int machine);

}  // namespace fnero
