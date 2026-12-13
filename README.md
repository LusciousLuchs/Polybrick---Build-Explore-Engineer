# PolyBrick

**Build. Explore. Engineer.** A brick-building sandbox by OAB Foundry, built on the
[Foundry](https://github.com/LusciousLuchs/Foundry-Engine) engine.

PolyBrick uses real toy-scale bricks (8 mm stud pitch) with its own figures and branding. One construction engine serves
Creative, Career, Free Roam, Survival and Multiplayer, and the sandbox is meant to work as a framework for building more games.

- [docs/GAME_SPEC.md](docs/GAME_SPEC.md): the game specification.
- [docs/SURVIVAL_SPEC.md](docs/SURVIVAL_SPEC.md): the expanded survival mode specification.
- [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md): how the game is built: technology, modules, data structures, roadmap.
- [docs/PHASE1_PLAN.md](docs/PHASE1_PLAN.md): the step-by-step plan for Phase 1, the construction foundation.

## Platform

Windows x64 only. Linux and Steam Deck players run the Windows build through Proton. There is no native Linux or console build.

## Layout

| Folder | What's in it |
|---|---|
| `external/foundry` | The Foundry engine (git submodule) |
| `src/core` | `pb_core`, the construction core. Today: the brick lattice (`Lattice.hpp`) |
| `tests` | Unit tests |
| `art/bricks` | The brick kit: one Blender Geometry Nodes generator, 41 standard parts, `.glb` and `.obj` exports |
| `art/figures` | Three original figure designs, with a web viewer |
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

The pure-C++ parts (`pb_core` and its tests) also build natively on Linux for quick checks. That's a development
convenience, not a supported platform.

## Art

3D models are made in Blender by headless build scripts that sit next to their `.blend` files:

```
blender -b -P art/bricks/build_bricks.py
blender -b -P art/figures/build_figures.py
```

See each folder's README. The scripts need Blender 4.2 LTS.
