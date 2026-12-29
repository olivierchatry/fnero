#include "ui/snes_gfx.h"

#include <algorithm>

namespace fnero::ui {

uint32_t snesColor(uint16_t c) {
  const auto ch = [](uint32_t v) { return (v << 3) | (v >> 2); };
  return ch(c & 31) | ch((c >> 5) & 31) << 8 | ch((c >> 10) & 31) << 16 | 0xff000000u;
}

SnesPalette romPalette(std::span<const uint8_t> rom, size_t offset) {
  SnesPalette p{};
  for (size_t i = 0; i < 16; i++) {
    const size_t a = offset + i * 2;
    p[i] = a + 1 < rom.size() ? snesColor(uint16_t(rom[a] | rom[a + 1] << 8)) : 0xff000000u;
  }
  return p;
}

Tile decodeTile(std::span<const uint8_t> rom, size_t offset, TileFormat format) {
  Tile t{};
  const size_t size = size_t(format);
  if (offset + size > rom.size()) return t;
  const uint8_t* d = rom.data() + offset;
  for (int y = 0; y < 8; y++) {
    uint8_t planes[4] = {d[y * 2], d[y * 2 + 1], 0, 0};
    if (format == TileFormat::bpp3) planes[2] = d[16 + y];
    if (format == TileFormat::bpp4) planes[2] = d[16 + y * 2], planes[3] = d[17 + y * 2];
    for (int x = 0; x < 8; x++) {
      const int bit = 7 - x;
      t[size_t(y * 8 + x)] = uint8_t(((planes[0] >> bit) & 1) | ((planes[1] >> bit) & 1) << 1 |
                                     ((planes[2] >> bit) & 1) << 2 | ((planes[3] >> bit) & 1) << 3);
    }
  }
  return t;
}

void SnesCanvas::resize(int width, int height) {
  width_ = std::max(1, width), height_ = std::max(1, height);
  px_.assign(size_t(width_) * size_t(height_), 0);
}

void SnesCanvas::clear(uint32_t rgba) { std::fill(px_.begin(), px_.end(), rgba); }

void SnesCanvas::fill(int x, int y, int w, int h, uint32_t rgba) {
  const int x0 = std::max(0, x), y0 = std::max(0, y), x1 = std::min(width_, x + w), y1 = std::min(height_, y + h);
  if (x0 >= x1) return;
  for (int yy = y0; yy < y1; yy++) std::fill_n(&px_[size_t(yy) * size_t(width_) + size_t(x0)], x1 - x0, rgba);
}

void SnesCanvas::tile(int x, int y, const Tile& t, const SnesPalette& pal, bool hflip, bool vflip) {
  for (int ty = 0; ty < 8; ty++)
    for (int tx = 0; tx < 8; tx++) {
      const uint8_t c = t[size_t((vflip ? 7 - ty : ty) * 8 + (hflip ? 7 - tx : tx))];
      if (c) pixel(x + tx, y + ty, pal[c]);
    }
}

void SnesLayer::layout(SnesCanvas& canvas, int fbW, int fbH) {
  scale_ = std::max(1, std::min(fbW / 256, fbH / 224));
  const int w = (fbW + scale_ - 1) / scale_, h = (fbH + scale_ - 1) / scale_;
  ox_ = (w - 256) / 2, oy_ = (h - 224) / 2;
  if (canvas.width() != w || canvas.height() != h) canvas.resize(w, h);
}

void SnesLayer::present(const SnesCanvas& canvas, ImDrawList* dl, float framebufferScale) {
  const uint32_t w = uint32_t(canvas.width()), h = uint32_t(canvas.height());
  const uint32_t bw = w * uint32_t(scale_), bh = h * uint32_t(scale_);
  if (small_.width() != w || small_.height() != h || !small_.get()) small_ = gfx::Texture(dev_, {w, h});
  if (big_.width() != bw || big_.height() != bh || !big_.get()) {
    gfx::TextureDesc d{bw, bh};
    d.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    big_ = gfx::Texture(dev_, d);
  }
  if (!small_.get() || !big_.get()) return;
  small_.upload(canvas.data());
  SDL_GPUBlitInfo blit{};
  blit.source = {small_.get(), 0, 0, 0, 0, w, h};
  blit.destination = {big_.get(), 0, 0, 0, 0, bw, bh};
  blit.load_op = SDL_GPU_LOADOP_DONT_CARE;
  blit.filter = SDL_GPU_FILTER_NEAREST;
  blit.cycle = true;  // the previous frame may still sample it
  SDL_BlitGPUTexture(dev_.cmd(), &blit);
  const float s = framebufferScale > 0 ? framebufferScale : 1;
  dl->AddImage(ImTextureRef(ImTextureID(intptr_t(big_.get()))), {0, 0}, {float(bw) / s, float(bh) / s});
}

}  // namespace fnero::ui
