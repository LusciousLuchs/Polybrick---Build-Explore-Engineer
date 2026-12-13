# Notes for Claude

PolyBrick is a brick-building sandbox game on the Foundry engine (`external/foundry`, a git submodule).
Read `docs/ARCHITECTURE.md` before changing how modules fit together.

## Platform

Windows x64 only; Linux players use Proton. Don't add native Linux, macOS or console code paths.
Cross-compile with `external/foundry/cmake/mingw-gcc-toolchain.cmake` and run Windows builds under Wine to test them.
`pb_core` tests also build natively, for speed.

## Module rules

- Lower layers never include higher ones: `pb_core` (construction) knows nothing of world, life, economy or survival.
- Every change to the world is a validated command, so it can be saved, undone and replicated.
- Lattice positions are integers: ticks for parts (0.8 mm at toy scale: stud = 10, plate = 4), stud × plate cells for terrain. See `src/core/Lattice.hpp`.
- Engine features that any game could use belong in Foundry, not here.

## 3D models

Make 3D models (characters, bricks, props, scenes) in Blender, not as hand-written mesh code in the engine or a web page.

- Drive Blender headless with a build script: `blender -b -P <script>.py`.
- Keep the `.blend` file and the script next to each other under `art/`.
- Export `.glb` files for the engine and for viewers.
- If Blender is missing, install the current LTS from download.blender.org and check its SHA-256 before using it.

See `art/figures/build_figures.py` for the pattern.

## Branding

No LEGO names, logos or minifigure shapes. Studs carry the OAB mark; figures are our own designs (`art/figures`).
