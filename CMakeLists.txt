cmake_minimum_required(VERSION 3.25)
project(fnero LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)  # none here; saves needing clang-scan-deps
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()

include(FetchContent)
set(FETCHCONTENT_QUIET ON)
# The pins, used by FetchContent_Declare below and to check the offline cache.
set(FNERO_PIN_SDL3 release-3.4.22)
set(FNERO_PIN_glslang vulkan-sdk-1.4.370.0)
set(FNERO_PIN_spirv_cross vulkan-sdk-1.4.370.0)
set(FNERO_PIN_imgui v1.93.1)
set(FNERO_PIN_glm 1.0.3)
set(FNERO_PIN_doctest v2.5.3)
# The browser build (emcmake cmake): only SDL's 3.5 preview has the WebGPU backend of SDL_GPU.
if(EMSCRIPTEN)
  set(FNERO_PIN_SDL3 preview-3.5.2)
endif()
# Reuse sources already fetched into .deps so extra build trees configure offline. A checkout
# that is not at its pin stops the configure instead of building against an old API (codex final
# review, finding 16).
find_package(Git QUIET)
foreach(dep SDL3 glslang spirv_cross imgui glm doctest)
  if(EMSCRIPTEN AND dep STREQUAL "SDL3")  # its own pin, fetched into the build tree
    continue()
  endif()
  string(TOLOWER ${dep} lower)
  string(TOUPPER ${dep} upper)
  set(cached ${CMAKE_CURRENT_SOURCE_DIR}/.deps/${lower}-src)
  if(NOT FETCHCONTENT_SOURCE_DIR_${upper} AND EXISTS ${cached}
     AND NOT FETCHCONTENT_BASE_DIR STREQUAL "${CMAKE_CURRENT_SOURCE_DIR}/.deps")
    if(GIT_FOUND AND EXISTS ${cached}/.git)
      execute_process(COMMAND ${GIT_EXECUTABLE} -C ${cached} rev-parse HEAD
                      OUTPUT_VARIABLE head OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
      execute_process(COMMAND ${GIT_EXECUTABLE} -C ${cached} rev-parse --verify -q "${FNERO_PIN_${dep}}^{commit}"
                      OUTPUT_VARIABLE pinned OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
      if(NOT head OR NOT head STREQUAL pinned)
        message(FATAL_ERROR "${cached} is not at ${FNERO_PIN_${dep}}: check it out at that tag, or delete it "
                            "(or the whole .deps) to fetch again.")
      endif()
    else()
      message(WARNING "${cached}: no git metadata, cannot check it is at ${FNERO_PIN_${dep}}")
    endif()
    set(FETCHCONTENT_SOURCE_DIR_${upper} ${cached})
  endif()
endforeach()

# --- Dependencies (FetchContent only; never the system's SDL) ----------------
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
FetchContent_Declare(SDL3 GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
  GIT_TAG ${FNERO_PIN_SDL3} GIT_SHALLOW TRUE)

set(ENABLE_OPT OFF CACHE BOOL "" FORCE)
set(GLSLANG_TESTS OFF CACHE BOOL "" FORCE)
set(GLSLANG_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
set(ENABLE_GLSLANG_BINARIES ON CACHE BOOL "" FORCE)
set(ENABLE_HLSL OFF CACHE BOOL "" FORCE)
set(ENABLE_SPVREMAPPER OFF CACHE BOOL "" FORCE)
FetchContent_Declare(glslang GIT_REPOSITORY https://github.com/KhronosGroup/glslang.git
  GIT_TAG ${FNERO_PIN_glslang} GIT_SHALLOW TRUE)

set(SPIRV_CROSS_CLI ON CACHE BOOL "" FORCE)
set(SPIRV_CROSS_ENABLE_TESTS OFF CACHE BOOL "" FORCE)
set(SPIRV_CROSS_SKIP_INSTALL ON CACHE BOOL "" FORCE)
FetchContent_Declare(spirv_cross GIT_REPOSITORY https://github.com/KhronosGroup/SPIRV-Cross.git
  GIT_TAG ${FNERO_PIN_spirv_cross} GIT_SHALLOW TRUE)

FetchContent_Declare(imgui GIT_REPOSITORY https://github.com/ocornut/imgui.git
  GIT_TAG ${FNERO_PIN_imgui} GIT_SHALLOW TRUE)
FetchContent_Declare(glm GIT_REPOSITORY https://github.com/g-truc/glm.git
  GIT_TAG ${FNERO_PIN_glm} GIT_SHALLOW TRUE)
set(DOCTEST_NO_INSTALL ON CACHE BOOL "" FORCE)
set(DOCTEST_WITH_TESTS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(doctest GIT_REPOSITORY https://github.com/doctest/doctest.git
  GIT_TAG ${FNERO_PIN_doctest} GIT_SHALLOW TRUE)

if(EMSCRIPTEN)
  # The shader compilers run on the build machine: point CMAKE_PROGRAM_PATH at a native build's
  # glslang and spirv-cross (e.g. build/_deps/glslang-build/StandAlone and build/_deps/spirv_cross-build),
  # and have naga (cargo install naga-cli) on the PATH. See the README.
  find_program(FNERO_GLSLANG glslang REQUIRED)
  find_program(FNERO_SPIRV_CROSS spirv-cross REQUIRED)
  find_program(FNERO_NAGA naga HINTS $ENV{HOME}/.cargo/bin REQUIRED)
  FetchContent_MakeAvailable(SDL3 imgui glm doctest)
  # Exceptions carry ROM errors (the parser, the hull split); Asyncify is what the WebGPU backend
  # needs to wait on the browser, and lets the game keep its own frame loop (gfx/device.cpp yields).
  add_compile_options(-fexceptions)
  add_link_options(-fexceptions)
else()
  FetchContent_MakeAvailable(SDL3 glslang spirv_cross imgui glm doctest)
  set(FNERO_GLSLANG $<TARGET_FILE:glslang-standalone>)
  set(FNERO_SPIRV_CROSS $<TARGET_FILE:spirv-cross>)
endif()

set(FNERO_IMGUI_SDLGPU3 ${imgui_SOURCE_DIR}/backends/imgui_impl_sdlgpu3.cpp)
if(EMSCRIPTEN)
  include(cmake/imgui_webgpu.cmake)
endif()
add_library(imgui STATIC
  ${imgui_SOURCE_DIR}/imgui.cpp ${imgui_SOURCE_DIR}/imgui_draw.cpp
  ${imgui_SOURCE_DIR}/imgui_tables.cpp ${imgui_SOURCE_DIR}/imgui_widgets.cpp
  ${imgui_SOURCE_DIR}/imgui_demo.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp
  ${FNERO_IMGUI_SDLGPU3})
target_include_directories(imgui PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
target_link_libraries(imgui PUBLIC SDL3::SDL3)

# --- Blargg SPC700/DSP (LGPL-2.1+) -------------------------------------------
add_library(spc STATIC third_party/spc/Snes_Spc.cpp third_party/spc/Spc_Cpu.cpp third_party/spc/Spc_Dsp.cpp)
target_include_directories(spc PUBLIC third_party/spc)
target_compile_definitions(spc PUBLIC BLARGG_LITTLE_ENDIAN=1)
target_compile_options(spc PRIVATE -fwrapv -w)

# --- Shaders: GLSL 450 -> SPIR-V -> MSL, embedded as headers -----------------
include(cmake/shaders.cmake)

# --- Project libraries ---------------------------------------------------------
set(FNERO_DEFAULT_ROM "${CMAKE_CURRENT_SOURCE_DIR}/rom/F-Zero (Europe).sfc")

function(fnero_lib name)
  set(srcs)
  foreach(dir ${ARGN})
    file(GLOB found CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/${dir}/*.cpp)
    list(APPEND srcs ${found})
  endforeach()
  if(srcs)
    add_library(${name} STATIC ${srcs})
    target_include_directories(${name} PUBLIC src)
    # Partial aggregate initialisation of SDL create-info structs is the intended idiom.
    if(NOT MSVC)
      target_compile_options(${name} PRIVATE -Wall -Wextra -Wno-missing-field-initializers)
    endif()
  else()
    add_library(${name} INTERFACE)
    target_include_directories(${name} INTERFACE src)
  endif()
endfunction()

fnero_lib(fnero_sim rom engine)
fnero_lib(fnero_audio audio)
fnero_lib(fnero_render gfx render)
fnero_lib(fnero_ui ui game)

get_target_property(_t fnero_sim TYPE)
if(_t STREQUAL "INTERFACE_LIBRARY")
  set(_vis INTERFACE)
else()
  set(_vis PUBLIC)
endif()
target_link_libraries(fnero_sim ${_vis} glm::glm)
# JS never fuses a*b+c; clang does by default. Needed for bit-exact parity with the TS game.
if(NOT MSVC)
  target_compile_options(fnero_sim ${_vis} -ffp-contract=off)
endif()
# js_math.cpp has to fuse a*b+c, like the arm64 V8 behind the golden values (see its header). arm64 always
# can; x86-64 needs FMA turned on (any CPU since 2013). Check EMSCRIPTEN first in case a 64-bit toolchain
# sets CMAKE_SYSTEM_PROCESSOR to x86_64.
if(EMSCRIPTEN)
  # wasm has none: compile it to LLVM IR, turn its fused multiply-adds into exact fma calls
  # (cmake/wasm_fma.cmake), then to an object.
  set(_js ${CMAKE_CURRENT_SOURCE_DIR}/src/rom/js_math)
  set(_ir ${CMAKE_CURRENT_BINARY_DIR}/js_math)
  add_custom_command(OUTPUT ${_ir}.o
    COMMAND ${CMAKE_CXX_COMPILER} -std=c++20 -O2 -fexceptions -ffp-contract=off -I${CMAKE_CURRENT_SOURCE_DIR}/src
            -S -emit-llvm ${_js}.cpp -o ${_ir}.ll
    COMMAND ${CMAKE_COMMAND} -DIN=${_ir}.ll -DOUT=${_ir}.fma.ll -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/wasm_fma.cmake
    COMMAND ${CMAKE_CXX_COMPILER} -O2 -c ${_ir}.fma.ll -o ${_ir}.o
    DEPENDS ${_js}.cpp ${_js}.h ${CMAKE_CURRENT_SOURCE_DIR}/cmake/wasm_fma.cmake
    COMMENT "js_math with fused multiply-adds" VERBATIM)
  set_source_files_properties(src/rom/js_math.cpp PROPERTIES HEADER_FILE_ONLY ON)
  target_sources(fnero_sim PRIVATE ${_ir}.o)
elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64)$")
  set_source_files_properties(src/rom/js_math.cpp PROPERTIES COMPILE_OPTIONS -mfma)
endif()
foreach(lib fnero_audio fnero_render fnero_ui)
  get_target_property(_t ${lib} TYPE)
  if(_t STREQUAL "INTERFACE_LIBRARY")
    set(_vis INTERFACE)
  else()
    set(_vis PUBLIC)
  endif()
  if(lib STREQUAL "fnero_audio")
    target_link_libraries(${lib} ${_vis} fnero_sim spc SDL3::SDL3)
  elseif(lib STREQUAL "fnero_render")
    target_link_libraries(${lib} ${_vis} fnero_sim fnero_shaders imgui SDL3::SDL3 glm::glm)
  else()
    target_link_libraries(${lib} ${_vis} fnero_render fnero_audio imgui)
  endif()
endforeach()

# --- UI fonts (SIL OFL 1.1), embedded into fnero_ui (Task 8) ----------------------------------------
# Orbitron (display) and JetBrains Mono (mono). Bundled in assets/fonts (static
# weights, because ImGui's stb_truetype only renders the default instance of a variable font; sources
# and licences in assets/fonts/README.md). Each TTF becomes a generated header.
set(_font_headers)
foreach(_name orbitron_medium orbitron_bold orbitron_black jbmono_regular jbmono_bold jbmono_extrabold)
  set(_ttf ${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/${_name}.ttf)
  set(_hdr ${CMAKE_CURRENT_BINARY_DIR}/generated/fonts/font_${_name}.h)
  add_custom_command(OUTPUT ${_hdr}
    COMMAND ${CMAKE_COMMAND} -DID=font_${_name} -DIN=${_ttf} -DOUT=${_hdr}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_font.cmake
    DEPENDS ${_ttf} ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_font.cmake
    COMMENT "Font ${_name}" VERBATIM)
  list(APPEND _font_headers ${_hdr})
endforeach()
add_custom_target(fnero_font_gen DEPENDS ${_font_headers})
add_dependencies(fnero_ui fnero_font_gen)
target_include_directories(fnero_ui PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/generated)

add_executable(fnero src/app/main.cpp)
target_link_libraries(fnero PRIVATE fnero_ui)  # fnero_ui brings render, audio and sim
if(EMSCRIPTEN)
  # web/index.html is the page; fnero.js and fnero.wasm sit next to it. -sASYNCIFY: see -fexceptions above.
  # No baked host ROM path in the published browser binary (the user drops or picks a ROM).
  target_compile_definitions(fnero PRIVATE "FNERO_DEFAULT_ROM=\"\"")
  set_target_properties(fnero PROPERTIES SUFFIX .js)
  target_link_options(fnero PRIVATE -sASYNCIFY -sASYNCIFY_STACK_SIZE=1048576 -sSTACK_SIZE=4MB
    -sALLOW_MEMORY_GROWTH -sINITIAL_MEMORY=256MB -sENVIRONMENT=web)
  configure_file(web/index.html ${CMAKE_CURRENT_BINARY_DIR}/index.html COPYONLY)
  configure_file(assets/icon.svg ${CMAKE_CURRENT_BINARY_DIR}/icon.svg COPYONLY)
else()
  target_compile_definitions(fnero PRIVATE "FNERO_DEFAULT_ROM=\"${FNERO_DEFAULT_ROM}\"")
endif()

file(GLOB FNERO_TOOL_SRC CONFIGURE_DEPENDS src/tools/*.cpp)
if(FNERO_TOOL_SRC AND NOT EMSCRIPTEN)
  add_executable(fnero_export_vox ${FNERO_TOOL_SRC})
  target_link_libraries(fnero_export_vox PRIVATE fnero_render)
  target_compile_definitions(fnero_export_vox PRIVATE "FNERO_DEFAULT_ROM=\"${FNERO_DEFAULT_ROM}\"")
endif()

# --- Tests ----------------------------------------------------------------------
enable_testing()
file(GLOB FNERO_TEST_SRC CONFIGURE_DEPENDS tests/*.cpp)
if(EMSCRIPTEN)  # Node has no browser window for SDL's GPU test.
  list(REMOVE_ITEM FNERO_TEST_SRC ${CMAKE_CURRENT_SOURCE_DIR}/tests/fog_fluid_test.cpp)
endif()
add_executable(fnero_tests ${FNERO_TEST_SRC})
target_link_libraries(fnero_tests PRIVATE doctest::doctest fnero_ui)
target_compile_definitions(fnero_tests PRIVATE "FNERO_DEFAULT_ROM=\"${FNERO_DEFAULT_ROM}\"")
add_test(NAME fnero_tests COMMAND fnero_tests)
if(EMSCRIPTEN)  # runs under Node (node build/fnero_tests.js -tc=...), reading files straight from disk
  target_link_options(fnero_tests PRIVATE -sASYNCIFY -sSTACK_SIZE=4MB -sALLOW_MEMORY_GROWTH -sENVIRONMENT=node
    -sNODERAWFS -sEXIT_RUNTIME)
endif()
