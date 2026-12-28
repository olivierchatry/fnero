#version 450
layout(location = 0) out vec3 vColor;
void main() {
  const vec2 p[3] = vec2[](vec2(0.0, 0.6), vec2(-0.6, -0.5), vec2(0.6, -0.5));
  const vec3 c[3] = vec3[](vec3(1, 0.2, 0.1), vec3(0.1, 1, 0.3), vec3(0.2, 0.3, 1));
  gl_Position = vec4(p[gl_VertexIndex], 0.0, 1.0);
  vColor = c[gl_VertexIndex];
}
