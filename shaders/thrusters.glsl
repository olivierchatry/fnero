// Shared by the thruster ShaderMaterials: port of COMMON in src/render/thrusters.ts.
// One uniform block carries the `live` uniforms of every thruster material plus the mirror's
// (uNozzle, uJets, uAxis, uDeck). Vertex stages see it at VERT_UBO(2), fragment stages at
// FRAG_UBO(1) (define THRUSTER_VERTEX before including this in a vertex shader).
// Mirrors fnero::ThrusterUniforms (render/thrusters.h).
#include "common.glsl"

#define MAX_JETS 4

#ifdef THRUSTER_VERTEX
#define THRUSTER_UBO VERT_UBO(2)
#else
#define THRUSTER_UBO FRAG_UBO(1)
#endif

THRUSTER_UBO ThrusterBlock {
  vec4 uNozzle[MAX_JETS];
  vec3 uAxis;
  float uTime;
  vec3 uTint;
  float uPower;
  float uBoost;
  float uReach;  // flame length, world units
  float uDeck;
  int uJets;
};

/**
 * Every glow is written premultiplied. `cover` is how much it also hides what is behind it: pure
 * addition would wash the colour out over a pale road, and the showroom canvas is transparent.
 */
vec4 glow(vec3 c, float cover) {
  return vec4(c, clamp(max(c.r, max(c.g, c.b)) * cover, 0.0, 1.0));
}
