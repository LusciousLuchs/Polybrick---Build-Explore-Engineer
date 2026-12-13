# Phase 1 plan: construction foundation

Phase 1 of [GAME_SPEC.md](GAME_SPEC.md) section 14, designed as [ARCHITECTURE.md](ARCHITECTURE.md) describes.
The aim, in the spec's words: "a reliable, expandable brick construction system that can eventually support everything else."

## What Phase 1 delivers

**A Windows program, `polybrick.exe`, with:**
- A 3D build space: an endless studded ground, sky and sun shadows.
- Orbit and fly cameras.
- A searchable part browser with categories and icons.
- Placement with automatic snapping: upright, upside-down and sideways.
- Rotation and deletion.
- Single, added and box selection.
- Unlimited undo and redo.
- Colours.
- Blueprint save, load and import.

**Underneath:**
- A data-driven part library.
- A connection system.
- The assembly model.
- Commands and events.
- A versioned blueprint format.
- Instanced brick rendering.

All of it is built to carry Phases 2–7 without being rewritten.

**Phase 1 is done when all of these hold:**
1. A 2,000-part build with inverted, sideways and offset parts can be saved and reloaded. It comes back identical (same state
   hash), and undoing every step returns an empty world.
2. 20,000 parts draw at 60 fps on the target PC (to be confirmed; until then, any desktop GPU from the last six years).
3. Placing a part, with snapping and checks, takes under 0.5 ms in a 20,000-part build.
4. Every step below has automated tests that pass on the Windows build, run under Wine.
5. Nothing from the list of later work below was faked with a placeholder.

**Not in Phase 1** (in the architecture, for later):
- Physics and breakage.
- Mechanical, electrical and logic parts.
- Hinge and turntable frames. The data model carries frames from day one, but only one frame per assembly is used.
- Mirroring and symmetry.
- Hiding, isolation and transparent view.
- Material choice beyond plastic and transparent plastic.
- Construction costs.
- World, characters and multiplayer.

## Core data structures (to be written in step 1.2 and 1.3)

