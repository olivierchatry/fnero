#include "ui/minimap.h"

#include <algorithm>
#include <cmath>

#include "ui/theme.h"

namespace fnero::ui {

void TrackMinimap::setTrack(const DecodedTrack& track) {
  const double w = width_, h = height_;
  base_.clear();

  const auto [minTx, maxTx, minTy, maxTy] = track.bounds;
  const double spanX = std::max(1, maxTx - minTx + 1);
  const double spanY = std::max(1, maxTy - minTy + 1);

  const double pad = 10;
  scale_ = std::min((w - pad * 2) / spanX, (h - pad * 2) / spanY);
  minTx_ = minTx;
  minTy_ = minTy;
  offX_ = (w - spanX * scale_) * 0.5;
  offY_ = (h - spanY * scale_) * 0.5;

  // Sample track map directly from ROM tiles at step=2
  const float pxSize = float(std::max(1.4, scale_ * 2.1));
  for (int32_t ty = minTy; ty <= maxTy; ty += 2) {
    const int32_t row = ty * 1024;
    for (int32_t tx = minTx; tx <= maxTx; tx += 2) {
      const SurfaceType surf = classifyTile(track.tiles[size_t(row + tx)]);
      if (surf == SurfaceType::void_ || surf == SurfaceType::drop_void || surf == SurfaceType::rail_outer) continue;
      ImU32 fill;
      if (surf == SurfaceType::pit) fill = hex(0xff66dd);
      else if (surf == SurfaceType::dash) fill = hex(0xffee44);
      else if (surf == SurfaceType::jump) fill = hex(0xff9922);
      else if (surf == SurfaceType::slip) fill = hex(0x66ddff);
      else if (surf == SurfaceType::rail_inner) fill = hex(0x4c668a);
      else fill = hex(0xcfdcf0);

      const double mx = offX_ + (tx - minTx) * scale_;
      const double my = offY_ + (ty - minTy) * scale_;
      base_.push_back({float(mx), float(my), pxSize, pxSize, fill});
    }
  }

  // Highlight start/finish line
  const double sx = offX_ + (track.startX / 8.0 - minTx) * scale_;
  const double sy = offY_ + (track.startY / 8.0 - minTy) * scale_;
  base_.push_back({float(sx - 2), float(sy - 5), 4, 10, hex(0x00ff88)});
}

void TrackMinimap::render(ImDrawList* dl, ImVec2 origin, const RaceSession& session) const {
  drawRects(dl, origin, base_);

  // Draw AI racers first, player on top
  for (const RacerState& r : session.racers) {
    if (r.isPlayer || r.aiPending || r.exploded) continue;
    const double mx = offX_ + (r.x / 8 - minTx_) * scale_;
    const double my = offY_ + (r.y / 8 - minTy_) * scale_;
    const ImU32 fill = r.isHeroRival ? hex(0xffaa22) : rgba(255, 255, 255, 0.65f);
    const float sz = r.isHeroRival ? 3.5f : 2.2f;
    dl->AddCircleFilled({origin.x + float(mx), origin.y + float(my)}, sz, fill, 16);
  }

  const RacerState& p = *session.player;
  const ImVec2 c{origin.x + float(offX_ + (p.x / 8 - minTx_) * scale_), origin.y + float(offY_ + (p.y / 8 - minTy_) * scale_)};
  dl->AddCircleFilled(c, 4.8f, hex(0x00ffff), 20);
  dl->AddCircle(c, 4.8f, hex(0x001528), 20, 1.6f);
}

std::vector<MapRect> trackThumbnail(const DecodedTrack& track, float width, float height) {
  std::vector<MapRect> out;
  const auto [minTx, maxTx, minTy, maxTy] = track.bounds;
  const double spanX = std::max(1, maxTx - minTx + 1);
  const double spanY = std::max(1, maxTy - minTy + 1);
  const double pad = 8;
  const double scale = std::min((width - pad * 2) / spanX, (height - pad * 2) / spanY);
  const double offX = (width - spanX * scale) * 0.5;
  const double offY = (height - spanY * scale) * 0.5;

  const float pxSize = float(std::max(1.5, scale * 3.1));
  for (int32_t ty = minTy; ty <= maxTy; ty += 3) {
    const int32_t row = ty * 1024;
    for (int32_t tx = minTx; tx <= maxTx; tx += 3) {
      const SurfaceType surf = classifyTile(track.tiles[size_t(row + tx)]);
      if (surf == SurfaceType::void_ || surf == SurfaceType::drop_void || surf == SurfaceType::rail_outer ||
          surf == SurfaceType::rail_inner)
        continue;
      ImU32 fill;
      if (surf == SurfaceType::pit) fill = hex(0xff66dd);
      else if (surf == SurfaceType::dash) fill = hex(0xffee44);
      else if (surf == SurfaceType::jump) fill = hex(0xff9922);
      else if (surf == SurfaceType::slip) fill = hex(0x55ddff);
      else fill = hex(0x70e8ff);
      out.push_back({float(offX + (tx - minTx) * scale), float(offY + (ty - minTy) * scale), pxSize, pxSize, fill});
    }
  }
  return out;
}

void drawRects(ImDrawList* dl, ImVec2 origin, const std::vector<MapRect>& rects) {
  for (const MapRect& r : rects)
    dl->AddRectFilled({origin.x + r.x, origin.y + r.y}, {origin.x + r.x + r.w, origin.y + r.y + r.h}, r.color);
}

}  // namespace fnero::ui
