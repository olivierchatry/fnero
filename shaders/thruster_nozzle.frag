#version 450
#extension GL_GOOGLE_include_directive : require
// The glowing tube behind the exit plane.
#include "thrusters.glsl"

layout(location = 0) in vec3 vPos;
layout(location = 1) in vec3 vCam;
layout(location = 0) out vec4 outColor;

const float DEPTH = 1.5;
void main() {
  vec3 rd = normalize(vPos - vCam);
  float a = max(dot(rd.xy, rd.xy), 1e-5), b = dot(vPos.xy, rd.xy), c = dot(vPos.xy, vPos.xy) - 1.0;
  float tw = (-b + sqrt(max(b * b - a * c, 0.0))) / a;
  float tb = DEPTH / max(-rd.z, 1e-3);
  vec3 col;
  if (tb < tw) {
    float r = length(vPos.xy + rd.xy * tb);
    float ring = (r - 0.7) * 8.0;
    col = mix(uTint, vec3(1.0), 0.7) * exp(-r * r * 9.0) * 4.0 + uTint * (0.3 + 0.9 * exp(-ring * ring));
  } else {
    float d = tw * -rd.z / DEPTH; // 0 at the lip, 1 at the back plate
    col = uTint * (0.05 + 0.9 * d * d) * (0.75 + 0.25 * cos(d * 25.0));
  }
  outColor = vec4(col * uPower, 1.0);
}
