#version 450
layout(location = 0) in vec3 vColor;
layout(location = 0) out vec4 outColor;
layout(set = 3, binding = 0) uniform Params { float time; } params;
void main() { outColor = vec4(vColor * (0.75 + 0.25 * sin(params.time)), 1.0); }