These are the proposed C++ shapes, in `pb_core`. Field lists follow GAME_SPEC section 2 ("every part should have defined
properties...") and section 10 (blueprint contents).

```cpp
namespace pb {

// ---- Library (loaded from data packs; read-only at runtime) -------------------------------------------------------
using PartIndex = std::uint32_t;      // position in the loaded library; never saved, ids are saved instead
using ConnTypeIndex = std::uint16_t;
using ColorIndex = std::uint16_t;
using MaterialIndex = std::uint16_t;

enum class Dir : std::uint8_t { PosX, NegX, PosY, NegY, PosZ, NegZ };   // a connector's outward direction
enum class JointKind : std::uint8_t { Rigid, Revolute, Prismatic, Spherical };

struct ConnectorDef {
  ConnTypeIndex type;       // stud, anti_stud, axle, cross_hole, round_hole, pin, pin_hole, ball, socket...
  IVec3 pos;                // ticks, part-local; for a stud: the centre of its base
  Dir dir;                  // pointing out of the part
  std::uint16_t length;     // ticks along dir, for axles and holes; 0 for point connectors
};

struct ConnectionRule {     // from data/connectors.json
  ConnTypeIndex a, b;
  JointKind kind;
  float strength;           // capacity, used by physics in Phase 2
};

struct PartDef {
  std::string id;           // "pb:brick_2x4": stable and namespaced; what blueprints store
  std::string name, category;
  std::vector<std::string> tags;
  TickBox bounds;           // ticks
  std::vector<ConnectorDef> connectors;
  std::vector<TickBox> solids;  // collision: placement checks now, physics shapes later
  MeshRef body;             // body mesh without studs, with LODs
  float massGrams;          // toy scale
  std::vector<MaterialIndex> materials;  // allowed; first is default
  std::vector<ColorIndex> colors;        // allowed
  std::uint8_t strengthClass;
  CostDef cost;             // inputs for Phase 5; stored now so data needs no migration later
  PartIndex mirror;         // itself if symmetric
};

// ---- Construction model (edited, saved, replicated) ---------------------------------------------------------------
using PartId = std::uint32_t;         // stable inside an assembly, never reused; saved
using FrameId = std::uint16_t;
using AssemblyId = std::uint32_t;

struct PartInstance {
  PartId id;
  PartIndex def;
  FrameId frame;
  IVec3 pos;                // ticks in the frame
  Orientation rot;
  ColorIndex color;
  MaterialIndex material;
  std::uint8_t flags;       // hidden, locked... (later phases)
};

struct Connection {
  PartId a; std::uint16_t connA;
  PartId b; std::uint16_t connB;
  JointKind kind;
};

struct Frame {
  FrameId id, parent;       // parent = itself for the root frame
  Transform toAssembly;     // any position and rotation (Phase 3 hinges); identity in Phase 1
};

class Assembly {
  AssemblyId id_;
  WorldTransform world_;    // 64-bit position + rotation
  std::vector<Frame> frames_;
  std::vector<PartInstance> parts_;              // dense
  std::unordered_map<PartId, std::uint32_t> index_;  // id -> slot
  std::vector<Connection> connections_;
  // Indexes (derived, rebuilt on load, updated incrementally):
  //   per frame: tick position -> free connectors; spatial hash of solid boxes
  //   per part: its connections
};

// ---- Queries ------------------------------------------------------------------------------------------------------
struct PlacementResult {
  bool valid;
  std::vector<Connection> connections;   // what it would connect to
  std::vector<PartId> blockers;          // what it would intersect
};
PlacementResult evaluatePlacement(const Scene&, AssemblyId, PartIndex, FrameId, IVec3 pos, Orientation rot);

// ---- Commands, transactions, events -------------------------------------------------------------------------------
// Each command: validate(scene, rules) -> Result; apply(scene) -> inverse command; toText(); fromText().
// Phase 1 set: PlaceParts, RemoveParts, MoveParts, SetColor, SetMaterial, CreateAssembly, MergeAssemblies, SplitAssembly,
//              SetGroup, SetMeta.
// Event: PartsAdded, PartsRemoved, PartsChanged, ConnectionsChanged, AssemblyCreated/Removed/Merged/Split.

}  // namespace pb
```

**Choices in this design:**
- **Library indexes are runtime-only.** Blueprints store id strings through a table, so adding or reordering parts never
  breaks a save.
- **Part ids are counters that are never reused.** Undo, the event queue and later network messages can name a part safely,
  even after deletions.
- **Indexes are derived.** They're rebuilt on load and updated per command, so they can never disagree with what's saved.
- **Every field later phases need exists from day one,** even when Phase 1 leaves it at a default: frames, materials,
  strength, cost, mirror. Their saved format and meaning are fixed now.

## Status (v0.1.0, the first test build)

| Step | State | Notes |
|---|---|---|
| 1.0 Lattice | Done | |
| 1.1 Part library | Done | 41 parts generated from `art/bricks/catalog.py`; loader validates every file |
| 1.2 Assembly + connections | Done | Assemblies are derived from the connection graph, not stored. Raycasts are brute force over parts (fine at Phase 1 sizes; the section index comes with terrain) |
| 1.3 Commands + undo | Done | No text form of commands yet. Edits also go through `pb_net` (local server and client), ahead of plan |
| 1.4 Blueprints | Done | Format v1. No upgrade framework yet (nothing to upgrade from) |
| 1.5 Foundry instanced drawing | Not started | The renderer uses the Gunsmith lit shader that Foundry already ships, one draw per part, resident meshes |
| 1.6 Brick renderer | Done, simple | Near/far meshes, fog, studded ground. No instancing or shadows yet |
| 1.7 Editor | Done | Plus settings, auto-updater, installers and the release pipeline (not in the original plan) |
| 1.8 Hardening + exit checks | Not started | Benchmarks and the performance budgets below are still to measure |

## Steps

Each step ends with working, tested code that keeps everything before it working. The order follows dependencies. Steps
1.5 (engine rendering) and 1.1–1.4 (core) are independent, so either can go first.

```mermaid
flowchart LR
  S0["1.0 Lattice ✔"] --> S1["1.1 Part library"] --> S2["1.2 Assembly + connections"] --> S3["1.3 Commands + undo"] --> S4["1.4 Blueprints"]
  S5["1.5 Foundry instanced drawing"] --> S6["1.6 Brick renderer"]
  S2 --> S6
  S4 --> S7["1.7 Editor"]
  S6 --> S7 --> S8["1.8 Hardening + exit checks"]
```

### 1.0 Lattice (done)

`src/core/Lattice.hpp`: ticks (0.8 mm), stud = 10, plate = 4, world scale 37.5, terrain cells and sections, the 24
orientations, part boxes. `tests/core_tests.cpp` has 2,572 checks, passing natively and as a Windows build under Wine.

### 1.1 Part library and data pack

**Build:**
- **JSON parser:** vendor yyjson (MIT, one C file) in `external/yyjson`. It's the only new dependency in Phase 1, needed
  because the spec asks for a data-driven library.
- **Data files:** `data/connectors.json` (connector types and connection rules), `data/colors.json` (our palette, our
  names), `data/materials.json` (plastic and transparent plastic for now, with all property fields present).
- **Library loader:** `src/core/parts/PartLibrary.{hpp,cpp}` loads data packs, resolves ids to indexes and validates
  everything. Errors name the file, the part and the field.
- **Blender script:** extend `art/bricks/build_bricks.py` to also write:
  - `data/parts/pb_bricks.json`, with sizes, connectors and solid boxes computed from the same numbers as the geometry.
  - Body meshes without studs.
  - One stud mesh with the logo and one without.
  - 128 px browser icons.
- **pbtool:** `tools/pbtool` with `parts list` and `parts check`.

**Tests:**
- Every part loads.
- Ids are unique.
- Every stud is a whole number of ticks from the part's edges, on top faces, at half-stud offsets.
- Every part has anti-studs where studs from below would go.
- Solid boxes fit inside the bounds.
- Each body mesh's measured size matches its definition (this replaces Foundry's `brick_tests` for the game).
- Broken data gives a clear error, not a crash. A fixture per error type covers this.

