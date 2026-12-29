# Included by CMakeLists.txt in the browser build: ImGui's SDL_GPU backend has shaders for Vulkan,
# D3D12 and Metal only. Writes a copy of it with a WebGPU branch (the same two shaders in WGSL, SDL's
# WebGPU binding layout) and sets FNERO_IMGUI_SDLGPU3 to that copy.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${FNERO_IMGUI_SDLGPU3})
file(READ ${FNERO_IMGUI_SDLGPU3} src)
string(REPLACE "\r\n" "\n" src "${src}")
set(marker "#ifdef __APPLE__\n    else\n    {")
string(FIND "${src}" "${marker}" at)
if(at EQUAL -1)
  message(FATAL_ERROR "cmake/imgui_webgpu.cmake: imgui_impl_sdlgpu3.cpp changed, update the patch")
endif()
set(branch [=[
    else if (strcmp(driver, "webgpu") == 0)  // fnero: cmake/imgui_webgpu.cmake
    {
        static const char wgsl_vertex[] = R"(
struct UBO { uScale: vec2f, uTranslate: vec2f };
@group(1) @binding(0) var<uniform> ubo: UBO;
struct Out { @builtin(position) pos: vec4f, @location(0) color: vec4f, @location(1) uv: vec2f };
@vertex fn main(@location(0) aPos: vec2f, @location(1) aUV: vec2f, @location(2) aColor: vec4f) -> Out {
  var o: Out;
  o.color = aColor;
  o.uv = aUV;
  o.pos = vec4f(aPos * ubo.uScale + ubo.uTranslate, 0.0, 1.0);
  o.pos.y = -o.pos.y;
  return o;
})";
        static const char wgsl_fragment[] = R"(
@group(2) @binding(0) var sTexture: texture_2d<f32>;
@group(2) @binding(1) var sSampler: sampler;
@fragment fn main(@location(0) color: vec4f, @location(1) uv: vec2f) -> @location(0) vec4f {
  return color * textureSample(sTexture, sSampler, uv);
})";
        vertex_shader_info.format = SDL_GPU_SHADERFORMAT_WGSL;
        vertex_shader_info.code = (const Uint8*)wgsl_vertex;
        vertex_shader_info.code_size = sizeof(wgsl_vertex) - 1;
        fragment_shader_info.format = SDL_GPU_SHADERFORMAT_WGSL;
        fragment_shader_info.code = (const Uint8*)wgsl_fragment;
        fragment_shader_info.code_size = sizeof(wgsl_fragment) - 1;
    }
]=])
string(REPLACE "${marker}" "${branch}${marker}" src "${src}")
set(FNERO_IMGUI_SDLGPU3 ${CMAKE_CURRENT_BINARY_DIR}/generated/imgui_impl_sdlgpu3.cpp)
file(WRITE ${FNERO_IMGUI_SDLGPU3}.tmp "${src}")
file(COPY_FILE ${FNERO_IMGUI_SDLGPU3}.tmp ${FNERO_IMGUI_SDLGPU3} ONLY_IF_DIFFERENT)
