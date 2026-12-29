// Shared header of the fluid passes (shaders/fog_*.comp): the air in a box around the player, one
// invocation per cell. Began as the flat 2D fogFluid.ts and is 3D on purpose: air that rolls off a
// wingtip turns in the vertical plane, which a sheet of fog seen from above cannot hold.
//
// The cells hang in the drifting air, not in the world: the box follows the player in whole cells and
// the wind in between, so calm fog is never resampled and never blurs. Velocities are relative to the
// wind. "Last step" textures are read uShift cells further on.
#include "common.glsl"

layout(local_size_x = 8, local_size_y = 4, local_size_z = 8) in;

#define MAX_SHIPS 8
#define MAX_BLASTS 8
struct Ship {
  vec4 pos;      // hull centre
  vec4 step;     // moved through the air since the last step, exhaust thrust 0..2.4
  vec4 right;    // hull axis, load of the right wing 0..1.5
  vec4 forward;  // hull axis, load of the left wing
  vec4 cockpit;  // half width, height, where it begins and ends (units ahead of the hull centre)
};
struct Blast {
  vec4 pos;      // centre, radius
  vec4 force;    // outward speed, heat
};

// Mirrors FogFluid::Uniforms (fog_fluid.cpp).
COMP_UBO(0) FogBlock {
  vec4 uOriginCell;  // world position of the box's low corner, cell size
  vec4 uShiftDt;     // cells the box moved since the last step, dt
  vec4 uWindBlock;   // wind (x, z), distance the wind has blown (x, z)
  vec4 uGround;      // solid map: world (x, z) of its corner, 1 / its world size
  vec4 uCounts;      // ships, blasts, time
  Ship uShips[MAX_SHIPS];
  Blast uBlasts[MAX_BLASTS];
};
#define uOrigin uOriginCell.xyz
#define uCell uOriginCell.w
#define uShift ivec3(uShiftDt.xyz)
#define uDt uShiftDt.w
#define uWind uWindBlock.xy
#define uWindOffset uWindBlock.zw

const ivec3 CELLS = ivec3(160, 20, 160);  // FOG_CELLS (fog_fluid.h)

ivec3 cellIndex() { return ivec3(gl_GlobalInvocationID); }
vec3 cellWorld(ivec3 i) { return uOrigin + (vec3(i) + 0.5) * uCell; }
bool inBox(ivec3 i) { return all(greaterThanEqual(i, ivec3(0))) && all(lessThan(i, CELLS)); }
// Cell i, or calm air outside the box.
// A macro, not a function: the WGSL build (cmake/wgsl_source.cmake) cannot pass a sampler to a function.
#define cellAt(tex, i) (inBox(i) ? texelFetch(tex, i, 0) : vec4(0.0))

float hash2(vec2 p) {
  p = fract(p * vec2(123.34, 456.21));
  p += dot(p, p + 45.32);
  return fract(p.x * p.y);
}
float vnoise(vec2 p) {
  vec2 i = floor(p), f = fract(p);
  f = f * f * (3.0 - 2.0 * f);
  return mix(
    mix(hash2(i), hash2(i + vec2(1.0, 0.0)), f.x),
    mix(hash2(i + vec2(0.0, 1.0)), hash2(i + vec2(1.0, 1.0)), f.x),
    f.y
  );
}
#include "fog_ambient.glsl"

// Did the ship's cross-section `behind` units behind its centre sweep over p during this step? Each
// cell meets it exactly once at any frame rate, so pushes are impulses and never depend on dt.
// at: p in that cross-section (right, up). age: how long ago, 0..1 step.
bool swept(Ship s, float behind, vec3 p, out vec2 at, out float age) {
  float advance = dot(s.step.xyz, s.forward.xyz);
  float ahead = dot(p - s.pos.xyz, s.forward.xyz) + behind;
  at = vec2(0.0);
  age = 0.0;
  if (ahead > 0.0 || ahead <= -advance) return false;
  age = -ahead / advance;
  vec3 d = p - (s.pos.xyz - s.step.xyz * age);
  at = vec2(dot(d, s.right.xyz), dot(d, cross(s.right.xyz, s.forward.xyz)));
  return true;
}
const float NOSE = -2.5, WING = 0.9, STERN = 3.4, TAIL = 5.0;  // cross-sections, units behind the hull centre
const vec2 TIP = vec2(2.4, 0.45);                 // wingtip in its cross-section
