#pragma once
// Cartridge 2D graphics for the SNES-style menus and HUD: tiles and BGR555 palettes read straight
// from the loaded ROM, composed on a CPU canvas at the console's resolution and drawn pixel-exact.
//
// Contract:
// - Offsets are positions in the headerless ROM (FZeroRomData::rawRom). Reads past the end yield
//   transparent pixels / black colours, never a crash (a bad ROM draws garbage, not UB).
// - SnesCanvas is RGBA8, row-major, top-left origin. Palette index 0 is transparent.
// - SnesLayer::present() uploads the canvas, scales it by an integer factor with nearest filtering
//   on the GPU and adds it to an ImGui draw list, so each console pixel is an exact square. Call it
//   between imguiNewFrame() and renderImGui(), outside any open gfx::Pass.
#include <imgui.h>

#include <array>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

#include "gfx/device.h"
#include "gfx/resources.h"

namespace fnero::ui {

using SnesPalette = std::array<uint32_t, 16>;  // RGBA8 (R in the low byte), [0] is transparent

uint32_t snesColor(uint16_t bgr555);
// 16 BGR555 colours at `offset`.
SnesPalette romPalette(std::span<const uint8_t> rom, size_t offset);

enum class TileFormat { bpp2 = 16, bpp3 = 24, bpp4 = 32 };  // bytes per 8x8 tile
// 3bpp: planes 0/1 interleaved like 2bpp, then 8 bytes of plane 2 (the cartridge's menu sheets).
using Tile = std::array<uint8_t, 64>;
Tile decodeTile(std::span<const uint8_t> rom, size_t offset, TileFormat format);

class SnesCanvas {
 public:
  void resize(int width, int height);
  void clear(uint32_t rgba = 0);
  void fill(int x, int y, int w, int h, uint32_t rgba);
  void pixel(int x, int y, uint32_t rgba) {
    if (x >= 0 && y >= 0 && x < width_ && y < height_) px_[size_t(y) * size_t(width_) + size_t(x)] = rgba;
  }
  void tile(int x, int y, const Tile& t, const SnesPalette& pal, bool hflip = false, bool vflip = false);
  // A tile straight from the ROM.
  void romTile(int x, int y, std::span<const uint8_t> rom, size_t offset, TileFormat f, const SnesPalette& pal,
               bool hflip = false, bool vflip = false) {
    tile(x, y, decodeTile(rom, offset, f), pal, hflip, vflip);
  }
  int width() const { return width_; }
  int height() const { return height_; }
  const uint32_t* data() const { return px_.data(); }

 private:
  int width_ = 0, height_ = 0;
  std::vector<uint32_t> px_;
};

class SnesLayer {
 public:
  explicit SnesLayer(gfx::Device& dev) : dev_(dev) {}
  // Sizes `canvas` for a framebuffer of fbW x fbH pixels: the largest integer scale that shows a
  // whole 256x224 screen, and enough console pixels to cover the window at that scale.
  void layout(SnesCanvas& canvas, int fbW, int fbH);
  int scale() const { return scale_; }
  // Origin of the centred 256x224 screen in canvas pixels.
  int originX() const { return ox_; }
  int originY() const { return oy_; }
  void present(const SnesCanvas& canvas, ImDrawList* dl, float framebufferScale);

 private:
  gfx::Device& dev_;
  gfx::Texture small_, big_;
  int scale_ = 1, ox_ = 0, oy_ = 0;
};

}  // namespace fnero::ui
