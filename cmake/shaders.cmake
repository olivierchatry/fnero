# Every shaders/*.{vert,frag,comp} becomes shaders/<name>_<stage>.h holding
# <name>_<stage>_spv (SPIR-V bytes) and <name>_<stage>_msl (Metal source, entry main0).
# Header-only target: fnero_shaders.
set(FNERO_SHADER_OUT ${CMAKE_CURRENT_BINARY_DIR}/generated)
file(GLOB FNERO_SHADER_SRC CONFIGURE_DEPENDS
  ${CMAKE_CURRENT_SOURCE_DIR}/shaders/*.vert
  ${CMAKE_CURRENT_SOURCE_DIR}/shaders/*.frag
  ${CMAKE_CURRENT_SOURCE_DIR}/shaders/*.comp)
file(GLOB FNERO_SHADER_INC CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/shaders/*.glsl)

set(headers)
foreach(src ${FNERO_SHADER_SRC})
  get_filename_component(name ${src} NAME_WE)
  get_filename_component(ext ${src} LAST_EXT)
  string(SUBSTRING ${ext} 1 -1 stage)
  set(id ${name}_${stage})
  set(spv ${FNERO_SHADER_OUT}/${id}.spv)
  set(msl ${FNERO_SHADER_OUT}/${id}.msl)
  set(mslspv ${FNERO_SHADER_OUT}/${id}.msl.spv)  # same source with -DFNERO_MSL (Metal binding numbers)
  set(hdr ${FNERO_SHADER_OUT}/shaders/${id}.h)
  add_custom_command(OUTPUT ${hdr}
    COMMAND ${CMAKE_COMMAND} -E make_directory ${FNERO_SHADER_OUT}/shaders
    COMMAND $<TARGET_FILE:glslang-standalone> -V --target-env vulkan1.0 -I${CMAKE_CURRENT_SOURCE_DIR}/shaders -o ${spv} ${src}
    COMMAND $<TARGET_FILE:glslang-standalone> -V --target-env vulkan1.0 -DFNERO_MSL -I${CMAKE_CURRENT_SOURCE_DIR}/shaders -o ${mslspv} ${src}
    COMMAND $<TARGET_FILE:spirv-cross> ${mslspv} --msl --msl-version 20100 --msl-decoration-binding --output ${msl}
    COMMAND ${CMAKE_COMMAND} -DID=${id} -DSPV=${spv} -DMSL=${msl} -DOUT=${hdr} -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed.cmake
    DEPENDS ${src} ${FNERO_SHADER_INC} glslang-standalone spirv-cross ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed.cmake
    COMMENT "Shader ${id}" VERBATIM)
  list(APPEND headers ${hdr})
endforeach()

add_custom_target(fnero_shader_gen DEPENDS ${headers})
add_library(fnero_shaders INTERFACE)
target_include_directories(fnero_shaders INTERFACE ${FNERO_SHADER_OUT})
add_dependencies(fnero_shaders fnero_shader_gen)
