# fnero C++ / SDL3 rewrite — design

Approved 2026-12-28. Full parity with the TypeScript game, which it replaces.

## Layout and build
- Developed in `cpp/`; the TS game stays as the parity reference until the port runs and all tests pass, then `cpp/` moves to the repo root and the TS sources are deleted (confirm with the user first: other threads edit `src/`).
- CMake ≥ 3.25, C++20, Ninja. FetchContent only: SDL3 `release-3.4.22`, glslang + SPIRV-Cross `vulkan-sdk-1.4.370.0`, Dear ImGui `v1.93.1`, glm `1.0.3`, doctest `v2.5.3`.
- Blargg SPC sources (`public/spc/source`, LGPL-2.1+) build as a static lib `spc`.
- Targets: `fnero` (game), `fnero_tests` (CTest), `fnero_export_vox` (replaces `npm run export:vox`).
- ROM: CLI arg, else `rom/F-Zero (Europe).sfc` next to the repo/binary, else drop file on window. Gitignored.

## Modules (1:1 with the TS files, snake_case)
- `sim/` — `rom/` + `engine/`: parser, machine sprites, physics, course, wall collision, hull contact, race, opponent pool, CPU driver. Plain structs and free functions, fixed-width ints, no dependencies except the standard library. Must stay bit-exact with the TS version.
- `audio/` — `Snes_Spc` driven from an `SDL_AudioStream` callback on the audio thread; ports `fzeroAudio`, `raceSound`, `spcPlayer`. Game → audio cues through a lock-free SPSC queue.
- `gfx/` — thin SDL_GPU layer: device, buffers, textures, pipelines, render targets. Shaders are GLSL 450, compiled at build time with glslang → SPIR-V → SPIRV-Cross → MSL, embedded in the binary; backend chosen at runtime (Metal / Vulkan / D3D12 via SPIR-V where supported).
- `render/` — replacements for the three.js features in use (PBR shader standing in for MeshStandard/Physical, hemisphere + directional + spot/point lights, prefiltered environment instead of PMREM, instanced boxes, basic unlit), plus 1:1 ports of voxel mesher, sprite hull, machine hulls, voxel machines, environment, venue motion, light beams, thrusters, particles, race poses, fog fluid (compute), post FX (HDR → volume march/resolve → Unreal-style bloom → tonemap/output).
- `ui/` — Dear ImGui (SDL3 + SDLGPU3 backends), custom theme and fonts: menus (GP / Practice tabs, track grid with thumbnails, machine turntable rendered to texture, stats, Hz, mute), HUD on the draw list (rank, lap, S-Jet slots, power bar, speed, time, best, banners, pills, minimap), pause and result screens.
- `game/` — SDL3 keyboard + gamepad with the README bindings; main loop with fixed 50/60 Hz sim ticks and interpolated rendering at display rate (vsync).

## Tests
All nine vitest suites ported to doctest with identical assertions against the same ROM (`public/rom/F-Zero (Europe).sfc` until the move, `rom/` after). The Snes9x reference comparisons are the parity proof for the simulation; render tests cover pose/jet/particle/rudder logic, not pixels. `audio.test` runs the native SPC instead of wasm.

## Visual parity
Judged by eye: chase-camera captures of all four machines in cruise and boost and the menu, against the TS build. Any odd pixel is a bug until explained; read back the HDR target for NaN.

## Out of scope
Nothing from the TS feature set. New features are not added.
