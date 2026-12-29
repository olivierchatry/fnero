<img src="assets/icon.svg" width="64" height="64" alt="">

# fnero — F-Zero SNES 3D Voxel Edition

A 3D voxel adaptation of **F-Zero (SNES)** driven by `F-Zero (Europe).sfc`.

All 15 tracks (Knight, Queen, and King Leagues), Mode 7 tilemaps, 8×8 tile graphics, BGR555 track & sprite palettes, closed checkpoint splines, trig/magnet LUTs, and exact per-machine physics tables are parsed straight from the SNES cartridge ROM at runtime.

It also plays **BS F-Zero Grand Prix 2**, the 1997 Satellaview game, from its own ROM: five courses in the Ace League, four other machines, and practice races against a rival, alone or against a recorded ghost.

## Quick Start

Ready-made builds for Windows, macOS and Linux are on the [releases page](../../releases). To build it yourself, you need CMake 3.25+, Ninja and Clang. The first configure downloads SDL3, Dear ImGui, glm and the shader compilers. On Linux, install the packages listed in [build.yml](.github/workflows/build.yml) first.

```bash
cmake -S . -B build -G Ninja
cmake --build build
build/fnero
```

On Linux and Windows, add `-DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++` to the first command. Other compilers do not reproduce the simulation bit for bit.

Put your cartridge file at `rom/F-Zero (Europe).sfc`. Git ignores it. You can also pass a path (`build/fnero path/to/game.sfc`), set `FNERO_ROM`, use the menu's Load ROM button or drop the file onto the window. The European release is the one covered by most of the tests.

Put a BS F-Zero Grand Prix 2 dump (`.smc` or `.sfc`) in the same `rom/` folder and press `Tab` on the title screen to switch games. Each game keeps its own machines, courses, menus and records. It runs at 60 Hz. Beat a ghost in practice and your run becomes the new ghost, as on the original.

### In the browser

The game also runs in a browser with WebGPU (recent Chrome or Edge, Safari 26, Firefox 141+ on Windows): GitHub Actions publishes `main` to this repository's GitHub Pages site. Drop your ROM onto the page or click to browse. Nothing is uploaded, and the page forgets the ROM and your records when you close it.