**You can check it with** `pbtool parts check`, which prints the 41 parts with their connector counts.

### 1.2 Assembly model, connections and placement checks

**Build:** `src/core/assembly/` and `src/core/connect/`:
- **The model:** `Scene` (all assemblies) and `Assembly` as above.
- **Per-frame indexes:** a connector map (tick position to free connectors) and a spatial hash of solid boxes, using cells of
  8 × 8 studs.
- **`evaluatePlacement`:** transforms the part's connectors and boxes by its pose, then finds mates and blockers.
- **Low-level operations:** add, remove and change parts, keeping the indexes and the connection graph current. These are
  internal; only commands (step 1.3) call them.
- **The ground:** an endless stud grid, treated as a connector source at plate height 0, not as a giant part.
- **Covered-stud query,** for the renderer.

**Tests** (each one a small build checked part by part):
- Stacking bricks gives the right connections, and bricks offset by one stud connect partly.
- A plate placed upside-down under another connects stud to anti-stud.
- A brick on its side, clipped to a sideways stud, lands on whole ticks.
- Overlapping placements are rejected.
- A stud pushed into a solid part without a matching anti-stud is rejected.
- Removing a part frees exactly its connectors.
- Orientation sweep: every part in all 24 orientations can be placed and removed, leaving the indexes empty.

**Benchmark:** `bench/bench_placement`:
- Builds a 100,000-part wall-and-floor structure.
- Measures `evaluatePlacement` (budget: 0.5 ms worst case at 20,000 parts) and memory per part (budget: 200 bytes, indexes
  included).

### 1.3 Commands, transactions, undo, events

**Build:** `src/core/command/`:
- **The Phase 1 commands,** each with `validate`, `apply` (returning its exact inverse), and a text form.
- **Transactions and history:** undo and redo; unlimited history, stored compactly.
- **The event queue,** drained once per frame.
- **The part source interface,** with an unlimited implementation for Creative.
- **`stateHash()`** over the construction model.
- **Command scripts:** `pbtool run script.pbc` runs a command script headless and prints the state hash.

**Tests:**
- Every command applied, then its inverse applied, gives back the original state hash.
- **Fuzzing:** 10,000 random commands (valid and invalid), then undo all (back to the empty hash) and redo all (back to the
  final hash). Repeated over 100 seeds.
- Invalid commands change nothing and emit no events.
- Events match what changed, checked by rebuilding a mirror copy from events alone and comparing it with the model.

**You can check it with** `pbtool run tests/scripts/house.pbc` (prints parts, connections and hash).

### 1.4 Blueprints

**Build:** `src/core/blueprint/`:
- Save and load, in the format in ARCHITECTURE section 5: version 1, id tables, compact part rows, connections, groups,
  metadata, and opaque `sections`.
- An upgrade-step framework (empty in version 1, but tested).
- The rename table.
- Placeholders for unknown parts.
- **Import:** load a blueprint into an existing scene as a new assembly, or attached at a chosen connector. It's one
  transaction, so one undo.
- **pbtool:** `pbtool bp info file.pbb` and `pbtool bp check file.pbb`.

**Tests:**
- Save, load and save again gives byte-identical files and the same state hash.
- A blueprint with a missing part loads, shows the placeholder, and saves it back unchanged.
- Unknown sections survive a round trip.
- A renamed part is mapped.
- A fixture of every format version stays in `tests/fixtures/` and must keep loading.
- Corrupt files fail with a clear error.

**Benchmark:** a 50,000-part blueprint loads in under 200 ms and is under 3 MB.

### 1.5 Foundry: instanced lit drawing (engine work)

**Why first:**
- Foundry's built-in lit path transforms every vertex on the CPU: 69 µs for a 2,000-triangle mesh, measured. 10,000
  bricks would take about 0.7 seconds a frame.
- GPU-resident meshes cost 0.2–0.4 µs per draw, but only through custom shaders today.

