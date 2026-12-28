#version 450
// Fullscreen triangle (Pass::drawFullscreen draws 3 vertices, no vertex buffer).
// vUv has a top-left origin, matching texture coordinates of RenderTargets.
layout(location = 0) out vec2 vUv;
void main() {
  vec2 p = vec2(float((gl_VertexIndex << 1) & 2), float(gl_VertexIndex & 2));
  vUv = p;
  gl_Position = vec4(p.x * 2.0 - 1.0, 1.0 - p.y * 2.0, 0.0, 1.0);
}
