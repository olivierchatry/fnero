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
# Expanding a commented-out declaration would put a live #define on the next line.
string(REGEX REPLACE "//[^\n]*|/\\*([^*]|\\*+[^*/])*\\*+/" " " src "${src}")
set(ws "[ \t\n]")
set(re "(VERT|FRAG|COMP)_TEX${ws}*\\(${ws}*([0-9]+)${ws}*\\)${ws}+(sampler(2D|3D|Cube|2DShadow))${ws}+([A-Za-z0-9_]+)${ws}*;")
string(REGEX MATCH "${re}" decl "${src}")
while(decl)
  set(group 0)
  if(CMAKE_MATCH_1 STREQUAL "FRAG")
    set(group 2)
  endif()
  math(EXPR t "2 * ${CMAKE_MATCH_2}")
  math(EXPR s "${t} + 1")
  set(dim ${CMAKE_MATCH_4})
  if(dim STREQUAL "2DShadow")
    set(dim 2D)
  endif()
  set(name ${CMAKE_MATCH_5})
  set(bindings "layout(set = ${group}, binding = ${t}) uniform texture${dim} ${name}_fnT; layout(set = ${group}, binding = ${s}) uniform sampler ${name}_fnS;")
  if(CMAKE_MATCH_3 STREQUAL "sampler2DShadow")
    # SDL's WebGPU backend has no comparison samplers (gfx::Device::shadowSampler): compare by hand, as
    # LESS_OR_EQUAL does, at level 0 (no derivatives, so allowed in non-uniform control flow).
    string(REGEX REPLACE "(^|[^A-Za-z0-9_])texture${ws}*\\(${ws}*${name}${ws}*,"
      "\\1fneroShadow_${name}(" src "${src}")
    string(REPLACE "${decl}"
      "${bindings}\nfloat fneroShadow_${name}(vec3 c) { return step(c.z, textureLod(sampler2D(${name}_fnT, ${name}_fnS), c.xy, 0.0).r); }\n"
      src "${src}")
  else()
    string(REPLACE "${decl}" "${bindings}\n#define ${name} ${CMAKE_MATCH_3}(${name}_fnT, ${name}_fnS)\n" src "${src}")
  endif()
  string(REGEX MATCH "${re}" decl "${src}")
endwhile()
if(src MATCHES "(^|\n)[ \t]*(VERT|FRAG|COMP)_TEX${ws}*\\(")  # a declaration left over
  message(FATAL_ERROR "${IN}: unsupported texture declaration for the WGSL build")
endif()
# WGSL entry points take no matrices: the instance matrix comes in as its four columns.
string(REGEX REPLACE "layout${ws}*\\(${ws}*location${ws}*=${ws}*4${ws}*\\)${ws}+in${ws}+mat4${ws}+([A-Za-z0-9_]+)${ws}*;"
  "layout(location = 4) in vec4 \\1_c0; layout(location = 5) in vec4 \\1_c1; layout(location = 6) in vec4 \\1_c2; layout(location = 7) in vec4 \\1_c3;\n#define \\1 mat4(\\1_c0, \\1_c1, \\1_c2, \\1_c3)\n"
  src "${src}")
if(src MATCHES "(^|[^A-Za-z0-9_])in${ws}+mat[234](x[234])?${ws}")
  message(FATAL_ERROR "${IN}: a matrix vertex input other than the instance matrix at location 4")
endif()
file(WRITE ${OUT} "${src}")
