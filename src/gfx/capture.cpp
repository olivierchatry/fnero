#include "gfx/capture.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "gfx/device.h"

namespace fnero::gfx {

std::vector<uint8_t> downloadTexture(Device& dev, const Texture& texture) {
  const TextureDesc& d = texture.desc();
  const uint32_t size = SDL_CalculateGPUTextureFormatSize(d.format, d.width, d.height, d.depth);
  SDL_GPUTransferBufferCreateInfo info{};
  info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
  info.size = size;
  // Fault injection for the scripted-capture checks: FNERO_FAULT_DOWNLOAD=1 fails every readback.
  SDL_GPUTransferBuffer* tb =
      SDL_GetHintBoolean("FNERO_FAULT_DOWNLOAD", false) ? nullptr : SDL_CreateGPUTransferBuffer(dev.gpu, &info);
  if (!tb) {
    SDL_Log("gfx: download buffer create failed: %s", SDL_GetError());
    return {};
  }
  SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(dev.cmd());
  SDL_GPUTextureRegion region{};
  region.texture = texture.get();
  region.w = d.width;
  region.h = d.height;
  region.d = d.depth;
  SDL_GPUTextureTransferInfo dst{};
  dst.transfer_buffer = tb;
  SDL_DownloadFromGPUTexture(copy, &region, &dst);
  SDL_EndGPUCopyPass(copy);
  std::vector<uint8_t> out;
  if (dev.submitAndWait()) {
    if (const void* src = SDL_MapGPUTransferBuffer(dev.gpu, tb, false)) {
      out.assign(static_cast<const uint8_t*>(src), static_cast<const uint8_t*>(src) + size);
      SDL_UnmapGPUTransferBuffer(dev.gpu, tb);
    } else {
      SDL_Log("gfx: download map failed: %s", SDL_GetError());
    }
  }
  SDL_ReleaseGPUTransferBuffer(dev.gpu, tb);
  return out;
}

namespace {

uint32_t crc32(const uint8_t* data, size_t n, uint32_t crc = 0) {
  crc = ~crc;
  for (size_t i = 0; i < n; i++) {
    crc ^= data[i];
    for (int k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
  }
  return ~crc;
}

void put32(std::vector<uint8_t>& v, uint32_t x) {
  v.insert(v.end(), {uint8_t(x >> 24), uint8_t(x >> 16), uint8_t(x >> 8), uint8_t(x)});
}

void chunk(std::vector<uint8_t>& png, const char* type, const std::vector<uint8_t>& data) {
  put32(png, uint32_t(data.size()));
  std::vector<uint8_t> body(type, type + 4);
  body.insert(body.end(), data.begin(), data.end());
  png.insert(png.end(), body.begin(), body.end());
  put32(png, crc32(body.data(), body.size()));
}

}  // namespace

bool writePng(const std::string& path, uint32_t width, uint32_t height, const uint8_t* rgba) {
  if (!rgba) return false;
  // Raw scanlines (filter 0) wrapped in a zlib stream of stored deflate blocks.
  std::vector<uint8_t> raw;
  raw.reserve(size_t(height) * (width * 4 + 1));
  for (uint32_t y = 0; y < height; y++) {
    raw.push_back(0);
    raw.insert(raw.end(), rgba + size_t(y) * width * 4, rgba + size_t(y + 1) * width * 4);
  }
  std::vector<uint8_t> z = {0x78, 0x01};
  for (size_t pos = 0; pos < raw.size() || pos == 0;) {
    const size_t n = std::min<size_t>(65535, raw.size() - pos);
    const bool last = pos + n == raw.size();
    z.insert(z.end(), {uint8_t(last), uint8_t(n), uint8_t(n >> 8), uint8_t(~n), uint8_t(~n >> 8)});
    z.insert(z.end(), raw.begin() + pos, raw.begin() + pos + n);
    pos += n;
    if (last) break;
  }
  uint32_t a = 1, b = 0;
  for (uint8_t c : raw) {
    a = (a + c) % 65521;
    b = (b + a) % 65521;
  }
  put32(z, (b << 16) | a);

  std::vector<uint8_t> png = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
  std::vector<uint8_t> ihdr;
  put32(ihdr, width);
  put32(ihdr, height);
  ihdr.insert(ihdr.end(), {8, 6, 0, 0, 0});  // 8-bit RGBA
  chunk(png, "IHDR", ihdr);
  chunk(png, "IDAT", z);
  chunk(png, "IEND", {});
  FILE* f = std::fopen(path.c_str(), "wb");
  if (!f) return false;
  const bool written = std::fwrite(png.data(), 1, png.size(), f) == png.size();
  const bool closed = std::fclose(f) == 0;  // the final flush can fail too (disk full)
  return written && closed;
}

HalfFloatStats checkHalfFloat(const std::vector<uint8_t>& bytes) {
  HalfFloatStats s;
  for (size_t i = 0; i + 1 < bytes.size(); i += 2) {
    const uint16_t h = uint16_t(bytes[i] | bytes[i + 1] << 8);
    const uint32_t exponent = (h >> 10) & 0x1f, mantissa = h & 0x3ff;
    s.values++;
    if (exponent == 0x1f) {
      (mantissa ? s.nan : s.inf)++;
      continue;
    }
    if ((h & 0x8000) && (exponent || mantissa)) s.negative++;
    const float v = exponent ? std::ldexp(1.0f + mantissa / 1024.0f, int(exponent) - 15)
                             : std::ldexp(mantissa / 1024.0f, -14);
    s.maxValue = std::max(s.maxValue, (h & 0x8000) ? -v : v);
  }
  return s;
}

}  // namespace fnero::gfx
