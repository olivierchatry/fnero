# Every shaders/*.{vert,frag,comp} becomes shaders/<name>_<stage>.h holding
# <name>_<stage>_spv (SPIR-V bytes) and <name>_<stage>_msl (Metal source, entry main0), and in the
# browser build <name>_<stage>_wgsl (WebGPU source from naga, entry main; else empty).
# Header-only target: fnero_shaders.
set(FNERO_SHADER_OUT ${CMAKE_CURRENT_BINARY_DIR}/generated)
file(GLOB FNERO_SHADER_SRC CONFIGURE_DEPENDS
  ${CMAKE_CURRENT_SOURCE_DIR}/shaders/*.vert
  ${CMAKE_CURRENT_SOURCE_DIR}/shaders/*.frag
  ${CMAKE_CURRENT_SOURCE_DIR}/shaders/*.comp)
file(GLOB FNERO_SHADER_INC CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/shaders/*.glsl)
set(tools glslang-standalone spirv-cross)
if(EMSCRIPTEN)
  set(tools ${FNERO_GLSLANG} ${FNERO_SPIRV_CROSS} ${FNERO_NAGA})
  # WGSL has no combined image samplers: naga reads a copy of every source with them split
  # (cmake/wgsl_source.cmake), includes too.
  set(wgslsrc ${FNERO_SHADER_OUT}/wgsl_src)
  set(wgslinc)
  foreach(inc ${FNERO_SHADER_INC})
    get_filename_component(incname ${inc} NAME)
    add_custom_command(OUTPUT ${wgslsrc}/${incname}
      COMMAND ${CMAKE_COMMAND} -E make_directory ${wgslsrc}
      COMMAND ${CMAKE_COMMAND} -DIN=${inc} -DOUT=${wgslsrc}/${incname} -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/wgsl_source.cmake
      DEPENDS ${inc} ${CMAKE_CURRENT_SOURCE_DIR}/cmake/wgsl_source.cmake VERBATIM)
    list(APPEND wgslinc ${wgslsrc}/${incname})
  endforeach()
endif()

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
  set(wgsl "")
  set(wgslcmds)
  set(wgsldeps)
  if(EMSCRIPTEN)
    set(wgsl ${FNERO_SHADER_OUT}/${id}.wgsl)
    get_filename_component(srcname ${src} NAME)
    set(wgslcmds
      COMMAND ${CMAKE_COMMAND} -DIN=${src} -DOUT=${wgslsrc}/${srcname} -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/wgsl_source.cmake
      COMMAND ${FNERO_GLSLANG} -V --target-env vulkan1.0 -I${wgslsrc} -o ${FNERO_SHADER_OUT}/${id}.wgsl.spv ${wgslsrc}/${srcname}
      COMMAND ${FNERO_NAGA} --keep-coordinate-space ${FNERO_SHADER_OUT}/${id}.wgsl.spv ${wgsl})  # SDL shaders are y-up already
    set(wgsldeps ${wgslinc} ${CMAKE_CURRENT_SOURCE_DIR}/cmake/wgsl_source.cmake)
  endif()
  add_custom_command(OUTPUT ${hdr}
    COMMAND ${CMAKE_COMMAND} -E make_directory ${FNERO_SHADER_OUT}/shaders
    COMMAND ${FNERO_GLSLANG} -V --target-env vulkan1.0 -I${CMAKE_CURRENT_SOURCE_DIR}/shaders -o ${spv} ${src}
    COMMAND ${FNERO_GLSLANG} -V --target-env vulkan1.0 -DFNERO_MSL -I${CMAKE_CURRENT_SOURCE_DIR}/shaders -o ${mslspv} ${src}
    COMMAND ${FNERO_SPIRV_CROSS} ${mslspv} --msl --msl-version 20100 --msl-decoration-binding --output ${msl}
    ${wgslcmds}
    COMMAND ${CMAKE_COMMAND} -DID=${id} -DSPV=${spv} -DMSL=${msl} -DWGSL=${wgsl} -DOUT=${hdr} -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed.cmake
    DEPENDS ${src} ${FNERO_SHADER_INC} ${tools} ${wgsldeps} ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed.cmake
    COMMENT "Shader ${id}" VERBATIM)
  list(APPEND headers ${hdr})
endforeach()

add_custom_target(fnero_shader_gen DEPENDS ${headers})
add_library(fnero_shaders INTERFACE)
target_include_directories(fnero_shaders INTERFACE ${FNERO_SHADER_OUT})
add_dependencies(fnero_shaders fnero_shader_gen)