**Build, in the Foundry repo:**
- **An instanced draw:** a mesh kept on the GPU plus an array of instances (transform, colour, material parameters)
  becomes one draw call, with a lit shader (sun, ambient, shadow map, roughness).
- **A sorted translucent pass.**
- **`examples/bench_instanced`.**

This is generic engine work that any Foundry game can use.

**Tests:**
- Foundry's existing tests keep passing.
- A rendered-image test through `--render` compares instanced and non-instanced output of the same scene.
- The benchmark submits 20,000 instances in under 1 ms of CPU.

Running image tests under Wine needs the lavapipe software Vulkan driver, which is installed but not yet tried with Foundry.
Getting it working is the first task of this step.

### 1.6 Brick renderer

**Build:** `src/render/` (`pb_render`):
- **Instance batches** per assembly cell and per mesh, kept current from construction events.
- **Studs** drawn as their own instances: with logo within about 5 m, plain beyond, none past about 60 m. Covered studs are
  skipped.
- **Frustum culling** per cell.
- **Ghost preview** (translucent green or red) and selection highlight.
- **Connection view:** connector markers and links, as a toggle.

**Tests:**
- Image tests of fixture blueprints, compared with a tolerance.
- Covered-stud counts: a 2 × 4 brick stacked exactly on another hides 8 studs.
- Event-driven updates match a full rebuild.

**Benchmark:** 20,000-part fixture, frame time and draw count.

### 1.7 Editor

**Build:** `src/editor/` and `src/app/`:
- **App:** `polybrick.exe` opens a Creative build space.
- **Camera:** orbit (right drag, wheel zoom, F to frame the selection) and fly (WASD while holding the right button).
- **Part browser:** an ImGui panel with categories, text search over names and tags, and icons from step 1.1.
- **Placement:**
  - Picking: the ray hits parts' solid boxes through the cell grid, or the ground.
  - Snapping: the connector-driven method in ARCHITECTURE section 6.
  - Rotation: R turns, T tips, Tab cycles the leading connector.
  - Click to place; hold Shift to keep placing.
- **Selection:** click, Ctrl+click to add, drag a box, double-click for everything connected. Delete and Backspace remove.
- **Moving:** drag selected parts, which re-snap as a group. Arrow keys and PgUp/PgDn nudge by stud and plate; hold Alt to
  nudge by tick.
- **Colour picker** from the palette, applied to the selection or the part in hand.
- **Undo and redo:** Ctrl+Z and Ctrl+Y. Every action above is a command.
- **Files:**
  - Save, load and import blueprints.
  - An autosave journal of the session's commands, so a crash loses nothing.
- **If time allows:** copy and paste, bill of materials (parts by type and colour), and the connection view toggle.

**Tests:**
- Editor actions go through a thin input layer, so scripted tests drive the editor headless. A script places, rotates,
  selects, deletes and undoes, then checks the state hash.
- An image test takes a screenshot of the editor with a fixture build.
- A manual checklist (`docs/EDITOR_CHECKS.md`) covers what scripts can't judge: does snapping feel right, are the
  rotations predictable.

### 1.8 Hardening and exit checks

- Run all benchmarks against their budgets on the target PC, and fix what fails.
- **Build the exit-criteria house:**
  - 2,000 parts, with upside-down and sideways sections.
  - Save, reload, compare hashes, then undo to empty.
  - The build becomes a permanent test fixture.
- **Documentation:**
  - `docs/EDITOR.md`: controls.
  - `docs/DATA.md`: how to add a part or a data pack.
  - Update the status table in ARCHITECTURE.

## Performance budgets (checked by benchmarks)

| Measure | Budget |
|---|---|
| `evaluatePlacement`, 20,000-part build | under 0.5 ms |
| Memory per placed part, indexes included | under 200 bytes |
| Undo or redo of a 10,000-part paste | under 50 ms |
| Blueprint load, 50,000 parts | under 200 ms |
| Rendering 20,000 parts | 60 fps on the target PC; under 2 ms CPU for rendering |

## How to verify each step yourself

- **Every step:**
  - On Linux: `cmake --build build-win && ctest --test-dir build-win` (tests run under Wine).
  - On Windows: open the folder in Visual Studio, or run CMake as in the README.
- **Steps 1.1–1.4:** `pbtool` commands, as listed in each step.
- **Steps 1.5–1.7:** run the example or `polybrick.exe` on Windows, or check the image tests' output pictures.

## Decisions to confirm before step 1.1

1. **Target PC** for the budgets (GPU and CPU).
2. **Branch:** the work stays on `claude/focused-ptolemy-21uejg` until you say to use `main`.
3. **The Foundry editor's snap-to-stud work** (paused earlier) is replaced by this editor. Foundry keeps its generic `place`
   command; nothing more gets built on it for PolyBrick.
