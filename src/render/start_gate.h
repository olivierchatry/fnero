#pragma once
// The start: a raked portal over the road, its four LED signals and the chequered line on the deck.
//
// - buildStartGate (pure CPU) adds its meshes to the track and returns the materials to animate. The
//   feet stand on the line; the crossbar leans about nine units past it, so the whole portal and its
//   signals are in view from the grid.
// - updateStartGate follows the countdown: one more lamp per beat (red, red, amber, then four greens),
//   each beat flashing and dying down. It reads the race and never writes it.
// - lightsOn() gives the lit lamps for the lights they throw on the road, the machines and the haze.
#include <array>
#include <glm/glm.hpp>
#include <memory>
#include <vector>

#include "gfx/material.h"
#include "gfx/mesh.h"
#include "gfx/pass.h"
#include "gfx/pipeline.h"
#include "rom/fzero_rom_parser.h"

namespace fnero {

struct BuiltVoxelTrack;
struct RaceSession;

struct StartGate {
  struct Lamp {
    std::array<std::shared_ptr<gfx::StandardMaterial>, 3> leds;  // the hot middle, the ring round it, the rest
    std::shared_ptr<gfx::StandardMaterial> plate, hood;          // the glow behind them and under the visor
    glm::vec3 pos{0.0f};  // centre of its face
  };
  std::array<Lamp, 4> lamps;
  std::shared_ptr<gfx::StandardMaterial> neon, line;  // the portal's seams, the strips along the line

  int phase = -1;     // RaceSession::countdownPhase at the last update
  double since = 0;   // seconds since it changed
  int lit = 0;        // lamps on, from the left
  glm::vec3 color{0.0f};
  float level = 0;    // 1 = steady

  std::vector<glm::vec3> lightsOn() const;
};

StartGate buildStartGate(const DecodedTrack& track, BuiltVoxelTrack& built);
void updateStartGate(StartGate& gate, const RaceSession& session, double dt);

/** The lit signals' streaks on the wet road, drawn with the transparent scene. */
class StartGateMirror {
 public:
  StartGateMirror(gfx::Device& dev, const gfx::RenderTarget& target);
  void draw(gfx::Pass& pass, const StartGate& gate) const;

 private:
  gfx::Pipeline pipeline_;
  gfx::Mesh quad_;
};

}  // namespace fnero
