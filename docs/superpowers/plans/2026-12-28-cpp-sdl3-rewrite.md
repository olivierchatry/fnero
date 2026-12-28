# fnero C++ / SDL3 Rewrite Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Replace the TypeScript/three.js fnero game with a C++20 / SDL3 (SDL_GPU) build at full feature parity.

**Architecture:** A dependency-free simulation library (`fnero_sim`) ported 1:1 from `src/rom` + `src/engine` and proven bit-exact by the ported vitest suites; a native SPC audio thread; an SDL_GPU renderer with GLSL 450 shaders compiled at build time to SPIR-V and MSL; Dear ImGui for menus and HUD.

**Tech Stack:** CMake ≥ 3.25 + Ninja, C++20, SDL3 3.4.22, glslang/SPIRV-Cross vulkan-sdk-1.4.370.0, Dear ImGui v1.93.1, glm 1.0.3, doctest v2.5.3.

**Spec:** `docs/superpowers/specs/2026-12-28-cpp-sdl3-rewrite-design.md`

## Global Constraints

- All new code lives under `cpp/` until Task 11. Never edit or delete anything outside `cpp/` (other agent threads are editing `src/` concurrently).
- Dependencies come only from CMake FetchContent with the exact tags above. No system packages (Homebrew SDL3 must not be picked up).
- The TS file is the spec for its C++ port. Port 1:1: same algorithms, constants, order of operations, and identifier names (types PascalCase, functions/fields camelCase as in TS), inside `namespace fnero`. File names are snake_case mirrors: `src/engine/fzeroPhysics.ts` → `cpp/src/engine/fzero_physics.{h,cpp}`.
- TS string-literal unions → `enum class` with the same member spellings (`GameMode::grand_prix`). `T | null` → `std::optional<T>` or nullable pointer. Records/Maps → `std::vector`/`std::array`/`std::unordered_map`.
- JS numeric semantics must be reproduced exactly: TS `number` is a double. Where TS uses `| 0`, `>>`, `<<`, `&`, `^`, use `int32_t` (`>>>` → `uint32_t`). `Math.round(x)` = `std::floor(x + 0.5)`. `Math.trunc` = `std::trunc`. Keep `double` wherever TS keeps fractional values; do not switch to float in the simulation.
- Tests: doctest, one file per vitest suite (`tests/physics.test.ts` → `cpp/tests/physics_test.cpp`), identical inputs and assertions. ROM path comes from env `FNERO_ROM`, defaulting to the compile definition `FNERO_DEFAULT_ROM` = absolute path of `public/rom/F-Zero (Europe).sfc`.
- Build: configure your own build dir `cpp/build-<task>` with `cmake -S cpp -B cpp/build-<task> -G Ninja -DCMAKE_BUILD_TYPE=Release` (CMake reuses the dependency sources already fetched into `cpp/.deps`, so this configures offline; a full build takes ~15 s). Never touch `cpp/build/` or `cpp/.deps/*-build` (the orchestrator's tree). Run tests with `ctest --test-dir cpp/build-<task> --output-on-failure` or the test binary directly.
- No git commits (the user commits). No new dependencies.

---

### Task 0: Build skeleton (orchestrator)

**Files:** Create `cpp/CMakeLists.txt`, `cpp/cmake/shaders.cmake`, `cpp/src/app/main.cpp`, `cpp/shaders/clear.{vert,frag}`, `cpp/tests/smoke_test.cpp`; modify root `.gitignore` (add `cpp/build*/`, `cpp/.deps/`).

**Produces:**
- Library targets: `spc` (blargg sources from `public/spc/source`, copied to `cpp/third_party/spc`), `fnero_sim` (glob `cpp/src/rom/*.cpp cpp/src/engine/*.cpp`), `fnero_audio`, `fnero_render` (glob `cpp/src/gfx/*.cpp cpp/src/render/*.cpp`), `fnero_ui`; executables `fnero`, `fnero_tests`, `fnero_export_vox`. Globs use `CONFIGURE_DEPENDS` so tasks add files without touching CMake.
- `fnero_add_shaders(<target> <glsl files...>)`: each `foo.frag` → `foo.frag.spv` (glslang `-V --target-env vulkan1.0`) → `foo.frag.msl` (spirv-cross `--msl --msl-version 20100 --msl-decoration-binding`) → generated header `shaders/foo_frag.h` with `inline constexpr unsigned char foo_frag_spv[]` and `inline constexpr char foo_frag_msl[]`. All `*.vert|*.frag|*.comp` under `cpp/shaders/` are compiled automatically.
- SDL_GPU binding convention (SDL3 docs): vertex/fragment: set 0 (vertex) / set 2 (fragment) = sampled textures then storage; set 1 / set 3 = uniform buffers. Compute: set 0 = sampled + read-only storage, set 1 = read-write storage, set 2 = uniforms. MSL entry point is `main0`.

- [ ] Write CMake with FetchContent for all deps; build glslang standalone + spirv-cross CLI as host tools.
- [ ] `fnero` opens an SDL_GPU window, clears, draws a shader triangle and the ImGui demo window.
- [ ] `fnero_tests` runs one doctest that reads the ROM size.
- [ ] Verify: configure + build + `ctest` pass; app runs 3 s and exits cleanly with `--frames 180`.

### Task 1: ROM parser and machine sprites

**Files:** `cpp/src/rom/fzero_rom_parser.{h,cpp}`, `cpp/src/rom/machine_sprites.{h,cpp}`; tests `cpp/tests/rom_parser_test.cpp`, `cpp/tests/machine_sprites_test.cpp`.
**Ports:** `src/rom/fzeroRomParser.ts`, `src/rom/machineSprites.ts`, `src/render/spriteHull.ts`, `src/render/machineHulls.ts` (the engine's hull contact needs them; they go to `cpp/src/rom/{sprite_hull,machine_hulls}.*` so they build into `fnero_sim`), `tests/romParser.test.ts`, `tests/machineSprites.test.ts`.
**Produces:** `Hull`, `Jet`, `VoxelGrid`, `HullPart`, `sculptHull`, `machineHull`, `hullParts`, `bankLift`, `MACHINE_WIDTH`, `JUMP_SCALE`, `FZeroRomData parseFZeroRom(std::span<const uint8_t>)` (throws `std::runtime_error` on invalid ROM, as TS throws), `RGB`, `MachinePhysics`, `Checkpoint`, `TrackMetadata`, `DecodedTrack`, `SurfaceType`, `TRACK_CATALOG`, `VENUE_NAMES`, `classifyTile`, `isTrackSurface`, `bgr555ToRgb`, `decodeMachineSprites`, `FRAME_WIDTH/HEIGHT`, `REAR/SIDE/FRONT`.
- [ ] Port the tests first, run, see them fail to compile/link.
- [ ] Port the sources; run until both suites pass.

### Task 2: Physics, course, walls, hull contact

**Files:** `cpp/src/engine/{fzero_physics,course,wall_collision,hull_contact}.{h,cpp}`; tests `physics_test.cpp`, `physics_reference_test.cpp`, `wall_collision_test.cpp`.
**Consumes:** Task 1. **Produces:** every export listed in the TS files (`RacerState`, `PlayerInput`, `RaceEvent`, `stepPlayerPhysics`, `hullHeading`, `rudderAngle`, `HullPose`, `solveHullContacts`, `courseHeading`, `advancePlayerCourse`, …).
**Note:** the engine files import each other in cycles (physics ↔ course, race ↔ cpuDriver ↔ opponentPool), so Tasks 2 and 3 are one assignment: write all headers first, then sources.
- [ ] Port tests, then sources; all three suites pass, including the 11,496-frame and 46,753-tick reference comparisons.

### Task 3: Race session, opponent pool, CPU driver

**Files:** `cpp/src/engine/{fzero_race,opponent_pool,cpu_driver}.{h,cpp}`; tests `simulation_test.cpp`, `cpu_driver_test.cpp`.
**Consumes:** Tasks 1–2. **Produces:** `RaceSession`, `createRaceSession`, `stepRaceSession`, `resolveCarCollisionsForTest`, `GameMode`, `Difficulty`, `GRAND_PRIX_FIELD_SIZE`, `LAP_RANK_CUTOFFS`, `OpponentPool`, `CpuDriver`, `cpuTarget`, `onRoad`, `mode7View`.
- [ ] Port tests, then sources; both suites pass (900-tick Mute City recording, 15-track placement search).

### Task 4: Audio

**Files:** `cpp/src/audio/{spc_player,race_sound,fzero_audio}.{h,cpp}`; test `audio_test.cpp`.
**Consumes:** Task 1 (`FZeroRomData`), `spc` lib. **Produces:** `FZeroAudioEngine` with the same public methods as the TS class, owning an `SDL_AudioStream` (opened lazily; tests drive `SpcPlayer` directly without a device). Main thread → audio thread messages (`AudioMessage`) go through a fixed-size lock-free SPSC ring.
- [ ] Port `tests/audio.test.ts` against native `SpcPlayer` (no wasm); port sources; test passes; a manual run plays menu music.

### Task 5: GPU core

**Files:** `cpp/src/gfx/*`, `cpp/shaders/{pbr,basic,instanced,bloom_*,tonemap}.*`.
**Consumes:** Task 0. **Produces:** `gfx::Device` (window, swapchain, frame begin/end, command buffer), `gfx::Buffer`, `gfx::Texture`, `gfx::RenderTarget` (HDR `R16G16B16A16_FLOAT` + depth), `gfx::Pipeline` builder, `gfx::Mesh` (positions, normals, colors, uvs, indices), `gfx::InstancedMesh` (per-instance mat4 + color, like `THREE.InstancedMesh.setMatrixAt/setColorAt`), `gfx::Camera` (perspective, three.js conventions: right-handed, -Z forward, Y up), `gfx::StandardMaterial` (color, emissive, roughness, metalness, vertexColors, transparent, opacity — the fields the TS code sets on MeshStandard/Physical), lights (hemisphere, directional, spot, point), a prefiltered environment map, `gfx::Bloom` (three's UnrealBloomPass: 5-mip blur, strength/radius/threshold), ACES filmic tonemap + sRGB output matching three's `OutputPass`, ImGui SDL_GPU render hook.
- [ ] Demo scene in `fnero --gfx-demo`: lit spinning instanced boxes with bloom; capture a screenshot to `cpp/build-*/gfx_demo.png` (`--screenshot`), check it has no NaN/black pixels.

### Task 6: Machines, poses, thrusters, particles

**Files:** `cpp/src/render/{voxel_mesher,voxel_machines,race_poses,thrusters,voxel_particles}.*` + their shaders; test `render_test.cpp`.
**Consumes:** Tasks 1–3, 5. **Ports:** `voxelMesher.ts`, `voxelMachines.ts`, `racePoses.ts`, `thrusters.ts`, `voxelParticles.ts`, `tests/render.test.ts`.
- [ ] Port test, then sources; render suite passes. Thruster shaders port 1:1 from the TS GLSL strings.

### Task 7: Venues, beams, fog, post FX

**Files:** `cpp/src/render/{voxel_environment,venue_motion,light_beams,fog_fluid,post_fx}.*` + shaders (fog fluid passes as compute shaders).
**Consumes:** Tasks 1, 5. **Ports:** `voxelEnvironment.ts`, `venueMotion.ts`, `lightBeams.ts`, `fogFluid.ts`, `postFx.ts`.
- [ ] `fnero --venue-demo <trackIndex>`: free-fly camera around any of the 15 tracks with environment, beams, fog and post FX; screenshot each venue style; no NaN.

### Task 8: Scene, game loop, input, UI

**Files:** `cpp/src/render/voxel_scene.*`, `cpp/src/game/input_manager.*`, `cpp/src/ui/{menu,hud,minimap,machine_preview,theme}.*`, `cpp/src/app/main.cpp`, bundled font in `cpp/assets/`.
**Consumes:** everything. **Ports:** `voxelScene.ts`, `inputManager.ts`, `minimap.ts`, `machinePreview.ts`, `main.ts`, `styles.css` (colors, typography, layout intent).
- [ ] Full game flow: ROM load (CLI / default path / drop), menu, GP + practice, 50/60 Hz, cameras, pause, results, mute, restart. Fixed-tick loop with interpolation as in `main.ts`.

### Task 9: VOX exporter

**Files:** `cpp/src/tools/export_vox.cpp`. **Ports:** `scripts/exportMachines.ts`. Same CLI: `fnero_export_vox [rom] [outdir]`, default `exports/vox/`. Output files byte-identical to the TS exporter.

### Task 10: Parity review

- [ ] Side-by-side captures vs. the TS build (chase cam, four machines, cruise + boost, menu); fix discrepancies; read back HDR for NaN.
- [ ] Profile: sustained display-rate frame time on the M5 Pro, sim tick cost.

### Task 11: Replace the TS game (ask the user first)

- [ ] Move `cpp/*` to the repo root, move the ROM default to `rom/`, delete `src/`, `tests/*.ts`, `index.html`, `package*.json`, `tsconfig.json`, `vite.config.ts`, `public/spc/*.wasm|bridge.cpp|build.sh`, `scripts/`; rewrite README for CMake.

### Task 12: Finer voxels (user request, 2026-12-28)

User chose "track + machines". Beyond TS parity, C++ only.
- Track: one voxel per SNES pixel (8×8 per Mode 7 tile instead of 2×2), coloured from the real tile graphics (`DecodedTrack` tile pixels + BGR555 track palette); rails, hazards and the stepped profile keep their world-space dimensions. `TILE_WORLD_SIZE` unchanged; the per-tile subdivision is a single constant.
- Machines: hull voxel grid doubled (50×62×24, unit halved), silhouettes sampled at half-pixel steps with smoothing between the sprite views; jets, rudders and hinges stay in the same world positions.
- Venue props scaled to match where they are voxel-built.
- Collision and contact keep using the current 25×31×12 hull (`hullContact`, `opponentPool`, `wallCollision`): all Snes9x reference tests and `render_test` stay green; tests that pin visual mesh output get new expected values with a comment.
- `fnero_export_vox` keeps exporting the original-resolution hulls (byte-identical to TS), unless a `--fine` flag is passed.
- Verify: chase-cam screenshots on 3 venues, all 4 machines, cruise and boost; frame time at display rate on the M5 Pro not worse than 1.5× before; NaN check.
