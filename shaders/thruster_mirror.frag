#version 450
#extension GL_GOOGLE_include_directive : require
// MIRROR_FRAG of src/render/thrusters.ts.
#include "thrusters.glsl"
CAMERA_BLOCK(FRAG_UBO);

layout(location = 0) in vec3 vWorld;
layout(location = 0) out vec4 outColor;

void main() {
  vec3 rd = normalize(vWorld - cameraPosition);
  float cosV = max(-rd.y, 0.0);
  rd.y = -rd.y;
  float m = max(1.0 - cosV, 0.0);
  float fresnel = 0.12 + 0.88 * m * m * m * m * m;
  vec3 side = normalize(vec3(-rd.z, 0.0, rd.x) + 1e-6); // never zero, even looking straight down
  vec3 sum = vec3(0.0);
  for (int i = 0; i < uJets; i++) {
    vec3 w = uNozzle[i].xyz - vWorld;
    float r = uNozzle[i].w;
    // Closest approach of the reflected ray to the flame axis.
    float b = dot(rd, uAxis), d1 = dot(rd, w), d2 = dot(uAxis, w);
    float s = clamp((b * d1 - d2) / max(1.0 - b * b, 1e-3), 0.0, uReach);
    float t = max(d1 + s * b, 0.0);
    vec3 gap = w + uAxis * s - rd * t;
    float k = s / uReach;
    float flame = r * mix(1.0, 0.3, k);
    // Roughness smears the image along the view and hardly at all sideways: streaks, not blobs.
    float across = dot(gap, side), along = max(dot(gap, gap) - across * across, 0.0);
    float wide = flame * 0.7 + 0.02 * t, tall = flame + 0.16 * t;
    float g = exp(-across * across / (wide * wide) - along / (tall * tall)) * flame / tall;
    float fade = 1.0 - k;
    // Fades with height: a semi-gloss road only holds a clear image of what is close to it.
    g *= exp(-0.35 * max(w.y, 0.0));
    sum += (mix(uTint, uTint * uTint, sqrt(k)) * fade * fade * 3.0 + mix(uTint, vec3(1.0), 0.4) * exp(-k * 8.0) * 1.5) * g;
  }
  outColor = glow(sum * fresnel * uPower * 2.2, 0.9);
}
