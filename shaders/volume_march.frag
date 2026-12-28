#version 450
#extension GL_GOOGLE_include_directive : require
// Participating medium: rgb in-scatter, a transmittance. Began as postFx.ts VolumeMarchShader and
// differs on purpose. The TS march stopped 170 units from the camera, so floodlight beams popped in.
// - Air haze and exhaust halos: closed form.
// - Floodlight beams: integrated only where the ray crosses each cone, so they look the same from any
//   distance and fade with the venue's own fog.
// - Ground fog: tall billows over a dense base (the TS fog was a 1-unit blanket that ended with the
//   fluid grid). In the box of air around the player the fluid (fog_fluid.h) carries the billows along;
//   beyond it the same banks stand still.
// - Wing vapour: what the wings leave in that box, drawn as thin sheets of threads that the air rolls up.
// The start offset changes every frame (interleaved gradient noise) so the resolve can average it.
#include "post_common.glsl"

#define MAX_VOLUME_LIGHTS 21
#define HAZE_RANGE 170.0
#define FOG_RANGE 420.0
#define BEAM_LENGTH 80.0
#define MAX_RAY_BEAMS 6
#define FOG_BOX vec3(64.0, 8.0, 64.0)  // FOG_CELLS * FOG_CELL (fog_fluid.h)

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

FRAG_UBO(1) VolumeBlock {
  mat4 uInvProj;
  mat4 uCamWorld;
  vec4 uCamPosFrame;          // uCamPos, uFrame
  vec4 uSunDirTime;           // uSunDir, uTime
  vec4 uSunColorGround;       // uSunColor, uGroundFog
  vec4 uGroundFogColorHaze;   // uGroundFogColor, uVolumeHaze
  vec4 uWakeColorCount;       // uWakeColor, uLightCount
  vec4 uFogOrigin;            // low corner of the fluid's box
  vec4 uWindBlock;            // uWindOffset
  vec4 uTargetFog;            // target height, uFogDensity, uHeightFog, uHeightFalloff
  vec4 uLightPos[MAX_VOLUME_LIGHTS];  // xyz, w = uLightCos
  vec4 uLightDir[MAX_VOLUME_LIGHTS];
  vec4 uLightCol[MAX_VOLUME_LIGHTS];
  vec4 uSkullEye, uSkullDirection;
};
#define uCamPos uCamPosFrame.xyz
#define uFrame uCamPosFrame.w
#define uSunDir uSunDirTime.xyz
#define uTime uSunDirTime.w
#define uSunColor uSunColorGround.rgb
#define uGroundFog uSunColorGround.w
#define uGroundFogColor uGroundFogColorHaze.rgb
#define uVolumeHaze uGroundFogColorHaze.w
#define uWakeColor uWakeColorCount.rgb
#define uLightCount int(uWakeColorCount.w)
#define uWindOffset uWindBlock.xy

FRAG_TEX(0) sampler2D tDepth;
FRAG_TEX(1) sampler3D tAir;    // fog_fluid.h
FRAG_TEX(2) sampler3D tWake;
FRAG_TEX(3) sampler3D tNoise;  // r billows, gba their slope

#include "fog_ambient.glsl"

vec3 worldAt(vec2 uv, float depth) { return worldAtMatrices(uInvProj, uCamWorld, uv, depth); }

float cone(vec3 p, int k) {
  vec3 lv = uLightPos[k].xyz - p;
  float d2 = dot(lv, lv);
  float c = dot(-lv * inversesqrt(d2 + 1e-4), uLightDir[k].xyz);
  return smoothstep(uLightPos[k].w, uLightPos[k].w + 0.05, c) / (d2 + 25.0);
}

// Ray interval inside a finite cone, clipped to opaque scene depth. x >= y means a miss.
vec2 coneSpan(vec3 o, vec3 axis, float cosOuter, float reach, vec3 dir, float tEnd) {
  float dv = dot(dir, axis), ov = dot(o, axis);
  float c2 = cosOuter * cosOuter;
  dv = abs(dv) < 1e-4 ? 1e-4 : dv;
  float t0 = -ov / dv, t1 = (reach - ov) / dv;
  vec2 span = vec2(max(min(t0, t1), 0.0), min(max(t0, t1), tEnd));
  float a = dv * dv - c2, b = dv * ov - c2 * dot(dir, o), c = ov * ov - c2 * dot(o, o);
  a = abs(a) < 1e-5 ? -1e-5 : a;
  float disc = b * b - a * c;
  if (disc <= 0.0) return vec2(1.0, 0.0);
  float s = sqrt(disc) / abs(a), m = -b / a;
  if (a < 0.0) return vec2(max(span.x, m - s), min(span.y, m + s));
  // Ray steeper than the cone wall: it stays inside past the far root (or up to the near one).
  return dv > 0.0 ? vec2(max(span.x, m + s), span.y) : vec2(span.x, min(span.y, m - s));
}

