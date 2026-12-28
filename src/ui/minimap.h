#pragma once
// Port of src/ui/minimap.ts. The canvas 2D drawing becomes ImGui draw-list rectangles and circles at
// the canvas's CSS-pixel coordinates (origin = the canvas's top-left on screen).
#include <imgui.h>

#include <vector>

#include "engine/fzero_race.h"
#include "rom/fzero_rom_parser.h"

namespace fnero::ui {

/** One canvas fillRect of the cached base layer. */
struct MapRect {
  float x, y, w, h;
  ImU32 color;
};

/**
 * Renders a crisp real-time 2D minimap directly from the decoded SNES ROM track tilemap,
 * with live blips for the player, hero rivals, and traffic hovercars.
 */
class TrackMinimap {
 public:
  TrackMinimap(float width, float height) : width_(width), height_(height) {}
  void setTrack(const DecodedTrack& track);
  void render(ImDrawList* dl, ImVec2 origin, const RaceSession& session) const;

 private:
  float width_, height_;
  std::vector<MapRect> base_;  // the offscreen baseCanvas
  int32_t minTx_ = 0, minTy_ = 0;
  double scale_ = 1, offX_ = 0, offY_ = 0;
};

/** Static helper to draw a compact track silhouette thumbnail inside the track selection UI. */
std::vector<MapRect> trackThumbnail(const DecodedTrack& track, float width, float height);
void drawRects(ImDrawList* dl, ImVec2 origin, const std::vector<MapRect>& rects);

}  // namespace fnero::ui