To build it, you need [Emscripten](https://emscripten.org) 7.0.5, [naga](https://crates.io/crates/naga-cli) (`cargo install naga-cli --version 31.0.1 --locked`), and the native build above for its shader compilers.

```bash
emcmake cmake -S . -B build-web -G Ninja "-DCMAKE_PROGRAM_PATH=$PWD/build/_deps/glslang-build/StandAlone;$PWD/build/_deps/spirv_cross-build"
cmake --build build-web --target fnero fnero_tests
python3 -m http.server -d build-web   # then open http://localhost:8000
```

It uses SDL's 3.5 preview, the first with a WebGPU backend, and gives up threads, hardware shadow filtering and anisotropic filtering. Run `node build-web/fnero_tests.js` to check the simulation bit for bit with your ROM. The Node build omits the GPU test and the threaded part of the file dialog test.

The browser build links the [SPC700/DSP emulator](third_party/spc/README.md) (© 2004–2007 Shay Green, [LGPL 2.1 or later](third_party/spc/COPYING.LESSER)). The [matching source archive](https://olivierchatry.github.io/fnero/fnero-source.zip) includes the build scripts. To relink, replace the emulator in `third_party/spc` and rebuild as above.

The European ROM defaults to **50 Hz PAL**. The menu also offers 60 Hz, which runs the same simulation ticks 20% faster. Rendering interpolates between ticks at the display refresh rate. Rev shortly before the green signal for a quick start. Holding the throttle for the full countdown overheats the engine.

## Tests and tools

- `ctest --test-dir build --output-on-failure` runs the parser, physics, AI, audio and rendering tests. They need the European ROM. The [Satellaview tests](tests/satellaview_test.cpp) also look for `rom/BS F-Zero Grand Prix 2.smc` (or the path in `FNERO_BS_ROM`) and are skipped without it.
- `build/fnero_export_vox [--fine] [rom] [output-folder]` writes the four ships as editable MagicaVoxel files, to `exports/vox/` by default. Rerunning replaces those files. `--fine` exports the double-resolution hulls drawn in the game.
- [GitHub Actions](.github/workflows/build.yml) builds macOS (Apple silicon), Linux, Windows and the browser on every push to `main` and every pull request, and attaches the binaries to the run. Each push to `main` also deploys the browser build to GitHub Pages. Pushing a tag that starts with `v` also publishes them as a release. The ROM is not in the repository, so only the tests that do without it run there.

## Layout

| Folder | Contents |
| --- | --- |
| `src/app`, `src/game`, `src/ui` | Main loop, input, championship, menus and HUD |
| `src/rom`, `src/engine` | ROM parser and race simulation |
| `src/render`, `src/gfx`, `shaders` | Voxel renderer, SDL_GPU layer and GLSL shaders (compiled to SPIR-V and Metal at build time, and WGSL for the browser) |
| `src/audio`, `third_party/spc` | Sound driver and SPC700 emulator |
| `web` | Page of the browser version |
| `src/tools`, `tests`, `cmake`, `assets` | VOX exporter, tests, build scripts, fonts and icon |

## Controls

| Action | Keyboard | Gamepad |
| --- | --- | --- |
| Accelerate | `W` / `↑` / `Z` | `A` / `R2` |
| Brake | `S` / `↓` / `X` | `X` / `L2` |
| Steer | `A` `D` / `←` `→` | Left Stick / D-Pad |
| L / R Bank & Crab-Strafe | `Q` / `E` (or `[` / `]`) | `L1` / `R1` |
| S-Jet Boost (earned per lap) | `Space` / `Shift` | `B` / `Y` |
| Airborne Glide (extend jump & soft land) | Hold `S` / `↓` | Down |
| Airborne Dive | `F` / `Ctrl` | Up |
| Cycle Camera (`Chase` / `Classic` / `Cockpit`) | `C` | — |
| Restart Track | `R` | — |
| Mute Audio | `M` | — |
| Change Game (title screen) | `Tab` | — |
| Pause (after the green light) | `Enter` / `Esc` / `P` | Start |

## Cartridge data and verification

- The parser decodes all 15 tracks, including variant patches, alternate routes and the writable tile rows used for minefields.
- The [sprite decoder](src/rom/machine_sprites.cpp) reads 13 full-size views of each playable machine from banks `$08–$0B`. The [hull generator](src/rom/sprite_hull.cpp) combines their silhouettes, samples the cartridge colors and locates thrusters in the rear view. Races draw them at double resolution; collisions and the MagicaVoxel exporter use the original grid. Editing an exported file leaves the game unchanged.
- Music and effects use the sound driver and samples in the loaded ROM. The [SPC700 and DSP emulator](third_party/spc/README.md) runs on SDL's audio thread. The game sends engine, impact and race cues to the driver. Rank changes must settle before they trigger a chime.
- The four machines use separate acceleration, speed, steering, grip, damage and recharge tables. [Player tests](tests/physics_reference_test.cpp) compare 11,496 frames with Snes9x recordings. They cover controlled road inputs and a continuous run with each machine.
- [Wall collisions](src/engine/wall_collision.cpp) use the tile under the machine before movement. The inner rail scrapes, the outer rail redirects momentum, and sustained contact changes the rebound angle. The [PAL regression tests](tests/wall_collision_test.cpp) cover all four player machines, a CPU impact, and 442 controlled impacts across 15 courses. They compare 46,753 ticks in total, including the Mute City I Grand Prix run from launch through the fatal hit.
- Grand Prix uses four reusable CPU slots. Three main rivals start beside the player and one bumper starts behind. The race tracks the order of the racers outside those slots, so a returning rival keeps its identity. The player can still fall to 20th and rank out. From lap two, the pool also introduces lapped traffic and explosive bumpers.
- [Opponent tests](tests/cpu_driver_test.cpp) compare all four slots and the player's rank with a 900-tick European Mute City I recording. They check a controlled overtake that brings back Fire Stingray and exercise the placement search on five-lap paths through all 15 tracks.

- BS F-Zero Grand Prix 2 keeps the European tables at other addresses. The [parser](src/rom/fzero_rom_parser.cpp) recognises the dump by its contents and copies them to the European addresses, so the race, sound and menu code read one layout. Its four ships are sculpted from its own sprites.

## Differences from the cartridge

Ship contact uses the [convex outline of each voxel hull](src/engine/hull_contact.cpp) and its height. The cartridge's camera-space test allows sprites to overlap. The 3D game checks both machines at their current heading, bank, pitch and rudder angle, then applies the cartridge damage and weight tables. It also checks the interpolated frame so a turning corner stays clear between ticks. The four playable machines have hinged rudders that follow steering. The exported models keep their neutral pose.

The [opponent pool](src/engine/opponent_pool.cpp) ports the cartridge's visibility, distance, rank and checkpoint rules. A slot stays hidden and cannot collide until its placement is accepted. The voxel game also checks for blocked or occupied landing spots. The starting stagger and frame counter use fixed values for repeatable restarts. Master uses the Expert tables.

The rail mesh sits below the hover height so a machine stays visible over the contact bands. CPU drivers retain a safeguard against driving into open gaps. The reference tests verify the recorded scenarios and do not cover every combination of jumps, vehicle contact and rail impacts.

The sprites leave depth ambiguous. The generator uses approximate viewing angles, hand-tuned guides for overlapping parts and the proportions from pages 14–17 of the [SNES manual](https://www.nintendo.co.jp/clvs/manuals/common/pdf/CLV-P-SAABE.pdf#page=15). Traffic hulls, banking, environments and cameras are custom. Jump, contact, hazard and sound timing can differ from the original. A different player trajectory can change when opponents come into range and when a slot is reused.