// Death Wind's searchlight shines through windblown haze high above the
// ground layer. Offset the apex behind the lens for a finite opening at the eye.
vec3 skullLight(vec3 dir, float sceneDist, float jitter) {
  const float LENS = 54.0, SPREAD = 0.21, REACH = 1120.0;
  vec3 axis = uSkullDirection.xyz;
  vec3 o = uCamPos - uSkullEye.xyz + axis * LENS;
  vec2 span = coneSpan(o, axis, inversesqrt(1.0 + SPREAD * SPREAD), REACH, dir, sceneDist);
  if (span.y <= span.x) return vec3(0);
  const int STEPS = 12;
  float dt = (span.y - span.x) / float(STEPS);
  vec3 light = vec3(0);
  for (int i = 0; i < STEPS; ++i) {
    vec3 p = o + dir * (span.x + dt * (float(i) + jitter));
    float h = dot(p, axis);
    vec3 radial = p - axis * h;
    float r2 = dot(radial, radial) / max(1.0, pow2(h * SPREAD));
    float fade = smoothstep(LENS - 8.0, LENS + 5.0, h) * (1.0 - smoothstep(410.0, REACH, h));
    vec3 wind = vec3(uTime * 0.72, -uTime * 0.22, uTime * 0.35);
    float dust = 0.28 + 1.44 * textureLod(tNoise, (p * vec3(0.012, 0.032, 0.012) + wind) / 8.0, 0.0).r;
    vec3 rim = vec3(0.032, 0.51, 1.0) * (1.0 - smoothstep(0.4, 1.0, r2));
    vec3 core = vec3(0.58, 1.04, 1.0) * exp(-10.0 * r2);
    light += (rim + core) * dust * fade * (535.0 / (h * h + 1300.0));
  }
  return light * dt;
}

// Haze optical depth from the camera to t. The first units stay clear so nothing hangs on the lens.
float hazeOptical(float dy, float t) {
  const float K = 0.03, CLEAR = 16.0;
  t = min(t, HAZE_RANGE);
  if (t <= CLEAR) return 0.0;
  float tGround = dy < -1e-3 ? clamp(-uCamPos.y / dy, CLEAR, t) : t;
  float y0 = max(uCamPos.y + dy * CLEAR, 0.0), len = tGround - CLEAR, k = K * dy * len;
  float air = exp(-K * y0) * len * (abs(k) > 1e-3 ? (1.0 - exp(-k)) / k : 1.0);
  return uVolumeHaze * 0.12 * (air + t - tGround);
}

// What the venue's distance and height fog (post_atmosphere.frag) leave of a beam at distance t.
float venueFog(float dy, float t) {
  float fd = uTargetFog.y * t, by = uTargetFog.w * dy * t;
  float line = abs(by) > 1e-4 ? (1.0 - exp(-by)) / by : 1.0;
  return exp(-fd * fd - min(uTargetFog.z * exp(-uTargetFog.w * (uCamPos.y + 36.0)) * line * t, 30.0));
}

// How much of the air at p the fluid moves: all of it in the box around the player, none outside.
float inFluid(vec3 p, out vec3 uvw) {
  uvw = (p - uFogOrigin.xyz) / FOG_BOX;
  vec3 side = min(uvw, 1.0 - uvw) * FOG_BOX;  // units to the nearest faces
  return smoothstep(0.4, 8.0, min(side.x, side.z)) * smoothstep(0.2, 1.4, side.y);
}

// tWake with the birth place unpacked: it is stored times the vapour, so that empty cells do not blend into it.
vec4 wakeAt(vec3 uvw) {
  vec4 w = textureLod(tWake, uvw, 0.0);
  return vec4(w.rg, w.ba / max(w.r, 1e-4));
}

