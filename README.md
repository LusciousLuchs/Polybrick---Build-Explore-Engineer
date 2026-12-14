# PolyBrick

**Build. Explore. Engineer.** A brick-building sandbox by OAB Foundry, built on the
[Foundry](https://github.com/LusciousLuchs/Foundry-Engine) engine.

PolyBrick uses real toy-scale bricks (8 mm stud pitch) with its own figures and branding. One construction engine serves
Creative, Career, Free Roam, Survival and Multiplayer, and the sandbox is meant to work as a framework for building more games.

- [docs/GAME_SPEC.md](docs/GAME_SPEC.md): the game specification.
- [docs/SURVIVAL_SPEC.md](docs/SURVIVAL_SPEC.md): the expanded survival mode specification.
- [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md): how the game is built: technology, modules, data structures, roadmap.
- [docs/PHASE1_PLAN.md](docs/PHASE1_PLAN.md): the step-by-step plan for Phase 1, the construction foundation.

## Play

Download the newest build from the [Releases page](https://github.com/LusciousLuchs/Polybrick---Build-Explore-Engineer/releases):

- **Windows 10/11:** `PolyBrick-<version>-setup.exe` (installs for your user, no admin), or the `-windows.zip`.
- **Linux:** `sh PolyBrick-<version>-linux.run` installs the game and a `polybrick` launcher that runs it with Wine
  and keeps it updated. Steam/Proton also works with `polybrick.exe` from the zip.

The game updates itself: it checks the latest release at start-up and installs a newer one when you restart.

The title screen offers **survival** (a generated world: gather, craft at workstations from stone to steel, build with the parts
you make, hunt with swords, maces, spears, bows, slings and javelins, wear armour from hide to steel plate and carry a
shield, avoid or tame the wildlife, eat a varied diet, stay watered and warm) and **creative building**, where you walk or fly around your build (or switch to an orbit camera). The controls are the same
in both, and every key can be changed in Settings > Controls, which has a search box. Press F1 in either to see the keys. Survival worlds are
kept in `Documents\PolyBrick\Worlds`, one folder per world.

## Platform

Windows x64 only. Linux and Steam Deck players run the Windows build through Wine or Proton. There is no native Linux or console build.

Graphics: any card that supports Vulkan 1.3, Direct3D 12, Direct3D 11 or OpenGL 3.3. The game uses the first of those that
starts; **Settings > Display > Graphics API** picks one (after a restart), and `--gfx vulkan|d3d12|d3d11|opengl` does the
same for one run.

## Layout

| Folder | What's in it |
|---|---|
| `external/foundry` | The Foundry engine (git submodule) |
| `src/core` | `pb_core`, the construction core: lattice, part library, scene and connections, commands, blueprints |
| `src/net` | `pb_net`: wire format, authoritative server, client replica, loopback session |
| `src/world` | `pb_world`: seeded world generation (biomes, terrain, trees and rocks), editable terrain, terrain meshing |
| `src/survival` | `pb_survival`: survival rules: items, workstations, crafting processes, inventory, needs, world state, saves |
| `src/life` | `pb_life`: wildlife: species, behaviour, regional spawning, hits |
| `src/game` | The survival game client (first person, interface) and the main menu |
| `src/editor` | The build mode editor and part snapping (`Placer`) |
| `src/render` | The brick, terrain, nature and creature renderers, and hit effects |
| `src/app` | `main.cpp`, settings, file locations, the auto-updater |
| `data` | The base data pack: parts, connectors, materials, colours; `data/world` (nature) and `data/survival` (items, workstations, processes), `data/life` (species) |
| `packaging` | Icon, installers (NSIS, Linux launcher), `package.sh`, release notes |
| `tests` | Unit tests |
| `art/bricks` | The brick kit: one Blender Geometry Nodes generator, 41 standard parts, `.glb` and `.obj` exports |
| `art/figures` | Three original figure designs, with a web viewer |
| `art/nature` | Trees, plants, rocks, ore and workstations, built by a Blender script |
| `art/creatures` | Twelve brick-built animals in moving parts, and hit-effect pieces, built by a Blender script |
| `art/weapons` | Held tools, weapons and shields, arrows, darts and sling stones, built by a Blender script |
| `scenes` | Foundry scene files (`.fscene`) |
| `tools` | Helper scripts, such as a Blender preview of a scene |
| `docs` | Spec and architecture |

## Building

Clone with the engine:

```
git clone --recurse-submodules https://github.com/LusciousLuchs/Polybrick---Build-Explore-Engineer
```

(Already cloned? Run `git submodule update --init`.)

**Windows (the shipping build):** CMake 3.24+ and a C++20 compiler (Visual Studio 2022 or MinGW-w64).

```
cmake -S . -B build
cmake --build build --config Release
ctest --test-dir build -C Release
```

**From Linux, cross-compiling for Windows:** needs `g++-mingw-w64-x86-64-posix`, plus `wine` to run tests.

```
cmake -S . -B build-win -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_TOOLCHAIN_FILE=external/foundry/cmake/mingw-gcc-toolchain.cmake
cmake --build build-win
wine build-win/core_tests.exe
```

If Wine 9.0 on Ubuntu crashes at start with `free(): invalid pointer`, create its runtime folder first:
`mkdir -p /run/user/$(id -u) && chmod 700 /run/user/$(id -u)`.

Run the game from the build folder with `build-win/polybrick.exe` (it finds `data/` in a parent folder). Useful
options: `--fresh` (welcome model, no autosave or update check), `--load file.pbb`, `--frames N --shot out.png`,
`--gfx d3d11` (graphics API for this run).

The pure-C++ parts (`pb_core`, `pb_net`, the snapping and their tests) also build natively on Linux for quick checks. That's a development
convenience, not a supported platform.

## Art

3D models are made in Blender by headless build scripts that sit next to their `.blend` files:

```
blender -b -P art/bricks/build_bricks.py
blender -b -P art/figures/build_figures.py
blender -b -P art/weapons/build_weapons.py
```

See each folder's README. The scripts need Blender 4.2 LTS.

## Releasing

Raise the version in `CMakeLists.txt` (`project(PolyBrick VERSION 0.3.0 ...)`), add release notes in
`packaging/release-notes/v0.3.0.md`, and push. GitHub Actions (`.github/workflows/release.yml`) then runs the tests,
builds the game, the zip, both installers and checksums, and publishes them as release `v0.3.0` on this repository.
Pushes that don't change the version publish nothing. Pushing a tag `v0.3.0` works too.

To build the same files locally: `packaging/package.sh 0.3.0 build-win/polybrick.exe dist` (needs `nsis`,
`makeself` and `zip`).
