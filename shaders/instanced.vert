#version 450
#extension GL_GOOGLE_include_directive : require
// InstancedMesh vertex stage (per-instance mat4 + color, like THREE.InstancedMesh).
#define INSTANCED
#include "mesh_vertex.glsl"
