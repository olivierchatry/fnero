// Organic domain-warped fog banks anchored in the world and drifting with the venue wind. Shared by the
// fluid simulation (fog_common.glsl) and the march, which continues the same banks beyond the grid.
// The includer provides vnoise() and uWindOffset.
float ambientFog(vec2 p) {
  vec2 s = p - uWindOffset; // integrated drift, so wind changes never make the banks jump
  vec2 q = s * 0.036;
  vec2 warp = vec2(vnoise(q + vec2(1.7, 9.2)), vnoise(q + vec2(8.3, 2.8)));
  float n = vnoise(q * 1.35 + warp * 1.45) * 0.55
          + vnoise(q * 2.9 - warp * 1.05 + vec2(4.1, 2.7)) * 0.30
          + vnoise(q * 6.2 + vec2(9.4, 5.2)) * 0.15;
  return clamp(smoothstep(0.24, 0.80, n) * 0.96 + 0.14, 0.14, 1.1);
}
