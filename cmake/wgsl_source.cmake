# cmake -DIN= -DOUT= -P wgsl_source.cmake
# Rewrites a GLSL shader for the WGSL build (naga): WGSL has no combined image samplers, and SDL_GPU's
# WebGPU backend expects each sampled texture at binding 2n of its group with its sampler at 2n+1.
#   FRAG_TEX(1) sampler2D map;   becomes
#   layout(set = 2, binding = 2) uniform texture2D map_fnT; layout(set = 2, binding = 3) uniform sampler map_fnS;
#   #define map sampler2D(map_fnT, map_fnS)
# so a shader cannot pass a sampler to its own functions (use a macro). Storage images (group 1) and
# uniform blocks (groups 1 and 3, compute 2) already match SDL's WGSL layout.
file(READ ${IN} src)
string(REPLACE "\r\n" "\n" src "${src}")
set(re "(^|\n)([ \t]*)(VERT|FRAG|COMP)_TEX\\([ \t]*([0-9]+)[ \t]*\\)[ \t]+(sampler(2D|3D|Cube|2DShadow))[ \t]+([A-Za-z0-9_]+)[ \t]*;")
string(REGEX MATCH "${re}" decl "${src}")
while(decl)
  set(lead "${CMAKE_MATCH_1}${CMAKE_MATCH_2}")
  set(group 0)
  if(CMAKE_MATCH_3 STREQUAL "FRAG")
    set(group 2)
  endif()
  math(EXPR t "2 * ${CMAKE_MATCH_4}")
  math(EXPR s "${t} + 1")
  set(fullType ${CMAKE_MATCH_5})
  set(dim ${CMAKE_MATCH_6})
  set(name ${CMAKE_MATCH_7})
  if(dim STREQUAL "2DShadow")
    # SDL's WebGPU backend has no comparison samplers (gfx::Device::shadowSampler): compare by hand, as
    # LESS_OR_EQUAL does, at level 0 (no derivatives, so allowed in non-uniform control flow).
    set(bindings "layout(set = ${group}, binding = ${t}) uniform texture2D ${name}_fnT; layout(set = ${group}, binding = ${s}) uniform sampler ${name}_fnS;")
    string(REGEX REPLACE "(^|[^A-Za-z0-9_])texture[ \t]*\\([ \t]*${name}[ \t]*," "\\1fneroShadow_${name}(" src "${src}")
    string(REPLACE "${decl}"
      "${lead}${bindings}\nfloat fneroShadow_${name}(vec3 c) { return step(c.z, textureLod(sampler2D(${name}_fnT, ${name}_fnS), c.xy, 0.0).r); }"
      src "${src}")
  else()
    set(bindings "layout(set = ${group}, binding = ${t}) uniform texture${dim} ${name}_fnT; layout(set = ${group}, binding = ${s}) uniform sampler ${name}_fnS;")
    string(REPLACE "${decl}" "${lead}${bindings}\n#define ${name} ${fullType}(${name}_fnT, ${name}_fnS)" src "${src}")
  endif()
  string(REGEX MATCH "${re}" decl "${src}")
endwhile()
if(src MATCHES "(^|\n)[ \t]*(VERT|FRAG|COMP)_TEX\\(")
  message(FATAL_ERROR "${IN}: unsupported texture declaration for the WGSL build")
endif()
# WGSL entry points take no matrices: the instance matrix comes in as its four columns.
string(REGEX REPLACE "(^|\n)([ \t]*)layout[ \t]*\\([ \t]*location[ \t]*=[ \t]*4[ \t]*\\)[ \t]+in[ \t]+mat4[ \t]+([A-Za-z0-9_]+)[ \t]*;"
  "\\1\\2layout(location = 4) in vec4 \\3_c0; layout(location = 5) in vec4 \\3_c1; layout(location = 6) in vec4 \\3_c2; layout(location = 7) in vec4 \\3_c3;\n\\2#define \\3 mat4(\\3_c0, \\3_c1, \\3_c2, \\3_c3)"
  src "${src}")
if(src MATCHES "(^|\n)[ \t]*(layout[ \t]*\\([^)]*\\)[ \t]+)?in[ \t]+mat[234](x[234])?[ \t]+")
  message(FATAL_ERROR "${IN}: a matrix vertex input other than the instance matrix at location 4")
endif()
file(WRITE ${OUT} "${src}")
