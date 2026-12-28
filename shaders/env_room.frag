#version 450
#extension GL_GOOGLE_include_directive : require
// Showroom IBL source (ui/machinePreview.ts): three's RoomEnvironment scene (r188
// examples/jsm/environments/RoomEnvironment.js) as PMREMGenerator.fromScene sees it from the origin,
// ray traced per cube texel for gfx::EnvironmentMap::fromShader().
// - The room (BackSide) and six furniture boxes: white MeshStandardMaterial (roughness 1, metalness
//   0) lit only by the PointLight(0xffffff, 900, 28, 2), with r188's direct physical BRDF (Lambert
//   * (1 - F) + GGX; the dfg multi-scattering compensation of roughness 1 is left at 1).
// - Six area lights: emissive-only MeshLambertMaterial boxes (radiance = emissiveIntensity).
// - The whole scene sits at y = -3.5 (scene.position.y). No tone mapping (PMREM renders linear).
#include "common.glsl"

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;
FRAG_UBO(1) PmremBlock { vec4 params; };  // params.x = cube face

const float SCENE_Y = -3.5;

// Unit box (BoxGeometry(), -0.5..0.5) under position / rotation.y / scale. Returns t (or -1) and the
// world normal of the face hit, pointing out of the box.
float boxHit(vec3 ro, vec3 rd, vec3 pos, float rotY, vec3 scale, bool inside, out vec3 n) {
  float c = cos(rotY), s = sin(rotY);
  // Inverse of R_y: rotate by -rotY.
  vec3 o = ro - pos;
  o = vec3(c * o.x - s * o.z, o.y, s * o.x + c * o.z) / scale;
  vec3 d = vec3(c * rd.x - s * rd.z, rd.y, s * rd.x + c * rd.z) / scale;
  vec3 inv = 1.0 / d;
  vec3 t0 = (vec3(-0.5) - o) * inv, t1 = (vec3(0.5) - o) * inv;
  vec3 tmin = min(t0, t1), tmax = max(t0, t1);
  float tn = max(max(tmin.x, tmin.y), tmin.z), tf = min(min(tmax.x, tmax.y), tmax.z);
  if (tf < max(tn, 0.0)) return -1.0;
  float t = inside ? tf : tn;
  if (t <= 0.0) return -1.0;
  vec3 p = o + d * t;
  vec3 a = abs(p);
  vec3 ln = a.x > a.y && a.x > a.z ? vec3(sign(p.x), 0, 0) : a.y > a.z ? vec3(0, sign(p.y), 0) : vec3(0, 0, sign(p.z));
  ln /= scale;  // normal matrix = R * S^-1
  n = normalize(vec3(c * ln.x + s * ln.z, ln.y, -s * ln.x + c * ln.z));
  return t;
}


vec3 shadeWhite(vec3 p, vec3 n, vec3 viewDir) {
  vec3 lightPos = vec3(0.418, 16.199 + SCENE_Y, 0.300);
  vec3 l = lightPos - p;
  float dist = length(l);
  l /= dist;
  // getDistanceAttenuation(dist, 28, 2)
  float falloff = 1.0 / max(pow(dist, 2.0), 0.01);
  falloff *= pow2(clamp(1.0 - pow4(dist / 28.0), 0.0, 1.0));
  vec3 irradiance = vec3(clamp(dot(n, l), 0.0, 1.0) * 900.0 * falloff);
  // BRDF_GGX with roughness 1 (alpha 1), f0 0.04, f90 1.
  vec3 h = normalize(l + viewDir);
  float dotNL = clamp(dot(n, l), 0.0, 1.0), dotNV = clamp(dot(n, viewDir), 0.0, 1.0);
  float dotNH = clamp(dot(n, h), 0.0, 1.0), dotVH = clamp(dot(viewDir, h), 0.0, 1.0);
  float fresnel = exp2((-5.55473 * dotVH - 6.98316) * dotVH);
  float F = 0.04 * (1.0 - fresnel) + fresnel;
  float V = 0.5 / max(dotNL + dotNV, 1e-6);
  float D = RECIPROCAL_PI / pow2(pow2(dotNH) * 0.0 + 1.0);
  vec3 specular = irradiance * (F * V * D);
  vec3 diffuse = irradiance * RECIPROCAL_PI * (1.0 - F);
  return diffuse + specular;
}

void main() {
  vec3 rd = normalize(cubeFaceDirection(int(params.x), vUv));
  vec3 ro = vec3(0.0);
  float best = 1e9;
  vec3 color = vec3(0.0);
  vec3 n;

  // Room: BackSide, so the hit is the far wall and the shading normal faces inwards.
  float t = boxHit(ro, rd, vec3(-0.757, 13.219 + SCENE_Y, 0.717), 0.0, vec3(31.713, 28.305, 28.591), true, n);
  if (t > 0.0) {
    best = t;
    color = shadeWhite(ro + rd * t, -n, -rd);
  }

  // Furniture boxes (InstancedMesh, FrontSide).
  const vec3 bp[6] = vec3[6](vec3(-10.906, 2.009, 1.846), vec3(-5.607, -0.754, -0.758), vec3(6.167, 0.857, 7.803),
                             vec3(-2.017, 0.018, 6.124), vec3(2.291, -0.756, -2.621), vec3(-2.193, -0.369, -5.547));
  const float br[6] = float[6](-0.195, 0.994, 0.561, 0.333, -0.286, 0.516);
  const vec3 bs[6] = vec3[6](vec3(2.328, 7.905, 4.651), vec3(1.970, 1.534, 3.955), vec3(3.927, 6.285, 3.687),
                             vec3(2.002, 4.566, 2.064), vec3(1.546, 1.552, 1.496), vec3(3.875, 3.487, 2.986));
  for (int i = 0; i < 6; i++) {
    t = boxHit(ro, rd, bp[i] + vec3(0, SCENE_Y, 0), br[i], bs[i], false, n);
    if (t > 0.0 && t < best) {
      best = t;
      color = shadeWhite(ro + rd * t, n, -rd);
    }
  }

  // Area lights: emissive white * intensity.
  const vec3 lp[6] = vec3[6](vec3(-16.116, 14.37, 8.208), vec3(-16.109, 18.021, -8.207), vec3(14.904, 12.198, -1.832),
                             vec3(-0.462, 8.89, 14.520), vec3(3.235, 11.486, -12.541), vec3(0.0, 20.0, 0.0));
  const vec3 ls[6] = vec3[6](vec3(0.1, 2.428, 2.739), vec3(0.1, 2.425, 2.751), vec3(0.15, 4.265, 6.331),
                             vec3(4.38, 5.441, 0.088), vec3(2.5, 2.0, 0.1), vec3(1.0, 0.1, 1.0));
  const float li[6] = float[6](50.0, 50.0, 17.0, 43.0, 20.0, 100.0);
  for (int i = 0; i < 6; i++) {
    t = boxHit(ro, rd, lp[i] + vec3(0, SCENE_Y, 0), 0.0, ls[i], false, n);
    if (t > 0.0 && t < best) {
      best = t;
      color = vec3(li[i]);
    }
  }
  outColor = vec4(color, 1.0);
}