// Where the ray is between two heights.
vec2 layer(float low, float high, float dy, float tEnd) {
  vec2 t = (vec2(low, high) - uCamPos.y) / (abs(dy) < 1e-4 ? 1e-4 : dy);
  return clamp(vec2(min(t.x, t.y), max(t.x, t.y)), 0.0, tEnd);
}

vec3 billowAt(vec3 calm) { return vec3(calm.x - uWindOffset.x, calm.y * 1.2 - uTime * 0.4, calm.z - uWindOffset.y); }

// A wing sheds its vapour as a thin sheet of threads, thickest at the tip. The air rolls it up from there.
// now, last: wakeAt both ends of a short line of sight. The result is the mean density in between, with the
// threads looked up where the line meets the sheet: steps far longer than the sheet is thick stay clean.
float vapourOf(vec4 now, vec4 last, vec3 calm) {
  const float THICK = 0.18;
  last.ba = mix(now.ba, last.ba, smoothstep(0.0, 0.2, last.r / max(now.r, 1e-4)));  // clean air was not born anywhere
  float a = clamp(last.a / THICK, -20.0, 20.0), b = clamp(now.a / THICK, -20.0, 20.0), d = b - a;
  if (abs(d) < 0.05) d = 0.05, b = a + d;
  float born = mix(last.b, now.b, clamp(-a / d, 0.0, 1.0));
  float sheet = (tanh(b) - tanh(a)) / d * smoothstep(-1.7, 0.0, born) * (1.0 - smoothstep(0.0, 0.3, born));
  if (now.r * sheet < 0.005) return 0.0;
  float threads = 0.2 + 2.8 * smoothstep(0.35, 0.8, textureLod(tNoise, vec3(born * 0.45, calm.xz * 0.012), 0.0).r);
  // A line that runs along the sheet meets many threads and sees their mean.
  return now.r * sheet * mix(threads, 1.2, smoothstep(0.05, 0.4, abs(now.b - last.b) * min(1.0, 2.0 / abs(d))));
}

