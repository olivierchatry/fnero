#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

// One immutable mesh. Each exposed voxel face carries its own light and motion.
layout(location = 0) in vec3 position;
layout(location = 1) in vec3 emission;
layout(location = 2) in vec4 colorDrift;
layout(location = 3) in vec2 pulse;
layout(location = 0) out vec3 vColor;

CAMERA_BLOCK(VERT_UBO);
MODEL_BLOCK;
VERT_UBO(2) HorizonBlock { vec4 uTime; };

void main() {
  vec3 p = position;
  float t = uTime.x;
  float drift = colorDrift.a;
  if (drift != 0.0) {
    // Cloud banks circle the track. Dust columns bend under gusts, with
    // continuous displacement along shared edges of the same elevation.
    float angle = t * drift;
    if (drift < 0.0) angle += 0.018 * sin(1.45 * t + p.y * 0.014);
    float c = cos(angle), s = sin(angle);
    p.xz = mat2(c, s, -s, c) * p.xz;
  }
  float light = 0.5 + 0.5 * sin(t * pulse.x + pulse.y);
  vColor = colorDrift.rgb + emission * (0.12 + 0.88 * light * light * light);
  gl_Position = projectionMatrix * viewMatrix * modelMatrix * vec4(p, 1.0);
}
