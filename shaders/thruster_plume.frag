#version 450
#extension GL_GOOGLE_include_directive : require
// The flame, raymarched. It is depth tested where its light comes from: the box around it reaches well
// in front of the flame, and would paint it over whatever stands between the two.
#include "thrusters.glsl"
CAMERA_BLOCK(FRAG_UBO);

layout(location = 0) in float vLen;
layout(location = 1) in vec3 vPos;
layout(location = 2) in vec3 vCam;
layout(location = 3) in float vW;
layout(location = 0) out vec4 outColor;

float hash(vec3 p) {
  p = fract(p * 0.3183099 + 0.1) * 17.0;
  return fract(p.x * p.y * p.z * (p.x + p.y + p.z));
}
float noise(vec3 x) {
  vec3 i = floor(x), f = fract(x);
  f = f * f * (3.0 - 2.0 * f);
  return mix(
    mix(mix(hash(i), hash(i + vec3(1, 0, 0)), f.x), mix(hash(i + vec3(0, 1, 0)), hash(i + vec3(1, 1, 0)), f.x), f.y),
    mix(mix(hash(i + vec3(0, 0, 1)), hash(i + vec3(1, 0, 1)), f.x), mix(hash(i + vec3(0, 1, 1)), hash(i + vec3(1, 1, 1)), f.x), f.y),
    f.z);
}
void main() {
  vec3 rd = normalize(vPos - vCam);
  // Clip the view ray to the cylinder that bounds the flame.
  float a = max(dot(rd.xy, rd.xy), 1e-5), b = dot(vCam.xy, rd.xy), c = dot(vCam.xy, vCam.xy) - 2.56;
  float h = b * b - a * c;
  if (h <= 0.0) discard;
  h = sqrt(h);
  vec2 tz = (vec2(0.0, vLen) - vCam.z) / (abs(rd.z) < 1e-5 ? 1e-5 : rd.z);
  float t0 = max(max((-b - h) / a, min(tz.x, tz.y)), 0.0);
  float t1 = min((-b + h) / a, max(tz.x, tz.y));
  if (t1 <= t0) discard;

  const int STEPS = 18;
  float dt = (t1 - t0) / float(STEPS);
  vec3 sum = vec3(0.0);
  vec2 seen = vec2(t0, 1.0) * 1e-6;  // distance along the ray, weighted by light
  for (int i = 0; i < STEPS; i++) {
    float t = t0 + dt * (float(i) + 0.5);
    vec3 p = vCam + rd * t;
    float s = clamp(p.z / vLen, 0.0, 1.0);
    float fil = noise(vec3(p.xy * 2.6, p.z * 0.45 - uTime * 26.0)); // filaments racing down the jet
    float width = mix(1.0, mix(0.18, 0.4, uBoost), pow(s, 0.8)) * (0.92 + 0.3 * s * fil) * (1.0 + 0.2 * uBoost * smoothstep(0.0, 0.12, s));
    float x = length(p.xy) / width;
    float body = exp(-x * x * 2.2) * (1.0 - s) * (1.0 - s) * (0.6 + 0.8 * fil);
    float core = exp(-x * x * 16.0) * exp(-s * 4.5);
    // Standing shock diamonds: faint at full throttle, crisp in overdrive.
    float cell = abs(fract(p.z / 5.0 - 0.05) - 0.5) * 2.0;
    float shock = exp(-(cell * cell * 9.0 + x * x * 6.0) - s * 3.5);
    vec3 light = mix(uTint, uTint * uTint, sqrt(s)) * body
      + mix(uTint, vec3(1.0), 0.55) * (core * 2.2 + shock * (0.15 + uBoost * 2.2));
    sum += light * dt;
    seen += vec2(t, 1.0) * max3(light);
  }
  outColor = glow(sum * uPower, 0.9);
  float w = vW * seen.x / (seen.y * length(vPos - vCam));  // clip w of that point of the ray
  gl_FragDepth = projectionMatrix[3][2] / w - projectionMatrix[2][2];
}