void main() {
  float depth = halfDepth(tDepth, ivec2(gl_FragCoord.xy));
  vec3 dir = normalize(worldAt(vUv, 1.0) - uCamPos);
  float mu = max(dot(dir, uSunDir), 0.0);
  vec3 scatter = uSunColor * (pow(mu, 12.0) * 0.25 + pow(mu, 96.0) * 0.8);
  float sceneDist = depth >= 0.99999 ? 1e4 : length(worldAt(vUv, depth) - uCamPos);
  // Interleaved gradient noise across the screen, golden-ratio steps over time: the resolve sees every offset.
  float jitter = fract(52.9829189 * fract(dot(glFragCoord(uTargetFog.x), vec2(0.06711056, 0.00583715)))
                     + 0.61803399 * mod(uFrame, 64.0));

  // The fog lies on the ground. The fluid's box follows the ships into the air.
  float tEnd = min(sceneDist, FOG_RANGE);
  vec2 slab = layer(-2.5, 6.4, dir.y, tEnd), box = layer(uFogOrigin.y, uFogOrigin.y + FOG_BOX.y, dir.y, tEnd);
  vec2 near = vec2(max(box.x, 3.0), min(box.y, max(box.x, 3.0) + 60.0)), far = vec2(max(slab.x, max(near.x, near.y)), slab.y);

  // Which floodlight cones does this ray cross? The fog below only looks at those.
  int beams[MAX_RAY_BEAMS];
  vec2 spans[MAX_RAY_BEAMS];
  int beamCount = 0;
  int points = 0;
  for (int k = 0; k < uLightCount; k++) {
    if (uLightPos[k].w < -1.0) {
      points = k + 1;  // machine exhausts come first
      continue;
    }
    vec2 span = coneSpan(uCamPos - uLightPos[k].xyz, uLightDir[k].xyz, uLightPos[k].w, BEAM_LENGTH, dir, sceneDist);
    if (span.y <= span.x || beamCount == MAX_RAY_BEAMS) continue;
    beams[beamCount] = k;
    spans[beamCount++] = span;
  }

  float trans = 1.0, roll = 0.0, rolled = -1e4;
  vec4 wake = vec4(0.0);
  vec3 inscat = vec3(0.0);

  bool nearFog = near.y - near.x > 0.1, farFog = far.y - far.x > 0.1;
  if (nearFog || farFog) {
    // Three quarters of the steps for the box, where the ships stir the air.
    const int FOG_STEPS = 32;
    int nearSteps = nearFog ? farFog ? FOG_STEPS * 3 / 4 : FOG_STEPS : 0;
    // Ease grazing-angle buildup so the road ahead stays readable.
    float horizonRelief = mix(0.45, 1.0, smoothstep(0.02, 0.14, abs(dir.y)));
    // Drivers read the next corner far ahead: over the track deck the distant banks thin out, beside it they stay.
    float hitY = uCamPos.y + dir.y * sceneDist;
    float deck = smoothstep(-2.0, -0.5, hitY) * (1.0 - smoothstep(3.0, 6.0, hitY));
    // Bright fog lights up its own folds; without this, daylight banks look like smoke. With so little shade,
    // vapour has to be thinner to look like vapour.
    float bright = smoothstep(0.15, 0.6, luminance(uGroundFogColor)), fold = mix(0.42, 0.85, bright);
    for (int i = 0; i < FOG_STEPS; i++) {
      bool first = i < nearSteps;
      vec2 span = first ? near : far;
      float n = float(first ? nearSteps : FOG_STEPS - nearSteps), u0 = float(first ? i : i - nearSteps) / n;
      float len = span.y - span.x, bend = 0.8 * smoothstep(8.0, 60.0, len);  // steps grow with distance
      float u = u0 + jitter / n, stepLen = len / n * mix(1.0, u0 + u0 + 1.0 / n, bend);
      float t = span.x + len * u * mix(1.0, u, bend);
      vec3 p = uCamPos + dir * t;

      // Where was this air before anything stirred it, and how thick is the bank there?
      vec3 uvw, calm = p;
      float fluid = inFluid(p, uvw), bank, vapour = 0.0;
      vec4 last = wake;
      wake = vec4(0.0);
      if (fluid > 0.0) {
        vec4 air = textureLod(tAir, uvw, 0.0);
        calm -= air.xyz * fluid;
        bank = fluid < 1.0 ? mix(ambientFog(calm.xz), air.a, fluid) : air.a;
        wake = wakeAt(uvw);
        if (wake.r > 0.0) vapour = vapourOf(wake, last, calm) * fluid;
      } else {
        bank = ambientFog(p.xz);
      }
      float fade = smoothstep(3.0, 8.0, t) * (1.0 - smoothstep(0.3, 1.0, t / FOG_RANGE))
                 * (1.0 - 0.8 * deck * smoothstep(20.0, 80.0, t));

      // Banks stand as tall as they are thick, slow rolls make some of them tower, and noise breaks the
      // crests into billows, finer ones near the camera. All of it belongs to the calm air: the flow
      // carries it along, stretches it and rolls it up.
      vec3 b = billowAt(calm);
      if (t - rolled > 3.0) roll = textureLod(tNoise, vec3(b.x, uTime * 0.8, b.z) / 160.0, 0.0).r, rolled = t;
      float y = max(calm.y, 0.0), height = 0.7 + bank * bank * (0.8 + 3.4 * roll * roll);
      if (y > height * 1.95 && vapour == 0.0) continue;  // clear air above the banks
      vec4 puffs = (textureLod(tNoise, b / 22.0, 0.0) - 0.5) * (1.0 - 0.9 * smoothstep(3.0, 20.0, stepLen));
      float fine = 1.0 - smoothstep(0.4, 2.0, stepLen), crest = 1.0 - y / height + puffs.r * 1.9;
      if (fine > 0.0 && crest > -0.4) puffs += (textureLod(tNoise, b.yzx / 5.3, 0.0).ragb - 0.5) * vec4(0.4, 1.0, 1.0, 1.0) * fine;  // slope back in xyz order
      float puff = puffs.r, body = smoothstep(0.0, 0.8, 1.0 - y / height + puff * 1.9);
      float edge = smoothstep(-2.5, 0.0, p.y) * (1.0 - smoothstep(4.2, 5.5, calm.y));
      float ground = uGroundFog * pow(max(bank, 0.0), 1.25) * (0.3 * exp(-y / 0.7) * (1.0 - smoothstep(height * 0.8, height * 1.95, y)) + 0.6 * body) * edge;

      // Fog that hangs high thins out near the camera: the player must see the car.
      float fogS = ground * horizonRelief * fade * mix(1.0, smoothstep(6.0, 18.0, t), smoothstep(0.8, 2.0, p.y));
      float wakeS = vapour * mix(1.0, 0.5, bright) * (0.5 + smoothstep(-0.3, 0.3, puff)) * mix(0.65, 1.0, horizonRelief) * fade;
      float sig = fogS + wakeS;
      if (sig < 1e-4) continue;

      vec3 lights = vec3(0.0);
      for (int k = 0; k < points; k++) {
        vec3 lv = uLightPos[k].xyz - p;
        lights += uLightCol[k].rgb / (dot(lv, lv) + 7.5);
      }
      for (int m = 0; m < beamCount; m++) lights += uLightCol[beams[m]].rgb * cone(p, beams[m]);

      // Billows get a side lit by the key light and a dark one. The light bends with the air: look where
      // the air half a unit toward it comes from.
      vec3 toward = KEY_LIGHT * 0.5;
      float litWake = 0.5;
      if (calm != p) {
        vec3 at = uvw + toward / FOG_BOX;
        toward -= textureLod(tAir, at, 0.0).xyz * fluid - (p - calm);
        if (vapour > 0.0) litWake = exp(-0.9 * vapourOf(wakeAt(at), wake, calm + toward));
      }
      float litFog = clamp(0.5 - dot(puffs.gba, toward) * 3.0, 0.0, 1.0);
      float open = exp(-max(height * (0.5 + puff + 0.5) - y, 0.0) * 0.4);  // 0 deep in a bank .. 1 at its crest
      float lit = mix(litFog, litWake, wakeS / sig);
      float shade = mix(fold, 1.3, open * (0.35 + 0.65 * lit));
      vec3 sunLit = scatter * (0.2 + 0.8 * lit) * open + uSunColor * 0.3 * lit * open;
      vec3 wakeCol = mix(uGroundFogColor * 1.5, uWakeColor * 1.3, 0.35 + 0.4 * clamp(wake.g, 0.0, 1.0));

      vec3 src = fogS * (uGroundFogColor * shade + sunLit + lights * (0.3 + 0.4 * open))
               + wakeS * (wakeCol * shade * 1.15 + sunLit * 0.75 + lights * (0.2 + 0.45 * lit));
      float att = exp(-sig * stepLen);
      inscat += trans * src * (1.0 - att) / sig * exp(-hazeOptical(dir.y, t));
      trans *= att;
    }
  }

  // Air haze in front of, inside and behind the ground fog. The fog dims it in proportion to the part
  // of the slab already crossed.
#define TRANS_AT(t) (powPositive(trans, clamp(((t) - slab.x) / max(slab.y - slab.x, 0.15), 0.0, 1.0)) * exp(-hazeOptical(dir.y, t)))
#define HAZE_AT(t) (uVolumeHaze * exp(-max(uCamPos.y + dir.y * (t), 0.0) * 0.03) * smoothstep(4.0, 28.0, t))
  for (int k = 0; k < points; k++) {
    vec3 o = uLightPos[k].xyz - uCamPos;
    float tc = dot(o, dir), w = sqrt(max(dot(o, o) - tc * tc, 0.0) + 7.5);
    float halo = (atan((sceneDist - tc) / w) + atan(tc / w)) / w;
    float t = clamp(tc, 0.0, sceneDist);
    inscat += uLightCol[k].rgb * halo * HAZE_AT(t) * TRANS_AT(t);
  }
  for (int n = 0; n < beamCount; n++) {
    const int BEAM_STEPS = 10;
    float dt = (spans[n].y - spans[n].x) / float(BEAM_STEPS);
    float sum = 0.0;
    for (int i = 0; i < BEAM_STEPS; i++) {
      float t = spans[n].x + dt * (float(i) + jitter);
      vec3 p = uCamPos + dir * t;
      float along = dot(p - uLightPos[beams[n]].xyz, uLightDir[beams[n]].xyz);
      sum += HAZE_AT(t) * cone(p, beams[n]) * (1.0 - smoothstep(BEAM_LENGTH * 0.5, BEAM_LENGTH, along)) * TRANS_AT(t);
    }
    inscat += uLightCol[beams[n]].rgb * sum * dt * venueFog(dir.y, 0.5 * (spans[n].x + spans[n].y));
  }
  if (uSkullDirection.y > 0.0 && dir.y > 0.0)
    inscat += skullLight(dir, sceneDist, jitter) * trans * exp(-hazeOptical(dir.y, sceneDist));
  outColor = vec4(inscat, trans * exp(-hazeOptical(dir.y, sceneDist)));
}
