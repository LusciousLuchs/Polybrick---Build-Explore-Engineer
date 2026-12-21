# PolyBrick architecture

How PolyBrick is built on the Foundry engine so that Creative, Free Roam, Career, Survival and Multiplayer share one
construction and simulation core. It answers two specifications:

- [GAME_SPEC.md](GAME_SPEC.md): the game as a whole (construction, physics, mechanics, electrical, vehicles, modes, blueprints,
  modding, roadmap).
- [SURVIVAL_SPEC.md](SURVIVAL_SPEC.md): the expanded survival mode (world generation, biomes, materials, manufacturing, wildlife,
  NPCs, energy).

The step-by-step plan for the first phase is in [PHASE1_PLAN.md](PHASE1_PLAN.md). Seasons, food spoilage and preserving,
farming, livestock, butchering, brewing, potions and villages are designed in [FARMING_PLAN.md](FARMING_PLAN.md), with
their release order.

**Status labels.** Every section says what exists. **Built** means it's in the repo with tests. **Planned** means it's design only.

## Status today

| Area | Status |
|---|---|
| Foundry engine: Windows x64, renderer on Vulkan 1.3 / Direct3D 12 / Direct3D 11 / OpenGL 3.3, window and input, Dear ImGui, OBJ loading, raylib-style API, scene editor | Built (in Foundry) |
| Brick kit: Blender generator, 41 parts at toy scale with the OAB stud logo, `.glb` and `.obj` exports | Built (`art/bricks`) |
| Three original figure designs | Built (`art/figures`) |
| Brick lattice: units, world scale, terrain cells, the 24 orientations, part boxes | Built (`src/core/Lattice.hpp`, 2,572 test checks) |
| Construction core and creative editor: part library, connections, placement, undo, blueprints | Built (`pb_core`, `pb_editor`) |
| World: seeded generation (biomes, terrain, trees and rocks), editable terrain, streaming meshes, world saves; infinite worlds with a random start, drawn from a floating origin; continents joined by open sea, rivers and deltas; water with swell, currents and foam | Built (`pb_world`, sections 9 and 15); voxel terrain rework planned (section 9) |
| Survival: items, workstations, processes up to bronze, needs, the first-person client | Built (`pb_survival`, `src/game`) |
| Sky and calendar: sun, moon phases, stars and constellations; seasons of 6, 12 or 24 days; long summer days and winter nights | Built (`survival/Sky`, `render/SkyRenderer`, `art/sky`, section 13) |
| Seasons: temperatures by biome through the year, snow, autumn colours and bare trees, wild food in season, hibernating bears | Built (`world/Climate`, section 13) |
| Food spoilage: freshness by temperature, rot, food poisoning; crates, chests and storage jars; cellars; the Food spoilage setting | Built (`survival/Spoilage`, section 13) |
| Preserving and ice: frozen ponds and sea, ice and snow that melt, iceboxes and ice houses, drying racks, salt pans, salted meat, jerky and pemmican | Built (`world/Climate`, `survival/Spoilage`, section 13) |
| Boats: built from wood bricks in any shape and launched from a rudder; buoyancy, flooding, oars, sails, rudder, anchor, waves, wind and currents; walking, building and workstations aboard | Built (`survival/Vessel`, `survival/SurvivalVessels`, `art/boat`, section 13) |
| Sun shadows: the sun (and a bright moon) shades the ground, trees, rocks, animals, boats and builds round you, in survival and the editor; Off, Short or Long | Built (`render/BrickRenderer`, Foundry's shadow map, section 15) |
| Area digging: a shovel, a pick or an axe on ice breaks a patch up to 5 × 5 studs across the aimed face; sneak for one stud | Built (`SurvivalWorld::digCells`, section 13) |
| Farming: hoes turn 2 × 2 plots; seeds from eleven wild plants; wheat, barley, rye, maize, carrots, potatoes, onions, cabbages, beans, soybeans and peanuts in four stages; water, fertility, frost, overwintering grains; crops that go over and rot | Built (`survival/Farming`, `data/survival/crops.json`, `art/nature/crops.py`, section 13) |
| Skills: Mining, Farming, Husbandry, Crafting and Survival rise by doing, to level 10, and quicken or enrich what they cover; a Skills panel in the pack | Built (`survival/Farming`, section 13) |
| Brewing: wine, fruit wines, cider, ale and kvass from a crock; a barrel that brews by the batch and ages wine; drinks warm you and make you tipsy, drunk, then sick | Built (`survival/Needs`, `SurvivalWorld::consume`, `data/survival/processes.json`, section 13) |
| Orchards: strawberries, blueberries, grapes and six fruit trees as perennial crops that grow, then bear in season year after year; chill, late frost and frost-tender citrus; picking leaves the plant; grubbing up | Built (`survival/Farming`, `data/survival/crops.json`, section 13) |
| From field to table: sickles reap a 3 × 3 of grain plots; sheaves threshed with a flail on a threshing floor; a quern for flour and cornmeal; a bread oven for four breads; a crock for sauerkraut; compost heaps and compost that feeds a plot; hay; salt flats | Built (`survival/Farming`, `data/survival/{items,processes,stations}.json`, section 13) |
| Leaves and grass: leafy trees, bushes, grass blades and reeds, shaded dark inside and light at the tips, in three levels of detail | Built (`art/nature`, `render/NatureRenderer`, section 15) |
| Wildlife: 26 species in two groups (enemies and neutrals), behaviour, regional spawning, hunting and butchering, taming, Blender-made animals, hit effects; birds that fly, swim and roost, nests and eggs; livestock with a sex, young that grow up, milk and wool | Built (`pb_life`, `art/creatures`, section 11) |
| Controls: one rebindable set for every mode (On foot, Building, Vehicle, Orbit camera, Editing), one walking body shared by survival and creative, the Settings window | Built (`src/app/Controls`, `src/game/Walker`, section 6) |
| Everything else in this document | Planned |

## Technology stack

The spec asks for an engine recommendation if none is chosen. One is: **Foundry**, the studio's own C++ engine. It's the right
base for this game for three reasons:

- **The construction model is custom in any engine.** Connection graphs, assemblies that split and merge, and lattice snapping
  aren't things Unity, Unreal or Godot provide. The hard part gets written either way.
- **Brick-scale rendering is a special case.** Most studs are hidden inside other bricks, and builds are huge numbers of
  repeated parts. Owning the renderer lets PolyBrick cull and instance around that directly.
- **There's no licence or runtime fee,** and the engine can grow into the framework the game is meant to become.

The cost is engine work that a commercial engine would include: GPU instancing, physics integration and networking. Section 17
lists it per phase. Nothing is bought or bolted on before a phase needs it.

| Layer | Choice | When |
|---|---|---|
| Language | C++20 | Now |
| Engine | Foundry (git submodule in `external/foundry`) | Now |
| Graphics | Vulkan 1.3, Direct3D 12, Direct3D 11 or OpenGL 3.3, through Foundry (the first that starts; Settings can pick one) | Now |
| Platform | Windows x64 only. Linux and Steam Deck through Proton (decided) | Now |
| Build | CMake 3.24+. MSVC or MinGW-w64 on Windows; MinGW-w64 cross-compile plus Wine on Linux | Now |
| Editor and tool UI | Dear ImGui (vendored in Foundry) | Phase 1 |
| Data files | JSON, with one small vendored parser (yyjson, MIT) | Phase 1 |
| 3D content | Blender 4.2 LTS, driven by build scripts, exporting `.obj` now and glTF once Foundry loads it | Now |
| Physics | Jolt Physics (MIT), double-precision build | Phase 2 |
| Job system | A small one in Foundry, or enkiTS (zlib) | Phase 2 |
| glTF with skins and animation | cgltf (MIT) | Phase 4 |
| Networking | ENet (MIT) behind a transport interface; Steam's transport can be added later | Phase 7 |
| Modding scripts | Data packs from Phase 1. Script language decided in Phase 3, with the logic system | Phase 3 |

No entity-component system library is planned. Assemblies use their own compact data structures (section 3). Whether world
entities (players, animals, NPCs) need an ECS gets decided at the start of Phase 4.

## Key decisions

1. **One construction core under every mode.** Parts come from a swappable **part source**: unlimited in Creative, a stock
   of parts in Survival, a purchasing budget in Career. The editor, blueprints, physics, mechanics and vehicles are written once.
2. **Everything is on an integer lattice, but not one global grid.** Inside a construction, parts sit at whole-number
   **tick** positions (0.8 mm at toy scale) in one of 24 orientations. Each construction, and each part of it that turns on a
   hinge or turntable, has its own **frame** that can sit at any position and angle in the world. That's how the spec's
   "assemblies that do not necessarily conform to a single global grid" works without losing exact snapping.
3. **Construction data, render data and physics data are separate.** The construction model is the only thing that's edited
   or saved. Render batches and physics bodies are derived from it and updated from its change events.
4. **Every change is a command.** Placing, removing, painting and pasting are validated commands with exact inverses. The same
   commands give undo and redo, autosave journals, replay tests and, later, multiplayer replication.
5. **Parts are data.** Part shapes, connectors, materials, colours and connection rules are data files, generated with the
   meshes by the Blender build scripts. Adding a part never changes engine or game code, and mods add parts the same way.
6. **Rigidly connected bricks simulate as one body.** Physics bodies are connected groups of rigidly joined parts, rebuilt only
   when connections change. Structural failure splits a group.
7. **Studs are drawn separately, and covered studs aren't drawn at all.** Part bodies and studs are separate instanced meshes.
   A stud that's plugged into another part is invisible and skipped. In a typical build that's most of them.
8. **Faraway things run cheaper** (simulation levels, section 10), and the server is authoritative even in single player
   (section 14).

## Modules

The spec's suggested modules map onto these libraries. Each sits in `src/<folder>` and builds as its own CMake target.

| Spec module | Library (folder) | First phase |
|---|---|---|
| Brick Definition Database | `pb_core` (`core/parts`) | 1 |
| Connection System | `pb_core` (`core/connect`) | 1 |
| Assembly Manager | `pb_core` (`core/assembly`) | 1 |
| Blueprint Manager | `pb_core` (`core/blueprint`) | 1 |
| Construction Editor | `pb_editor` (`editor`) | 1 |
| User Interface | `pb_ui` (`ui`); Phase 1 uses Dear ImGui directly in the editor | 1 |
| (rendering of constructions) | `pb_render` (`render`) | 1 |
| Physics Manager, Structural Simulation | `pb_physics` (`physics`) | 2 |
| Mechanical Simulation | `pb_mech` (`mech`) | 3 |
| Electrical Simulation, Logic and Automation | `pb_electric` (`electric`), `pb_logic` (`logic`) | 3 |
| Vehicle Controller | `pb_vehicle` (`vehicle`) | 3 |
| World Manager | `pb_world` (`world`) | 4 |
| Save System | `pb_core` blueprints plus `pb_world` world saves | 1 and 4 |
| Game Mode Manager | `pb_game` (`game`) | 4 |
| Inventory, Manufacturing, Economy | `pb_economy` (`economy`) | 5 |
| Contract System | `pb_career` (`career`) | 5 |
| Survival (needs, wildlife, NPCs) | `pb_survival` (`survival`), `pb_life` (`life`) | 6 |
| Multiplayer Replication | `pb_net` (`net`) | 7, designed for from 1 |
| Modding API | `pb_mod` (`mod`); data packs work from Phase 1 | 7 |

```mermaid
flowchart TB
  App["polybrick.exe: modes, menus, input mapping"]
  Editor["pb_editor"]
  Gameplay["pb_career · pb_survival · pb_life · pb_economy"]
  World["pb_world: terrain, generation, streaming, world saves, simulation levels"]
  Sim["pb_physics · pb_mech · pb_electric · pb_logic · pb_vehicle"]
  Render["pb_render: instanced bricks, studs, LOD, culling"]
  Core["pb_core: lattice, part library, connections, assemblies, commands, blueprints"]
  Foundry["Foundry: platform, renderer (Vulkan, D3D12, D3D11, OpenGL), ImGui, audio, assets, jobs, Jolt wrapper"]
  App --> Editor & Gameplay
  Editor --> Render & Core
  Gameplay --> World --> Sim --> Core
  Render --> Core
  Core --> Foundry
  Render --> Foundry
  Sim --> Foundry
```

**Rules:**
- **Nothing points upward.** `pb_core` includes nothing from any other PolyBrick library, and the simulation libraries
  know nothing of world, career or survival.
- **Modules talk through commands and events.** A module changes the construction only by issuing commands. It learns about
  changes from the event queue (section 4), never by reaching into another module's data.
- **Engine features any game could use go into Foundry,** such as instanced drawing or the physics wrapper. Brick-specific
  code stays in PolyBrick.

## 1. The lattice and world coordinates (built)

| Unit | Ticks | Toy scale | World (37.5 : 1) |
|---|---|---|---|
| Tick | 1 | 0.8 mm | 0.03 m |
| Plate (height) | 4 | 3.2 mm | 0.12 m |
| Stud (pitch) | 10 | 8 mm | 0.30 m |
| Brick (3 plates) | 12 | 9.6 mm | 0.36 m |
| Terrain cell (Phase 4) | 10 × 4 × 10 | 8 × 3.2 × 8 mm | 0.30 × 0.12 × 0.30 m |
| Chunk (Phase 4) | 64 × 64 cells, in sections 64 cells tall | 51.2 cm square | 19.2 m square, sections 7.68 m tall |

- **Why 0.8 mm ticks:**
  - A stud is 2.5 plates, so a brick tipped onto its side wouldn't land on a stud/plate grid. Two studs are exactly five
    plates, and the tick divides both.
  - Stud centres sit half a stud in from a part's edge, and offset parts move them by a further half stud. Both are whole ticks.
- **Orientations:** a part's orientation is one of the 24 axis-aligned rotations, exact in integers. Upright, inverted and
  sideways building all use the same arithmetic.
- **World scale:** parts are modelled at real toy size (8 mm studs) and the game scales them by 37.5, so a figure stands
  about 1.8 m tall. Large worlds use 64-bit positions (section 9).

Code: `src/core/Lattice.hpp`, tests in `tests/core_tests.cpp`.

## 2. Parts and the part library (planned, Phase 1)

A **part definition** is data, loaded from `data/parts/*.json`:

| Field | Meaning |
|---|---|
| `id` | Stable, namespaced string: `pb:brick_2x4`; a mod uses `modname:part` |
| `name`, `category`, `tags` | For the browser and search |
| `size` | Bounding box in ticks |
| `connectors` | Connection points (below) |
| `collision` | Solid boxes in ticks, used for placement checks now and physics shapes in Phase 2 |
| `mesh` | Body mesh (no studs) with levels of detail; studs are drawn from the connector list |
| `mass` | Grams at toy scale, or computed from volume and material density |
| `materials` | Allowed materials, with the default first |
| `colors` | Allowed colour set (a palette name, or a list) |
| `strength` | Strength class, which sets connector capacity in Phase 2 |
| `cost` | Manufacturing cost inputs, used from Phase 5 |
| `mirror` | The part that is this part's mirror image, for the mirror tool (for example, left and right wedges) |

A **connector** is a point on a part: type, position in ticks (part-local), direction (one of six axis directions, pointing
out of the part) and, for axles and holes, a length along that direction.

**Connector types and the rules between them are data too** (`data/connectors.json`). A rule says which pairs connect, what
kind of joint they make (rigid, revolute, prismatic, spherical) and how strong it is. Examples:

| Pair | Joint |
|---|---|
| stud + anti-stud | rigid |
| axle + cross hole | rigid, transmits torque |
| axle + round hole | revolute (turns freely) |
| friction pin + pin hole | rigid until a torque limit |
| ball + socket | spherical |
| hinge knuckle + hinge knuckle | revolute about the shared axis |

A new kind of connection is a new connector type plus rules, not new code. The exception is a genuinely new joint behaviour,
which belongs in physics or mechanics.

**Materials and colours** are separate libraries (`data/materials.json`, `data/colors.json`). A material has density,
strength, friction, wear and electrical and thermal properties, plus render settings (roughness, metallic, transparency).
That covers both specs: the toy-plastic finishes in GAME_SPEC section 11 and the wood-to-steel tiers in the survival spec.
Colours are PolyBrick's own palette with our own names.

**One source of truth:** `art/bricks/build_bricks.py` already knows every part's geometry. It will also write each part's
JSON, with sizes, connectors and collision boxes computed from the same numbers that build the mesh. A test then checks
every definition against its mesh.

## 3. Connections and assemblies (planned, Phase 1)

```
Assembly    id, world transform (64-bit position, rotation), frames[], parts[], connections[], groups[], metadata
Frame       id, parent frame, transform relative to the assembly (any position and angle)
PartInstance  id (stable, never reused), part definition, frame, tick position, orientation, colour, material, flags
Connection  part A + connector index, part B + connector index, joint kind (from the rules)
```

- **An assembly** is one construction: a house, a car, a crane. Its parts and the connections between them form the
  **connection graph**.
- **Frames:**
  - Most assemblies have one frame.
  - A hinge, turntable or ball joint starts a child frame at whatever angle the joint is set to. Parts beyond the joint
    snap to that frame's lattice exactly.
  - Two frames that end up exactly aligned (same orientation family, whole-tick offset) merge into one.
- **Connection detection:**
  - Each frame keeps a hash map from tick position to the free connectors at that position.
  - A part being placed looks up each of its connectors: same position, opposite direction, and a rule for the pair means
    a connection.
  - The cost is proportional to the connectors on the part, not the size of the build.
  - Connectors in different frames are matched in world space with a small tolerance.
- **Intersection checks:**
  - Each frame keeps a spatial hash of the parts' solid boxes.
  - A placement is valid if no solid boxes overlap, and every stud that reaches into another part does so through a matched
    anti-stud.
  - That blocks impossible placements and allows real techniques: inverted plates, sideways studs, offset jumper plates, clips.
  - Solid boxes are conservative for curved and sloped parts. Where that blocks a legitimate build, the part's box list gets
    finer, without code changes.
- **Separate constructions:** a scene holds any number of assemblies. Placing a part that connects two of them merges them
  (one command, undoable). Splitting, after deletion or breakage, is the reverse.
- **Groups** are named sets of parts inside an assembly, for selection and reuse ("suspension, left"). Groups have no
  effect on physics.

Derived from the graph, not stored:
- **Rigid groups** (Phase 2): the connected parts when only rigid connections count. Each becomes one physics body.
- **Mechanical networks** (Phase 3): axles, gears and belts that turn together.
- **Electrical networks** (Phase 3): parts joined by wires.
- **Covered studs:** studs plugged into another part, so the renderer can skip them.

## 4. Commands, undo, events and determinism (planned, Phase 1)

- **Commands** are small structs: `PlaceParts`, `RemoveParts`, `MoveParts`, `SetColor`, `SetMaterial`, `Group`,
  `MergeAssemblies`, and so on.
  - Each one is validated against the construction model, the mode's rules and the part source before it applies.
  - Applying a command records its exact inverse.
  - A **transaction** groups commands (a paste of 2,000 parts is one undo step).
- **Undo and redo** walk the transaction history. Undo is unlimited, bounded only by memory, and stored compactly.
- **Events** (`PartsAdded`, `PartsRemoved`, `PartsChanged`, `ConnectionsChanged`, `AssemblyMerged`, `AssemblySplit`) are
  queued as commands apply and handed out once per frame. The renderer, physics, UI and audio update their own data from
  them, which keeps construction, render and physics data separate.
- **Text form:** every command also has a one-line text form, like Foundry's scene commands. That gives scripted tests, a
  readable autosave journal, and a console in the editor.
- **Determinism:**
  - Construction data is integers and stable ids, and applying the same commands to the same state gives the same state,
    bit for bit.
  - A **state hash** checks this in tests, and later detects multiplayer desyncs.

## 5. Blueprints and saves (planned, Phase 1)

A blueprint is a saved assembly: a JSON file, extension `.pbb`.

```json
{
  "format": "polybrick.blueprint", "version": 1, "game": "0.1.0",
  "meta":  { "name": "Hand cart", "author": "", "category": "vehicles", "tags": ["cart"], "created": "2026-12-13T00:00:00Z" },
  "parts_table":     ["pb:brick_2x4", "pb:plate_2x8"],
  "colors_table":    ["pb:signal_red", "pb:slate_grey"],
  "materials_table": ["pb:abs"],
  "frames":      [{ "id": 0, "parent": -1, "pos": [0, 0, 0], "rot": [0, 0, 0, 1] }],
  "parts":       [[1, 0, 0, 0, 0, 0, 0, 0, 0], [2, 1, 0, 0, 12, 0, 1, 1, 0]],
  "connections": [[1, 4, 2, 0]],
  "groups":      [{ "name": "deck", "parts": [2] }],
  "sections":    { }
}
```

- **Parts** are compact rows: `[id, part, frame, x, y, z, orientation, colour, material]`, with names stored once in the
  tables. 50,000 parts come to about 2 MB and load in milliseconds.
- **Every field the spec lists has a place.**
  - Part IDs, positions, rotations, colours, materials, connections and metadata are in the format from version 1.
  - Mechanical and electrical configuration, programming logic and control mappings go in `sections`, added in Phase 3.
- **Compatibility:**
  - Every file carries a format version, and loading runs any needed upgrade steps in order.
  - Renamed parts are mapped through `data/parts/renames.json`.
  - A part that no longer exists, such as one from an uninstalled mod, is kept as a placeholder and saved back unchanged.
    It's never silently dropped.
  - Unknown sections are carried through untouched.
  - Test fixtures from every released version stay in `tests/fixtures` forever and must keep loading.
- **World saves** (Phase 4) store assemblies the same way, plus terrain and entities (section 9).

## 6. Construction editor (planned, Phase 1 onward)

The editor is a mode of the game, not a separate tool. It runs inside a world (an empty baseplate world in Phase 1) and
issues commands like everything else. So the same editor works in Creative, in Survival on a construction site, and in
multiplayer.

| Spec feature | Phase |
|---|---|
| Part browser, search, categories and filters | 1 |
| Drag-and-drop placement, automatic snapping, rotation | 1 |
| Selection (click, add, box, all connected), deletion | 1 |
| Undo and redo | 1 |
| Blueprint save and load, importing saved assemblies | 1 |
| Colour picker | 1 |
| Manual positioning (nudge by tick, stud or plate; type exact values) | 1 |
| Copy and paste, bill of materials, connection visualization | 1 (if time allows, otherwise early 2) |
| Grid controls, part hiding and isolation, transparent construction view | 2 |
| Material selection | 2 (Phase 1 has plastic and transparent plastic only) |
| Assembly grouping UI | 2 (the data supports groups from Phase 1) |
| Mirroring, symmetry tools | 3 (needs the mirror-part table filled in for asymmetric parts) |
| Construction cost | 5 (needs prices) |

**Controls are universal (built, 0.6.0).** Every mode reads the same bindings (`src/app/Controls.hpp`), so a key does the
same thing wherever it makes sense. Actions are in groups:

| Group | When it's on |
|---|---|
| General | Always: pause, help, hide the interface, stats, full screen, screenshot |
| On foot | Walking, in every mode: move, jump, sprint, sneak, fly (creative), work/select, inventory or part browser |
| Building | Holding a part, in every mode: place, turn, tip, next attachment point |
| Vehicle | Driving, flying or sailing a build: throttle, brake, steer, pitch, roll, rise and sink, gears, four machine functions, camera, get out (bound now, used once vehicles arrive in Phase 3) |
| Orbit camera | Creative's circling view: turn, slide, zoom, frame the selection |
| Editing | Creative: select more, select a whole build, grab, pick, delete, undo, clipboard, files |

- Each action has two slots. An input can carry Ctrl, Shift or Alt. The more specific binding wins, so Shift+R turns a part
  back without also turning it forward, and Ctrl+A selects all without stepping left. Modifiers that an active group
  uses as plain keys (Shift sprints, Ctrl sneaks) don't block other presses.
- Building and the Orbit camera sit on top of On foot. While one is on, a key it shares with an On foot action is its own
  (Tab opens the inventory, but while you hold a part it changes the attachment point). On foot actions marked as staying
  on (walking, jumping, sprinting, sneaking) can't be taken: sharing one of those is a clash.
- Two actions clash when they share an input and can be on at the same time. The Settings window shows clashes in red and
  says what else uses the key. Tests check that the defaults have none.
- `settings.json` keeps only the bindings that differ from the defaults, as text ("Ctrl+Shift+S"), so defaults can
  improve without overwriting a player's choices.
- Survival and creative walk with the same body (`Walker`): the same speeds, step-up, jump, swimming and (creative) flying.
  Creative starts on foot. The orbit camera is a view you switch to (O), with the walking keys sliding it.

**Placement:**
- The part in hand follows the crosshair (or the cursor, with the mouse freed or in the orbit camera) as a ghost. The ray hits a part, or the ground's endless stud grid.
- The editor picks the held part's connector closest to the hit, and a target connector on the surface that has a rule
  with it. It aligns the two, checks for intersections, and shows the ghost green or red.
- Turn (R) turns the part about the hit face's axis. Tip (T) puts another face down. Next attachment point (Tab) cycles
  which connector leads. All of these are rebindable.
  Every candidate is an exact lattice pose.

## 7. Physics and structure (planned, Phase 2)

- **Bodies:**
  - Every rigid group (section 3) is one Jolt body with a compound shape built from its parts' collision boxes.
  - Mass and centre of mass are summed from part masses.
  - Bodies sleep when still. A building that nothing touches costs nothing.
- **Joints:** revolute, prismatic and spherical connections between rigid groups become Jolt constraints.
- **Merging and splitting:** when connections change, only the affected groups are rebuilt, from the connection graph.
  Jolt's broad phase gives the spatial partitioning.
- **Structure:**
  - Each connection has a capacity from its rule and the materials involved.
  - When a group gets a big impulse or load, a load-path pass over its connection graph compares forces with capacities,
    on a worker thread.
  - Connections over their limit break, and the graph splits into new bodies.
- **Buoyancy and aerodynamics:** forces per body, from part volumes and exposed faces (Phase 3, with vehicles).
- **Creative options:** gravity, destruction and other physics settings come from the mode's rules (section 13).
- **Fidelity by distance:** physics fidelity falls with distance (section 10).

## 8. Mechanics, electrical, logic and vehicles (planned, Phase 3)

- **Mechanical networks:**
  - Axles, gears (spur, bevel, worm, rack), pulleys, belts, chains, clutches and differentials that turn together form a
    network.
  - It's solved as ratios, torque and speed, with friction and efficiency losses, then fed to the physics joints as
    motor targets and limits.
  - Springs and shock absorbers are spring constraints. Hydraulic and pneumatic parts are linear actuators fed by a
    pressure network.
  - A debug view shows speed, torque and load on every axle.
- **Electrical:**
  - Wires join parts into power networks (supply, storage, demand, priorities) and signal networks (values and switching).
  - The wiring tool makes connections that are part of the construction data. They're saved in blueprints and undoable.
- **Logic:**
  - Logic gates, timers, relays and sensors are parts.
  - Programmable controllers run a visual node graph on a small sandboxed virtual machine, with an instruction budget
    per tick. Programming is never required for basic machines.
- **Vehicles:**
  - A vehicle is any assembly with a seat or remote controller.
  - Its behaviour comes only from what's built: mass, wheels and tyre material, suspension, steering geometry, motors and
    gearing, buoyancy and lift.
  - **Control mapping** binds inputs (keyboard, mouse, gamepad, wheel) to motors, steering and actuators. It's stored in
    the blueprint.

## 9. World (planned, Phase 4; survival detail in Phase 6)

- **Terrain** (today: one cell per stud × plate, drawn like bricks, in columns with material layers; being reworked to
  the design below):
  - **Voxels, not bricks.** The ground is a full 3D voxel field, one voxel per stud × brick (0.30 × 0.36 × 0.30 m),
    with caves, overhangs, cliffs and layered materials underground (soil over clay over stone, with ore seams).
  - **The studded look stays.** Voxel tops show studs and their sides show brick seams, drawn by the terrain shader
    as a texture, so they cost no geometry. Flat ground merges into large faces whatever the voxel size.
  - **Bricks are for things.** Trees, boulders, plants, structures, workstations and animals are made of bricks.
  - **Building on the ground:** placed bricks snap onto the studs on voxel tops, so they snap to the ground and line
    up with each other.
  - **Ground becomes bricks.** Digging a voxel drops its material (soil, sand, clay, stone and so on), and that
    material can be made into bricks of that material.
  - Stored in palette-compressed sections, with only modified sections saved.
- **Generation:** a pure function `generate(seed, settings, generatorVersion, chunk)`. Every random choice is a hash of
  (seed, feature, coordinates), so chunks come out identical in any order, on any thread. The pipeline:
  1. Continents and oceans.
  2. Mountain relief and erosion-shaped valleys.
  3. Climate: temperature from broad warm and cold regions (latitude, in finite worlds from before 0.15) and height,
     moisture with rain shadows.
  4. Rivers and lakes from water flow on a coarse grid (built, version 5).
  5. Biomes blended from climate.
  6. Rock strata and ores where geology puts them.
  7. Caves.
  8. Brick-built vegetation.
  9. Structures and settlements from blueprint templates on a jittered grid.
- **Real-world hills (built, generator version 2, 0.10.2):** hills, highlands, mesas, karst and mountain ranges are
  shaped from patches of real elevation: 17 places (Val d'Orcia, the Palouse, the Driftless Area, the Cotswolds, the
  Yorkshire Dales, the Black Forest, the Great Smokies, the Lake District, the Chaine des Puys, Snowdonia, the
  Bernese Oberland, the Dolomites, Colorado's Front Range, New Zealand's Southern Alps, Monument Valley, the Grand
  Canyon and Guilin), baked by `tools/bake_topo.py` from the open Terrain Tiles dataset (SRTM, 3DEP, ETOPO1, GMTED2010,
  EU-DEM; attribution in `data/world/topo/README.md`) into 256 × 256 16-bit grids (`data/world/topo`, 2.2 MB).
  - `world/Topo.hpp` lays a layer of patches as "drops" on a grid: each drop picks a patch, one of eight turns and
    mirrorings, a window a quarter of the patch across, and a height, all hashed from the seed. Each covers the square
    two spacings wide round it with a tent weight (cubed, so patches keep their character), so four drops cover every
    point and no patch edge ever shows. Heights are sampled with Catmull-Rom curves, so slopes are smooth.
  - Each drop is fitted to the lowest and highest point in its window, so its height is real peak to valley: rolling
    18 m, hills 35 m, highlands 52 m, karst 42 m, canyon country 36 m, mountains 110 m, times 0.6–1.4 by a slow relief
    field and the world's **Hills** and **Mountains** settings.
  - The hill layer (drops 520 m apart) covers the land, fading out towards the coast; the family is chosen from the
    climate the drop's centre will have (hot and dry: canyon country; hot and wet: karst; elsewhere rolling, hills or
    highlands by the relief field). The mountain layer (900 m apart) rises where the mountain mask allows, with a
    little of the old ridged noise to join peaks into ranges.
  - Drops are cached per thread (terrain is generated on worker threads). Version 1 worlds skip all of this and keep
    exactly the terrain they had; a save without a version reads as 1.
- **Infinite worlds (built, generator version 3, 0.15.0):** every new world goes on as far as you walk, generated as
  you go, like Minecraft's. Worlds made before keep their size, their ocean ring and exactly their terrain.
  - No ocean ring: the continents and islands simply continue. The menu has no Size setting any more; the world list
    says "infinite" (or the old size, for old worlds).
  - Climate from broad regions instead of latitude (`WorldGen::coldness`, `baseTemperature`): a 3-octave noise field
    7 km across, mapped through its own distribution (the normal CDF, measured spread 0.200) so it is even from 0 to 1,
    then shaped so the cold comes on steeply only in the coldest tenth. About a quarter of the land is hot, two fifths
    mild and a third taiga, tundra or ice. The hill families use the same climate, so desert canyons and jungle karst
    still land in the right places.
  - A random start (`findSpawn`): points scattered over a 24 km square, hashed from the seed, until one is dry (1.4 m
    above the sea), not ocean, and gentle. Any biome can come up: over 30 seeds the starts land in eight.
  - The far border is 50,000 km out (`halfCells`): the world is 100,000 km across, months of walking. Cell keys keep 24
    bits a side and are read back with their chunk's key (`cellFromKey(chunk, key)`), so edits work anywhere in it.
  - Old worlds generate bit for bit as before (checked against the 0.14 generator: heights, biomes, temperatures,
    features and spawn for versions 1 and 2 at several seeds and sizes).
- **Continents and biome regions (built, generator version 4, 0.15.1):** every new world has continents a few hundred
  km across with open sea between them, and its biomes come in regions a kilometre or two across, with no small
  patches. Version 3 worlds keep their land (and get the 50,000 km border too).
  - Continents (`continentV4`): sites on a 60 km jittered grid, 45% of them land (the Land setting moves this from 15%
    to 75%), blended by a smooth kernel reaching 1.3 grid steps, so land sites side by side make one landmass. They are
    seen through a broad warp (24 km over 50 km, 3 km over 9 km) so the shapes are free of the grid. On top: lobes and
    inland seas 20 km across, bays and headlands at 3.5 km, islands at 400 m. Land stays under half, because land
    over about half joins up into one web (a percolation threshold). Over a 1200 km square: about 44% land, four or
    five landmasses over 5000 km², the largest 180,000–270,000 km², and islands offshore.
  - Biome regions (`WorldGen::region`): the land is cut into regions around sites on a 1.5 km jittered grid, the
    nearest site winning. They're seen through a gentle warp (450 m over 2.2 km, 40 m over 400 m), checked never to fold
    (its Jacobian stays positive), so no region leaves scraps inside another. Each region takes one biome from the
    climate at its site: volcanic and mountains first, then temperature (nudged up to 2 °C either way per region) and
    moisture (up to 0.08). Only the sea is decided column by column. Away from the coast the smallest patch is about
    1.6 km² and the median 3.5–4.5 km².
  - Climate: warm and cold regions 25 km across (version 3: 7 km), with only a gentle wobble at 3 km, so climates change
    over kilometres. Moisture varies at 6 km and mountain ranges at 7 km.
  - Borders: a region's own shaping (flat swamps, dunes) fades in over 150 m from the nearest border with another
    biome, measured to the line halfway between the two sites, so biomes meet without a step. The largest step measured
    is 1 plate, against 44 at version 3's swamp edges.
  - Surfaces: sand or gravel (by temperature) on beaches and under shallow water; tropical coasts sandy below 2.5 m and
    grassy above; meadows in mountain valleys; clay banks only inland.
  - Hill families from the region's biome: canyons in desert and badlands, karst in jungle, rolling country in swamps
    and on tropical coasts, and elsewhere by the relief field.
  - Speed: regions and drops are cached per thread, each in the slot its grid position gives, so the ones a column
    needs never push each other out. Before, two of them often shared a slot and were made again for every column;
    the fix also made versions 2 and 3 up to a third faster. A region's biome is worked out only for the nearest site
    and for neighbours within 150 m. About 5 µs a column, 5 ms a 32 x 32 chunk.
  - The start search widens from 12 km out to over 100 km, so a seed whose middle is open sea still finds land.
  - Versions 1 to 3 generate bit for bit as before (checked against the 0.15.0 generator).
- **Seaways, rivers and deltas (built, generator version 5, 0.16.0):** continents get rounder, Earth-like shapes, every
  one of them reached by open sea from every other, and rivers run from inland down to the sea, many ending in deltas.
  Version 4 worlds keep their land. The code is in `src/world/Plates.cpp`.
  - Continents (`plateCoarse`): sites on a 450 km jittered grid. A few are open ocean (20% at the default Land setting),
    some are island chains and the rest are continents. Each continent is one to four overlapping ellipses ("lobes"):
    a big core and up to three arms, stretched and turned at random, merged by a smooth maximum. A lobe never reaches
    more than about three quarters of the way to the next site, or all the way to an ocean site, so neighbours keep
    room between them. On top: a broad wobble (130 km over 180 km), lobes and inlets at 35 km, bays and headlands at
    5 km and islands at 500 m, all seen through a warp (40 km over 200 km) so nothing lines up with the grid.
  - Straits: where two continents come within reach, the land between them is cut by the difference of their two
    strongest fields (`apart`), less 24 km, with wavy noise on top. Below zero is always sea: shallow at its shores,
    at least 12 m deep from 5 km in and mostly 40 m, so any two continents have sea between them you can sail
    through. `plateEdge` gives the distance to that line.
  - Over a 2400 km square: about 25-35% land, a dozen or more landmasses over 5000 km², the largest 130,000-180,000 km²
    and under a third of the land, and every landmass touching the open sea. The Land setting still works: 0.1 gives
    under a fifth land, 0.9 over two fifths.
  - Speed: the large-scale field is worked out on a 64 m grid and blended (`plateField`), continents' sites are cached
    per thread by grid slot. A column takes about 6.5 µs (version 4: about 5).
  - Rivers (`riverSite`, `riverDown`, `riverAcc`, `riverShape`, `carveRivers`): sites on a 4 km jittered grid, each
    draining to the lowest neighbour within three steps (so hollows drain out instead of filling), on a drainage
    surface made from the continent field plus a 6 km wobble. A site with four or more sites upstream has a river,
    7 m wide at four and growing as the square root of the area it drains, up to 140 m; depth 1.5 m plus a twenty-fifth
    of the width. The course runs through the sites as a smooth curve with a meander, the column is warped (150 m over
    900 m) so banks wind, and the channel is cut to below sea level so it holds water. Banks slope up to a floodplain,
    and rivers meet as tributaries.
  - Deltas: a river draining 30 or more sites ends in a fan of three or four channels across low flats of sand, gravel
    or marsh mud, 1-6 km across, kept away from straits. A site with no way down holds a lake.
  - Climate (version 5): warm and cold regions 160 km across, moisture at 22 km, mountain ranges at 16 km, badlands at
    12 km, so each continent has a few climates rather than many. The test checks no desert sits within 10 km of
    arctic ground.
  - Start: the search rejects open sea, low ground and steep spots cheaply first, so finding land takes a few ms.
  - Versions 1 to 4 generate bit for bit as before (checked against the 0.15.1 generator).
- **The spec's environments** (cities, airports, rail networks, industrial areas) are built from blueprints placed by the
  generator. They're made of real parts, so players can use or salvage them.
- **Large worlds:** 64-bit chunk coordinates, camera-relative rendering (a floating origin, built in 0.15; section 15)
  and double-precision physics. Ground 49,000 km out draws as cleanly as at the start.
- **Streaming:** worker threads generate, load and build meshes for chunks around each player, by distance and view
  direction.
- **Saves:**
  - Region files hold modified sections, assemblies and entities. Players, factions and economy are kept in separate files.
  - Each world records its generator version, so updates never reshape a saved world.
- **Time and weather:** a world clock drives day and night and the seasons. Weather fronts move on a coarse grid and are
  saved.

## 10. Simulation levels (planned, Phase 4)

| Level | Where | What runs |
|---|---|---|
| L0 active | Near a player (about 128 m) | Full physics, AI, animation |
| L1 near | Out to about 384 m | Fewer AI ticks, bodies asleep or on paths |
| L2 loaded far | Rest of the loaded area | Factories, farms and populations as rates and counts; vehicles as trips |
| L3 unloaded | Everywhere else | Frozen with a timestamp. On load, elapsed time is applied |

Owned animals, hired workers and named NPCs always stay individual entities, at a cheaper level when far away.

## 11. Life: wildlife, NPCs, factions, traffic (wildlife built; the rest planned, Phases 4 and 6)

**Built so far (0.4.0, with enemies, difficulty and taming in 0.7.0), in `pb_life` (`src/life`):**

- **Species are data** (`data/life/species.json`): size, health, speeds, senses, temperament (skittish, wary,
  defensive, territorial, predator, hostile), schedule (day, night, twilight, always), diet, traits (herd, pack,
  sentinel, freeze, zig-zag, pounce, charge, rear, stalk, burrow, ambush, venom, ...), what each fears and hunts,
  drops, and density per biome. Twenty-six species: rabbit, fox, deer, boar, wolf, bear, zebra, horse (0.10.3),
  giraffe, elephant, lion, giant scorpion, giant spider, the eight birds of 0.21.0: pigeon, seagull, wild chicken,
  wild turkey, peacock, swan, goose, duck, and the livestock of 0.22.0: cow, pig, sheep, goat, llama.
- **Behaviour** is a mode machine per animal (graze, browse, rest, sleep, alert, freeze, flee, warn, stalk, chase,
  charge, attack, ambush, ...). Each animal decides four times a second (once a second when far), and moves every frame.
  Herds follow a leader, packs hunt together, mothers guard young, prey tires when chased.
- **Spawning is regional:** 64 m regions near the player are filled to their biome's density, less any animals killed
  there that haven't been replaced yet. Only kills and tame animals are saved.
- **Enemies and neutrals (0.7.0):** each species has a `kind`. Enemies (wolf, bear, lion, giant scorpion, giant spider)
  come for you, or for anyone who comes too close; neutrals leave you alone unless you hurt them or their young. Without
  a `kind` in the file, predators, hostile and territorial animals are enemies. The aim text says which.
- **Difficulty (0.7.0):** `DifficultyRules` scales wild animals' health (`creatureHealth`) and how many enemies live in a
  region (`enemySpawns`). Demanding: health x1.5, enemies x2. Relaxed and Normal: x1. `SurvivalWorld` copies both into
  the ecosystem each tick.
- **Safe spawn (0.10.1):** within 50 m of the world's spawn point (`SurvivalWorld::kSafeRadius`; `Ecosystem::safeCentre`
  and `safeRadius`) enemies never spawn, can't step in (`canStand`; one already inside may only step outwards), don't
  sense you while you're inside, give up a chase when you get in, and walk out if they find themselves inside.
  Neutrals come and go as usual. Scripted runs that place animals in front of you (`--animals`) turn it off.
- **Hibernation (0.12.0):** species with the `hibernate` trait (the bear) sleep through the winter
  (`Clock::season`), and hear a third as well as when sleeping normally.
- **Night (0.11.0):** schedules follow the real sun (`Clock::sunHeight`, `sunNoon`, filled by `SurvivalWorld::clock`):
  day animals are up from just before sunrise to just after sunset, so winter's long nights keep the night animals out
  longer; twilight animals rest only in the middle of the day. After dark each region near you also gets its night's
  **prowlers** (`Ecosystem::prowl`, `nightEnemies`, default 1): as many again of its night-schedule enemies (giant
  spiders and scorpions), once per night (`Clock::night`, which changes at noon). A prowler isn't one of the region's
  own, so killing one doesn't deplete it. By day they slip away once they've gone to ground, or as soon as they're
  more than 40 m from you and not after anyone.
- **Taming (0.7.0):** a species with a `tame` entry (rabbit, fox, deer, boar, wolf, elephant) lists its foods and a
  range of feeds. Holding one of its foods, without sprinting, draws it to you (`lured`); enemies only come if you
  crouch. Each feed from your hand (`Ecosystem::feed`, `SurvivalWorld::feed`) is one step; the last makes it tame: it
  leaves its herd, gets a name, and its home region records it as taken, so a wild one replaces it after `regrowDays`.
  Tame animals (`thinkTame`) follow you, rest where told to stay, catch up when more than 48 m behind, never get
  hungry, and are never put away with their region. Fighters (not skittish or wary, with an attack) go for whatever
  comes for you and join in when you strike; the rest run from what eats them. You can't strike your own; feeding one
  heals it. They're saved in the world's `life.tame` list.
- **The world provides a `Habitat`** (ground height, water, biome, obstacles, food), so `pb_life` doesn't depend on
  survival rules. `SurvivalWorld` owns the ecosystem and turns its hit events into damage, venom and death.
- **Attack styles (0.10.3):** `Attack::style` says how a blow is dealt: bite, swipe, kick, gore or sting (from the
  file, or from the damage type: claw swipes, pierce gores, a blunt kicker kicks). A kicker (zebra, horse, giraffe)
  turns its back on its target before the windup starts, so you can see it coming and step away. The elephant now
  charges and gores (pierce). `Attack::knock` and `toss` (metres per second) throw the victim back and up: each player
  hit carries a `HitEvent::knock`, which a raised shield cuts to a quarter or so (armour doesn't) and which the client
  adds to the walker's velocity. `Creature::struck` (seconds since the last blow) and `strikes` (a swiper alternates
  paws) let the renderer follow through.
- **Drawing:** `CreatureRenderer` poses each animal's Blender-made parts (`art/creatures`) from its mode: walk, hop and
  scuttle cycles, grazing, rearing, trumpeting, stinging, lying dead. Quadrupeds' legs have knees (0.10.3): an upper
  leg (`leg`) and a lower one (`shin`, its child) that bends forward at the knee in front and back at the hock behind,
  so feet lift as they swing, legs fold under a resting animal, and a running one gallops (front pair, then hind pair)
  with longer strides rather than quicker legs; animals step round when they turn on the spot. Each attack style has
  a windup and a blow: a lion rears and rakes a paw down and across, a kicker drops its head and lashes out behind with
  both hind legs, a gorer dips its tusks and throws its head up, a biter draws back and snaps. Past 45 m one stand-in
  mesh per colour is drawn. `HitEffects` plays the effects below. Scripted runs can hold animals side on at a point of
  their attack (`--pose 0.55`, `--pose 1`), lying down (`--pose rest`), in the air (`--pose fly`) or afloat
  (`--pose swim`) to check the poses.
- **Birds (0.21.0; `SpeciesDef::fly/cruise/lays`, `Creature::flying/perched/swimming`, `Mode::Fly/Perch`):** a species
  with `speed.fly` flies. `takeOff` lifts it, `steerAir` turns it towards a point and sets its height (climbing to
  `cruise` metres over the ground on a long leg, sinking as it nears, never below a clearance over the ground, climbing
  if the way ahead is blocked) and its speed (slowing on the approach), with a glide weight for the renderer; `flyTo`
  lands it within a metre of its goal (`land`: on a perch it settles for 20–60 s, `Mode::Perch`). `landSpot` picks a
  clear spot (water for swimmers), `fleeFlight` one 25–45 m away from a threat, or a perch from
  `Habitat::findPerch` (`WorldHabitat`: the crown of the nearest tall tree, or a rooftop column of built parts).
  Flocks: followers take off after a flying leader and hold a V slot behind it (`Mode::Fly`). At night `perch`
  species fly to a perch and roost till morning; a bird in the air with nothing to fly for comes down. Swimmers
  (`swim`) may stand on water at `Habitat::waterY` (`canStand`), prefer it when wandering, and `swimming` is set each
  frame; a dead flier falls (`update`). `steal`: a gull chases the food in your hand (`Observer::heldFood`), snatches
  it within 1.8 m (`takeThefts` → `SurvivalWorld` removes one from the hand and tells you) and flees with a 35 s
  cooldown; a wander flight is broken off for food in sight. `hiss` species have the `Buffet` attack style (wings out
  and beating, a blunt blow with knock). `disturb(at, radius)` (called when a nest is harvested) angers `guard_nest`
  adults nearby. `crow` (leader, once per dawn), `fan` (leader's call within 14 m), `migrate` (no spawning in
  winter), `honk` (a tame goose's notice when an enemy comes for you), `dabble` (tail-up feeding pose on the water).
  Tame birds with `lays` lay an egg a day (`Creature::eggs`, `laid`; saved), collected with `SurvivalWorld::collectEggs`
  from the pet window. The renderer (`Role::Wing`, `PoseState::fly/swim/fan`) sweeps the wings out (yaw at the
  shoulder) and beats them (roll) in the air, flutters them in a flee on foot, tucks the legs up in flight, sinks the
  body to the waterline when afloat, fans the leader's tail, and waddles (`gait: waddle` rolls the body).

The design this grows into:

- **Livestock (0.22.0; `SpeciesDef::growDays/milk/wool`, `Creature::female/grow/adultScale/milked/shornAt/shorn`):**
  every animal is rolled male or female at spawn (a group's leader male, or female for a `matriarch` species: the
  elephant); only females lay. A young one spawns part-grown (`grow` 0–0.6) at 60–84% of its `adultScale` and half to
  full health, and `update` grows it by world time elapsed (not ticks, so sleep and loads count) to adulthood in
  `growDays`. `milk {item, count, days}` and `wool {item, count, days}` on a tameable species: `Ecosystem::milk`
  gives `count` from a tame adult female once per `days` (`milked`), `Ecosystem::shear` from a tame adult once per
  `days` (`shornAt`; `shorn` is settled against the clock each update and the renderer skips the rig's `wool` colour
  group while it's set). `SurvivalWorld::canMilk/milk` need a bucket in hand, `canShear/shear` shears (tool kind
  `shears`, which the shears wear), both within `kFeedReach`; Husbandry adds up to `kHusbandryYield` more. The client
  uses them before feeding in the Use handler, in the aim text (", female"/", male" on sexed species, ", shorn") and
  on the pet card. The rig's `maleOnly`/`femaleOnly` part flags (`CreatureRenderer::Part`) pick the parts drawn.
- **Species and NPC behaviour:**
  - Each species is data plus behaviour code: senses, needs, activities, group structure, and responses to players.
  - A utility AI chooses what to do, and small behaviour trees carry it out.
  - Regional population counts run while no player is near. Animals spawn to match the counts when a chunk activates.
- **Navigation:** walkability grids per chunk, built from the lattice and updated on edits, with hierarchical pathfinding
  and flow fields for herds. NPC vehicles and traffic follow road, rail and sea-lane graphs.
- **NPCs and factions:**
  - NPCs have needs, jobs, schedules and a faction. Factions hold relations with players and with each other.
  - Combat is one outcome among several: fleeing, trading, bargaining.
  - Free Roam traffic and townspeople are optional NPCs on the same system.
- **Combat and hit effects (Phase 6):**
  - **A hit is an event.** It records attacker, target, point, surface direction, damage and damage type (cut, blunt,
    bullet). Gameplay only deals with damage. What the hit looks and sounds like is decided by the presentation layer,
    from the event.
  - **Effects are data.** Each creature, figure and material names its hit effects: particles, decals, sound, and a
    short flinch or knockback.
  - **A "Blood and gore" setting** chooses which effects play:

    | Setting | Creatures and figures | Surfaces |
    |---|---|---|
    | Off | Dust and small coloured chips; no red | Scuffs only |
    | Stylized | Red droplets shaped like tiny round plates that bounce, stack briefly and fade, matching the brick look | Small round splats that fade |
    | Full | Red spray particles, wound marks on the creature | Blood splats on terrain and builds that fade over about a minute |

  - Parts never get blood baked into their colour. Splats are decals with a lifetime and a cap on how many exist.
  - **Multiplayer:** hit events are replicated, and each player's own setting decides what they see. The server never
    sends effects.
  - **Age rating:** blood changes a game's age rating. Rating boards generally consider everything a player can turn on,
    not just the default, so the setting gives players a choice but doesn't guarantee a lower rating.

## 12. Economy, manufacturing and career (planned, Phase 5)

- **Items:** an item is (type, material, quality, condition). Parts are items, so what factories make is exactly what the
  editor places.
- **Processes, not recipes:** a process needs station capabilities (heat, precision, molding), inputs, energy, time and
  tooling. Stations are assemblies, so a better-built station can run better processes.
- **Manufacturing machines** (processors, molding, extrusion, recycling, assembly, sorting, conveyors, storage) form a
  logistics graph. Its throughput runs as rates when nobody is watching.
- **Career:**
  - The company (funds, facilities, employees, reputation, a product catalog) is a mode on top of these systems.
  - **Contracts** state requirements: for example, a vehicle under a price that carries a load at a given speed.
  - The finished product is **tested in simulation** against them: cost from its bill of materials, function from
    physics test runs, reliability from wear and connection strength.
  - Research opens new processes and materials. Progress comes from money, capacity and reputation, not player levels,
    and nothing forces a linear order.

## 13. Survival and game modes (planned, Phases 4 and 6)

**Survival** (detail in SURVIVAL_SPEC) sits on sections 9–12: resources, specialised workstations, needs with difficulty
presets, wildlife, NPCs, agriculture and energy. The seasons, food, farming, husbandry and village design, and its
releases from 0.11 on, are in [FARMING_PLAN.md](FARMING_PLAN.md).

**Sky and calendar (built, 0.11.0; `survival/Sky`, `render/SkyRenderer`).**
- `skyAt(time, daySeconds, seasonDays)` is pure arithmetic: where the sun, the moon and the stars are, and the moon's
  phase. The world is at 40° N. The sun goes round the ecliptic once a year, tilted 23.4°, so days run from about 9 hours
  in midwinter to 15 in midsummer; the moon runs ahead of it, full every 8 days, and a winter full moon rides high.
  The night sky turns once a year, so different constellations are up in different seasons.
- `calendarAt` gives the day, the season (spring, summer, autumn, winter), the day of the season and the year. A world
  begins on day 1 of spring (the equinox). `WorldInfo::seasonDays` (6, 12 or 24 in the New world menu; default 12) is
  saved as `seasonDays`; worlds from before 0.11 get 12. New worlds have 20-minute days.
- `SurvivalWorld::sunHeight` is the real sun's, so the day-night temperature swing is wider when the sun stands higher
  or the nights are longer. Seasonal temperatures come in 0.12.
- The client draws the sky first, writing no depth (`SkyRenderer::draw`): stars (three brightnesses) once the sun is
  down, the sun as a disc that reddens near the horizon, the moon lit by the sun so it shows its phase, and a bowl in
  the sky's colour below the horizon. Lighting follows the same sun; by night the moon lights the land as brightly as
  it is full and high. Look up at a constellation at night and its lines show and its name appears under the
  crosshair. The HUD reads "Day 5 of Spring, year 1"; the moon's phase is there to see in the sky, not named (0.15).
  Scripted runs can go to a day with `--day N`.

**Seasons (built, 0.12.0; `world/Climate`).**
- Each biome has a seasonal swing (`seasonalSwing`: taiga ±16 °C, tundra 14, arctic 12, temperate forest and
  grasslands 11, mountains 10, desert, badlands and swamp 8, volcanic 5, ocean 4, savannah 3, jungle and tropical coast
  2). `seasonCurve` peaks a quarter of a season after the longest day and bottoms out a quarter of a season after the
  shortest; `SurvivalWorld::airTemperature` adds `seasonalOffset` to the column's yearly mean, so the new world's first
  days of spring are a little cooler than the year's average.
- **Snow** is a pure function of a column and the day (`snowChance`, `snowy`): it lies when the day's mean is -2 °C or
  colder, not at +1 °C or warmer, and in patches in between (rolled on a 4-cell grid). `meshChunk` takes the day
  (`Calendar::dayFraction`) and turns the top face of each column's uppermost run to `Mat::Snow` where it lies. Each
  chunk mesh keeps the range of its columns' means and swings (`ChunkClimate`); when the day changes,
  `TerrainRenderer` re-builds in the background only the chunks where `sameSnow` says the snow could have come or gone,
  nearest first and after missing and edited chunks.
- **Leaves and fruit:** a feature's `foliage` is evergreen, deciduous or withers, and its `leaves: true` model is the
  part that changes. `leafStage` gives today's `LeafStage` from the season and the day's mean where it stands:
  deciduous leaves bud in a cool spring, turn (each tree its own gold, orange, red or brown, from its id) and fall as
  autumn cools, and are gone through a cold winter; grass, reeds and bushes wither brown in the cold, and in the
  savannah's dry autumn and winter. Models and drops with `seasons` only show and drop then (berries in summer and
  autumn, nuts in autumn, wild grain in summer and autumn, mushrooms in spring and autumn); jungle and tropical coast
  (`tropical`) have everything all year. `SurvivalWorld::seasonLook` sets `Feature::leaves` and `inSeason` in
  `standingFeatures` and `findFeature`; the client re-looks its loaded features over a few frames each new day, and
  `NatureRenderer` colours or hides the models (the merged batches' signature includes the look).
- **Hibernation:** the `hibernate` trait (bears) keeps an animal asleep all winter (`Clock::season`), hearing a
  third as well as a sleeping one normally does.
- **Frozen water** (0.14): on a day whose mean is at or below `freezeBelow` (-2 °C for ponds and lakes, -6 °C for
  the sea), the top cell of open water (`kIceY`, y = -1) is `Mat::Ice` (`frozenOver`), thick enough to walk on; the
  water under it stays liquid. `Terrain` holds the day (`setIceYear`, set by `SurvivalWorld` every tick, on load
  before the terrain edits, and by `setTime`): `cell`, `surfaceY` and the collision test see the ice; `openWater` is
  water with nothing solid between it and sea level, which is what drinking and filling a pot need. Cutting the ice
  (a pick, or an axe) stores an Air edit at `kIceY` (a hole), which `setIceYear` sweeps away when the day changes, so
  a hole freezes over again the next day (or thaws with the rest). `meshChunk` adds the day's ice to each frozen
  column as an edit unless an edit is already there, and `ChunkClimate` knows whether a chunk has open water and
  whether any of it is the sea's, so `sameSnow` re-meshes a chunk when its ice could change. The water sheet at
  -0.03 m sits inside the ice slab, out of sight, and shows in holes.

**Food spoilage and storage (built, 0.13.0; `survival/Spoilage`, `SurvivalWorld`).**
- Food with a `"shelf"` (game days it keeps at 20 °C) spoils; everything else keeps. `ItemStack::fresh` runs from 1
  (fresh) to 0. `spoilRate` doubles every 10 °C warmer and halves every 10 °C cooler; frozen (below 0 °C) it is a
  twentieth of the 0 °C rate. `Keeping` is where food is kept: its temperature, the world's setting and a sealed jar's
  `dryKeep` (dry foods keep longer). Stacks merge by count (`addToStacks`, `moveStack`), and `Inventory::remove`
  reports the freshness of what it took.
- **Stages** (`freshStage`): fresh above 0.5, stale (70% of the food's worth) to 0.2, spoiled (40%, and a 50% chance
  of food poisoning, halved for `"cooked"` food) below; at 0 a stack turns into its `rotsTo` (`pb:rot`), count for
  count (`spoilStacks`). Cooking keeps freshness: a `Job` carries the average freshness of the food that went in, and
  what comes out is as fresh (`Tray::fresh` keeps it in a station's tray).
- **Food poisoning** (`Player::sick`, 3–6 minutes): hunger and thirst drain twice as fast, stamina comes back at half
  speed (`Exposure::sick`), and every 30–60 seconds you lose some of what you ate. A notice says when it passes.
- **Where food is kept:** the pack spoils at the air temperature where you stand, every second. A **container** is a
  station with `"container": {"slots", "dry"}` (crate 9, chest 18, storage jar 6 with dry food ×2); its
  `Station::items` and trays catch up every 10 seconds (`catchUp`), stepping an eighth of a day at a time through the
  day and the seasons, so a gap still sees the nights and the winter. Its storage temperature
  (`storageTemperature`) is the air's, plus up to 8 °C in the sun if nothing is over it (`underSky`), blended towards
  the ground's (`groundTemperature`: the column's yearly mean with a quarter of the seasonal swing, half a season late)
  by `burial`: its middle 1 m below the ground as generated counts for half, and 1 m of earth or bricks straight over
  it for the rest. A proper cellar in temperate land holds about 10 °C all year.
- Actions: `store`, `retrieve`, `storeAll` (food from anywhere, or everything below the hotbar), `takeAll`,
  `moveInContainer`. A container must be empty to pick up.
- **Setting:** `WorldInfo::spoilage` Off / Slow / Normal / Fast (×0, ×0.5, ×1, ×1.5), chosen in the New world menu
  (it follows the difficulty, Slow on Relaxed, until changed). Saved as `spoilage`; worlds from before 0.13 get their
  difficulty's default. Stacks save a fourth number, their freshness, when it isn't 1 (old saves load fresh); jobs and
  trays save theirs; containers save `items` and `updated`; food poisoning saves `sick` and `retch`.
- The client draws a freshness bar on food (green, yellow when stale, brown when spoiled), says in tooltips how long
  it has here ("Fresh: stale in 3 days here"), tags "Food poisoning" on the HUD, and opens a container window: where
  it stands (out in the sun, in the shade, partly buried, a cellar), its temperature and how much longer food keeps
  there than at 20 °C, its slots and your pack (click to move a stack, right-click one).

**Preserving and ice (built, 0.14.0; `survival/Spoilage`, `SurvivalWorld`, `world/Climate`).**
- **Melting:** an item with `"melt"` (ice 10, snow 3) melts above freezing: `ItemStack::fresh` is how much is left,
  and it's gone at 0. A lone piece lasts `melt` days at 1 °C above freezing (a day at 10 °C for ice); n pieces kept
  together (a container, the pack or a tray) melt from their surface, so each lasts n^(1/3) times as long
  (`meltLoss`, `meltingPieces`). Turning the Food spoilage setting off turns melting off too. `ItemDef::wastes`
  (spoils or melts) decides what has a bar and what catches up.
- **Iceboxes:** a container with `"insulation"` (icebox 12 slots ×6, ice house 36 slots ×20) keeps its food at
  `kIceboxC` (2 °C) while it holds ice or snow (`Keeping::iced`, worked out each step in `spoilStacks`), and its ice
  melts `insulation` times slower at the container's storage temperature, so an ice house sunk into a cellar keeps a
  winter's ice into the next summer. "Put away food" moves ice too.
- **Snow and ice:** digging the top cell of the ground where snow lies today also gives `pb:snow`; four pack into ice
  by hand. Ice is cut from frozen water with a pick or an axe (`digToolSlot`). Snow and ice melt into a pot of water
  at a campfire, and can be eaten for a little water.
- **Sun stations:** a station with `"sun": true` (drying rack, salt pan) works only while the sun is up and nothing is
  over it (`stationWorking` says "Waiting for the sun" or "Needs open sky"), at `stationSpeed`: (storage temperature
  in the sun + 5) / 30 × (1.3 - 0.6 × the column's moisture), clamped to 0.2–2. `tick` scales the station's time by it.
- **Foods:** salted meat (2 raw meat + 1 salt, by hand with a knife; keeps 60 days at 20 °C, and makes you thirsty:
  food `thirst` can be negative), jerky (raw meat on the rack; 90 days, dry), dried berries and mushrooms (120 days,
  dry), pemmican (jerky, dried berries and nuts pounded at a workbench; 240 days). Salt comes from the salt pan (a pot
  of seawater, 2 salt, slow and free) or boiling a pot at a campfire (1 salt). Outputs keep the freshness of the food
  that went in.
- The client draws a pale blue bar on ice and snow ("Melting: gone in 2 days here"), says in an icebox's window
  whether it's iced, how cold it keeps food and how long its ice will last, and in a sun station's window how fast it
  works there. `--open STATION` opens the last placed station of a kind (testing).

**Boats (built, 0.17.0; `survival/Vessel`, `survival/SurvivalVessels`, `game/SurvivalGame`).** A boat is whatever
the player builds: there is no boat item. The only boat parts are ones that do something, made at a workbench: a
rudder (6 planks, 2 cordage), an oar in its oarlock (2 planks, a stick), a mast (2 logs), a square sail or a large one
(fibre, cordage, sticks) and an anchor (4 stones, 4 cordage, a plank).

- **Launching:** using a rudder fixed to a hull at the water's edge launches everything stud-connected to it (up to
  6,000 parts and 80 m across), as one `Vessel`. Its keel must be within 0.6 m of the sea, with open, unfrozen water
  under its footprint. The parts move out of the world's `Scene` into the vessel's own, keeping their ids, in a lattice
  whose origin is at the rudder. Workstations standing on the hull go aboard with it (`Station::vessel`).
- **Hull model** (`Vessel::rebuild`): cells of a stud by a plate by a stud. Solid cells displace water and carry the
  parts' mass; empty cells walled in on their own layer are the insides, dry until water reaches them from below the
  waterline (a hole, or the gunwale dipping under), then filling and draining over seconds. The faces open to the
  water outside take pressure and skin drag. `insideTops` gives the top of each column's insides, for drawing.
- **Forces** (`Vessel::step`, 240 Hz substeps): buoyancy by column against the swell (`world/Waves`, the same heights
  the water is drawn with); weight aboard (you, 80 kg, and stations by volume); water drag against the current; the
  rudder as a foil; oars (one person's 800 N shared among the oars that reach the water, the two sides opposed when
  turning); sails from a table of drive and side force by the wind's angle, the drive along the centre of mass's line
  so an off-centre mast doesn't slew the boat; the anchor's line within its rope's scope; springy contact with
  friction where the hull rests on the bottom or on something built. Wind (`SurvivalWorld::windAt`) is the prevailing
  wind turned slowly by noise, 3–8 m/s with the sea state, in gusts.
- **In the world:** vessels within 320 m of you are stepped each tick; further ones wait where they are. Building,
  dismantling and placing stations aboard work in the vessel's lattice (`placePartOn`, `dismantleFrom`,
  `placeStationOn`), with the same checks as on land. A boat whose rudder is dismantled stays afloat; one with no parts
  left is gone. A capsized boat can be righted from beside it.
- **Aboard** (client): you stand on a deck when something of a vessel is under your feet (`vesselUnder`). Each frame
  your feet are taken in the vessel's frame before the world ticks and put back after, so it carries and turns you.
  Collisions against a vessel test your box stood upright in its frame (`vesselSolid`), so a heel or a turn never
  reaches into what's beside you. At the helm (`takeHelm`, standing just forward of the tiller): W/S row, A/D steer,
  T sets or furls the sails, X drops or weighs the anchor (it fails if the water is deeper than the rope), E leaves.
- **Drawing:** each vessel is one frame matrix (from `pos` and `rot`, relative to the floating origin); its parts are
  drawn through it, oars sweeping while you row and set sails swung round to the wind. A depth-only lid at the top of
  the hull's insides (or just under your eye, if you're down in them), drawn before the water, keeps the sea from
  showing inside a dry boat; a swamped one has no lid.
- **Saving:** world.json lists each vessel (its pose, motion, sails, anchor and how flooded it is); its parts are in
  `vessels/v<id>.pbb`. Stations aboard save which vessel they're on.

**Digging (built; area digging 0.18.2; `SurvivalWorld::digCells`, `canDig`, `dig`).** A cell is one stud across and
one plate high. Its material says which tool digs it well (`MatInfo::tool`: a shovel for earth, sand, gravel, clay,
mud and snow, a pick for stone and ice, an axe also cutting ice) and how long it takes by hand (`hardness`); a pick
needs copper for basalt, and a shovel digs at 0.4 × hardness / speed, a pick at 0.8 ×.
- **Patches:** with a tool, one dig breaks up to `kDigSpan` × `kDigSpan` (5 × 5) cells across the aimed face, one cell
  deep: on a top or bottom face 5 × 5 studs, on a side 5 studs across by 5 plates. A cell joins the patch if it's
  solid, open on the side you dig from (cells under other ground are left), dug by the same tool (a shovel leaves the
  rock in a bank of earth), breakable by it (its tier), and has nothing built, placed or growing on it
  (`gatherBlockers` / `blockedBy`, gathered once for the patch). By hand, or sneaking, it's the one aimed cell.
- **Cost:** a patch of n cells takes the sum of their times / √n, and tires you (3 stamina a cell alone) and wears the
  tool by √n digs' worth: a full 5 × 5 costs five single digs. What it breaks comes as one stack per kind
  ("+ 25 Dirt, 25 Snow"); snow lying on top of each column comes too.
- **Client:** the patch is outlined round the aimed cell, the target line gives its size, and the hint offers Sneak for
  a single stud. `canDig(c, seconds)` and `dig(c)` still dig the one cell.

**Farming (built, 0.19.0; `survival/Farming.cpp`, `SurvivalWorld::till/sow/water/reap`, `data/survival/crops.json`).**
- **Plots.** A hoe (wood, copper, bronze or iron; kind "hoe", also a weak blunt weapon) held while you Work on grass,
  earth, moss or mud turns a 2 × 2-stud plot (`kPlotSpan`), its corner even in x and z so plots tile. The four cells
  must be the top of their columns, level, dry, not snowed on, not frozen (the day's mean temperature above 0 °C) and
  carry nothing built, no tree and no rock; small plants are cleared by the hoe. The cells become `Mat::Tilled`
  (`TilledWet` while watered), which a shovel digs as dirt. Tilling takes `kTillSeconds` / tool speed and 4 stamina.
- **Growth.** `CropDef`s come from `crops.json`: days to ripen, the daily-mean range it grows in, frost (tender dies
  below 0 °C, hardy below −8, very hardy below −12; `overwinters` lies dormant instead), days a watering lasts (low 3,
  medium 2, high 1.5), yields, fertility taken and given back, four stage feature ids and sowing notes. Each whole
  game day (`updatePlots`, by the plot's `day`) a wet plot whose mean (`dailyMeanAt`, the noon air temperature) is in
  range grows `1 / days` × (1 + Farming × `kFarmingGrowth`), halved when fertility is under 30. Dry plots wait, and
  the crop dies after `kDryDaysToDie` (3) dry days. Ripe crops stand `kOverripeDays` (4) at full yield, then go over
  at half, and rot after `kRotDays` (10). A dead crop shows withered, and is cleared by reaping or tilling it.
- **Water.** Water within `kPlotWaterCells` (13 studs) of a plot no higher than `kPlotWaterRise` keeps it wet; otherwise
  Use a pot of water on it (the pot comes back empty). Fertility starts from the earth turned (grass 70, forest 80,
  jungle 75, dry grass 50, moss 40, dirt 60, mud 70), drops by the crop's take at harvest (less with Farming), rises by
  the legumes' give-back, and recovers 3 a day up to 60 on a bare plot.
- **Crops as features.** A growing crop is a `Feature` with id `cropFeatureId(plotKey)` (a bit pattern no grid feature
  can have), its def the crop's stage by growth (`cropStage`: under 0.25, 0.6, 1, ripe). `standingFeatures` appends them
  and drops the wild plants on tilled cells, so the nature renderer, aiming and harvesting see them like any plant;
  `canHarvest`/`harvest` route crop ids to `canReap`/`reap`, which rolls each yield × (1 + Farming × `kFarmingYield`),
  halved over-ripe or on poor earth. Seeds come from the eleven wild plants (`wild_wheat` … `wild_peanut`, by biome,
  seeds in season) and from the harvest of grains, legumes and potatoes themselves.
- **Saving.** `plots` in the world file: cell, crop id, growth, water, dry and ripe days, fertility, dead, nearWater and
  day. Digging a tilled cell out, or burying it, drops the plot. `--farm DAYS` on the command line levels and plants a
  demonstration field.
- **Client.** The hoe outlines the plot it would turn (green) and the target line says why not; the aimed plot or crop
  shows its state ("Wheat, ripe, dry 1 day, poor earth"); Use with seeds in hand sows, with a pot of water waters;
  the hoe has a held pose; the F1 help has a Farming paragraph.

**Brewing (built, 0.20.1; `FoodInfo::strength`, `Player::tipsy`, `Exposure::tipsy`, `tipsyWork`).**
- A drink is a food with `strength`: `consume` adds strength × freshness to `Player::tipsy` (0..100, saved), which
  fades at 100 per kTipsyFadeSeconds in `tick`. `Exposure::tipsy` warms `feltTemperature` by up to kTipsyWarmC, and
  `tipsyWork` scales every work time (digging, harvesting, tilling, reaping, hand crafting) down to 1 − kTipsyWork.
  Thresholds kTipsyLow (tipsy) and kDrunk (drunk) pick the HUD tag and the messages; reaching 100 sets food
  poisoning for a minute and drops tipsy to kDrunk. Processes: ferment_wine/berry_wine/peach_wine, ferment_cider,
  brew_ale, brew_kvass at the crock; barrel_wine/cider/ale and age_wine at the barrel (`station_barrel` in
  `art/nature`, staves and rope hoops as groups).

**Orchards (built, 0.20.0; `CropDef::perennial`, `Plot::fruit`, `SurvivalWorld::updatePlots/perennialNote`).**
- **Perennials.** A crop with `perennial: true` (strawberries, blueberries, grapes, apple, peach, apricot, orange,
  lemon, lime) is planted from its `seed` item (a runner, cutting or sapling, dropped now and then by the wild
  plant) and grows to `growth` 1 like an annual, in `days`. Then it stays. Its `Plot` carries `perennial`, `fruit`,
  `fruitedDay`, `chilled` and `blightDay` (saved when perennial). Each day in `updatePlots`, a grown perennial without
  fruit sets fruit when the season is in the crop's `fruit` seasons (any season in a tropical biome), it last set
  fruit at least a season ago, the plot is wet and the day's mean is in the crop's range; `chill` crops also need a
  freezing night since their last crop (`chilled`, set by any night below 0 C), `lateFrost` crops none in the
  kBlossomDays before their season (`blightDay`, which blocks fruit set until that season has passed). Fruit hangs
  for kRotDays (half yield after kOverripeDays), then drops. `Plot::ripe()` is "in fruit" for a perennial, so the
  client's reap path picks it: `reapPlot` takes the yields (a smaller `fertilityTake`) and clears `fruit`, leaving
  the plant. A grown perennial doesn't die of drought (drought only stops fruit set); a young one does. `canTill` on
  a live perennial that isn't in fruit grubs it up (twice the tilling time); in fruit it says "Pick the fruit first".
  `cropStage` for a perennial: planted (< 0.35), young, grown, in fruit; the stage features carry the plant's
  `foliage` so `cropFeature` gives deciduous trees their bare winter look through `world::leafStage`.
- **Models.** `art/nature/crops.py` builds each perennial's four stages (a shared `crop_sapling` for trees): dwarf
  trees from a lathe trunk and limbs (`_wood`), a `canopy` crown and fruit balls over its surface (`_fruit`); the
  blueberry a shrub of stems; the grape vine a stake, a wound trunk and a cross-arm with a hedge of leaves and
  bunches; strawberries rosettes with runners and berries. Wild `wild_strawberry`, `wild_blueberry`,
  `wild_grapevine`, `apple_tree`, `peach_tree`, `apricot_tree`, `orange_tree`, `lemon_tree` and `lime_tree` reuse
  the stage-3 models, their fruit group shown only in season.

**From field to table (built, 0.19.1; `SurvivalWorld::reap/sickleNeighbours/fertilize`, `data/survival/processes.json`).**
- **Sheaves.** Wheat, barley and rye yield sheaves (2–3) and a little loose grain to sow (1–2); maize stays cobs. A
  sheaf threshed on a threshing floor (a 5 × 5 stone slab) with a flail (tool kind "flail", two sticks and a cord)
  gives 2 grain and 1 straw. A quern (two stones, made at the stoneworking bench) grinds 3 grain to 2 flour, or maize
  to cornmeal; a bread oven (clay on stone, `fuel`, with a lit glow model like the furnace) bakes 3 flour and a pot of
  water into 2 loaves (bread, barley bread, rye bread that keeps 10 days, cornbread), each worth far more than a
  flatbread. A crock (shaped from clay, fired at a campfire) ferments 2 cabbages and a salt, with a knife, into 3
  sauerkraut (90-day shelf, a greens food). These are ordinary stations and processes: nothing in the rules knows them
  by name.
- **Sickles.** Tool kind "sickle" (flint by hand; copper, bronze, iron cast or forged; also a weak cutting weapon).
  With one in the pack `canReap` is quicker than with a knife (speed × 1.6), and `reap` on a grain plot also reaps the
  eight plots round it (`sickleNeighbours`: the 3 × 3 of plot keys, those with ripe or dead grain at about the same
  height), wearing the sickle a use per plot and stopping if it breaks; `reapPlot` does one plot's yields, fertility and
  skill, and the message tallies everything ("+ 7 Sheaf of wheat, 4 Wheat (3 plots)"). `canReap`'s message counts them
  ("Reap the wheat and 8 more").
- **Compost.** A compost heap (sticks, cord and leaves, by hand) turns straw and leaves, leaves and grass, or rot into
  compost. `canFertilize`/`fertilize(cell, slot)` use one compost on a plot for `kCompostFertility` (25) fertility, to
  100, and a Farming point; the client's Use with compost in hand does it, with a "feed the earth" hint.
- **Straw and salt.** Straw bundles into hay (4 straw and a cord → 2), a tame food of the grazers that eat wild grain
  (`species.json`). Salt flats (`salt_flat` in `features.json`, mineral, deserts and badlands) are gathered by hand for
  1–3 salt and regrow in 12 days.
- **Models.** `art/nature/build_nature.py`: `station_compost_heap` (heap, frame, straw), `station_threshing_floor`
  (floor, grain), `station_quern` (stone, handle), `station_bread_oven` (dome, stone, glow), `station_crock` (clay, lid)
  and `salt_flat`; `art/weapons/build_weapons.py`: `sickle` and `flail` (held with poses of their own). The `--demo` kit
  places the five stations with the oven baking.

**Skills (built, 0.19.0; `Skill`, `SurvivalWorld::gainSkill/skillLevel`).** Five skills rise by doing, each to level
10 (`skillLevel` = √(xp / 20), so each level costs more): Mining (every stud dug), Farming (tilling 3, sowing 1,
reaping 5), Husbandry (feeding 3, taming 15), Crafting (1.5 a batch, by hand or at a station) and Survival (gathering,
butchering 6, kills 8). What they change, each as a fraction of level 10: Mining digs up to `kMiningSpeed` (30%) quicker;
Farming reaps `kFarmingYield` (30%) more, grows `kFarmingGrowth` (15%) quicker and takes that much less from the earth;
Husbandry tames with `kHusbandryFeeds` (30%) fewer feeds; Crafting works through hand and station jobs `kCraftingSpeed`
(25%) quicker; Survival gets `kSurvivalDrops` (30%) more from wild plants and dries and salts `kSurvivalSun` (25%)
quicker in the sun. A level-up is announced ("Farming 3!"). The pack's Skills panel draws each with a bar to the next
level and a tooltip of what it does. Saved in the player's `skills`.

**Weapons (built, 0.9.0; `Rules::weapon`, `SurvivalWorld`).** A weapon is a tool item whose kind sets how it fights;
any value can be overridden per item in `items.json`.
- Melee kinds, at tier 0 (each tier adds 30% damage): knife, axe, pick, hammer, shovel, spear, club, mace, sword,
  war axe. Besides damage, reach, swing time and damage type, a kind has traits:
  - **stagger**: a hit stuns the animal (`Ecosystem::stagger`): it stops, and an attack it was winding up is lost.
    Bigger animals shake it off sooner (divided by the square root of health / 60). Clubs, maces, hammers.
  - **sweep**: a share of the damage goes to every other animal (not your own) within reach in a 120° arc. Swords
    (50%), war axes (35%).
  - **charge**: a damage multiplier against an animal chasing you at speed. Spears (×1.6).
  - **stamina** per swing, by weight: 2 for a knife up to 6 for a war axe.
- Ranged kinds (bow, sling) have `ammo` (a kind: "arrow", "shot"), `draw` (seconds to full), `launch` (m/s at full)
  and `power`. Ammo items carry `"ammo": {kind, damage, type, stagger, recover}`; stones are sling shot.
  - Hold to draw (`drawWeapon`), let go to shoot (`loose`). Under a fifth of a draw doesn't shoot. Damage is
    ammo × power × (0.25 + 0.75 × draw), speed launch × (0.4 + 0.6 × draw). The best ammo in the pack goes first.
  - `Projectile`s fly under gravity in short steps, checking animals (`Ecosystem::raycast`), the terrain (marched every
    8 cm) and built parts (`Scene::raycast`). A hit on an animal is a normal hit from the player, doubled on a sleeping
    one. Where it hits or lands, `recover` decides whether it lies whole: walk within 1.6 m to pick it up. Spent
    ones last 5 minutes.
- The client draws what you hold in first person from `art/weapons` (Blender-made, one mesh per colour group, the
  "head" tinted with the item's colour), with a chop, a thrust, a bow that draws an arrow back, a whirling sling, and
  a draw meter under the crosshair. Tooltips give each weapon's numbers and traits.
- 0.10.0 adds thrown and spear-thrower weapons and recovery:
  - **Javelins** are tools of kind `javelin` that are also their own ammo (`"tool"` and `"ammo"` on one item, stacking
    5): `ammoSlot` returns the hand slot, and throwing one doesn't wear the rest (`Inventory::wear` on a stack takes
    one and refreshes the durability). The **atlatl** throws darts; the **slingshot** shoots stones, quicker to draw
    and softer than a sling.
  - A shot that hits an animal and survives its `recover` roll **lodges** in it (`SurvivalWorld::lodged_`, by
    creature): butchering gives them back. Spent shots lying whole are saved (`player.spent`), and can be aimed at
    (`raycastProjectile`, a sphere round the visible part) and picked up with Interact (`pickUp`) as well as walked
    over.

**Iron, steel, armour and shields (built, 0.10.0; `Rules`, `SurvivalWorld`).**
- Tiers: 0 stone or wood, 1 copper, 2 bronze, 3 iron, 4 steel. An **iron outcrop** needs a tier-1 pick. A furnace
  smelts ore into a **bloom**; the **anvil** (a station that needs a lit furnace within 4 m, like the casting station)
  hammers it into an ingot and forges iron and steel tools, weapons, shields and armour (all need a hammer). Steel is
  made at the furnace from iron and charcoal. Leather is tanned at a workbench.
- Items can carry `"armor": {slot, cut, blunt, pierce, weight, warmth, durability}` or `"shield": {block, arc,
  stamina, weight, durability}`; they stack 1 and wear by the damage they take (`ItemDef::maxDurability`).
- `Player::worn` holds shield, helmet and body (`WornSlot`). `putOn` swaps a pack slot with what's worn there;
  `takeOff` puts it back in the pack. Saved as `player.worn`.
- A blow on the player goes through `SurvivalWorld::guard` after difficulty scaling:
  - A **raised shield** (`setBlocking`, with where you look) covers blows whose attacker is within `arc` degrees
    of your facing. It stops `block` of the damage for `stamina` per point (less if you're out of breath), wears by
    what it stopped, and staggers the attacker (0.25 s + up to 0.6 s). You can't strike or draw behind it, you move
    at half speed, and stamina barely comes back while it's up.
  - **Armour**: pieces stack as layers, `1 − Π(1 − p)`, capped at 85%. Bites count as half cut, half pierce; claws
    as cut; stings as pierce, and venom shrinks with the damage. Each piece wears by its share of what was stopped.
  - The `HitEvent` says `blocked` and how much `armour` took, for the client (a blocked blow jolts the shield and
    doesn't flash red).
- What you wear changes the body: `load()` (kg) slows you (0.6% a kg, at most 10%) and makes sprinting cost more and
  breath come back slower (`Exposure::load`); `wornWarmth()` adds to the felt temperature (`Exposure::clothingC`,
  mostly lost when you swim), so a hide coat keeps you warm in the tundra and plate makes you thirsty in the desert.
- The client draws the worn shield at your left, raised across in front while Block (Z) is held; the inventory has a
  Worn row (click to take off; right-click armour in the pack, or use it from the hand, to put it on).

**Nutrition (built, 0.8.0; `survival/Needs`).** Hunger says how full you are; the diet says what you've been eating.
- Four food groups: protein, starch, produce (fruit and greens) and fat, each 0–100, in `Needs::diet`. Each food's
  `"food"` entry in `items.json` gives what it adds to them (unknown keys are an error). Every group has several
  sources, and no raw food covers all four; stews at a campfire feed every group.
- The groups run down slowly (`dietMinutes`: 300 / 160 / 100 real minutes on Relaxed / Normal / Demanding), faster
  with effort.
- `dietState()` says what the diet does now. All groups at 50 or more: **well fed** (health regen ×1.5, stamina ×1.2,
  hunger drains ×0.85). Below 25, each group costs something of its own: protein (blows ×0.75, work ×0.8), starch
  (stamina ×0.6), produce (no healing), fat (chill ×1.4). An empty group takes `dietDamage` health a minute (none on
  Relaxed).
- **Food fatigue:** `Player::fatigue` counts recent meals of each food (big meals count more, `mealWeight`). Each one
  fills you less, by `sameFood` (0.12 / 0.2 / 0.25) per meal, down to a quarter (`varietyFactor`): hunger, food groups
  and healing alike. It fades over about 12 minutes per meal, and is capped so even a binged food comes back within
  the hour.
- "You're full" only when a food would add nothing you're short of, so you can still eat greens on a full stomach.
- Saved in the world's player file (`needs.diet`, `player.fatigue`); older worlds start each group at 70.
- The client shows four diet bars under the needs bars, tags (Well fed, Weak, Low energy, Run down, Feeling the cold),
  a Diet section in the inventory, and what each food gives and how well it fills you now.

**Material tiers** (relative gameplay values, 1–10):

| Material | Hardness | Toughness | Strength | Corrosion resistance | Conductivity | Workability | Made by |
|---|---|---|---|---|---|---|---|
| Wood | 2 | 6 | 3 | 3 | 0 | 9 | Felling, sawing |
| Stone (flint, granite) | 7 | 1 | 4 | 9 | 0 | 2 | Knapping, grinding |
| Copper | 3 | 8 | 3 | 6 | 10 | 8 | Smelting ore with charcoal |
| Bronze (copper + tin) | 4 | 6 | 5 | 8 | 3 | 6 | Alloying, casting |
| Wrought iron | 4 | 8 | 5 | 3 | 2 | 5 | Bloomery, forging |
| Steel | 5 | 8 | 7 | 3 | 2 | 5 | Carbon control in a furnace |
| High-carbon steel (hardened) | 8 | 3 | 8 | 3 | 2 | 2 | Steel, quench and temper |
| Plastic | 2 | 6 | 2 | 10 | 0 | 9 (molded) | Resin or oil, then molding machine |

- **What a material is good for comes from its properties.**
  - Copper is softer than stone but bends instead of shattering.
  - High-carbon steel holds the best edge but is brittle.
  - Ordinary steel stays better for axles and frames that take shocks.
- **Early parts** are carved wood, fired clay or dressed stone in the standard shapes, weaker and heavier.
- **Plastic is a mid-game milestone:** it needs a polymer source and a molding machine.

**A mode is data plus modules:** a `GameRules` file plus the list of modules it turns on. The file sets the part source,
gravity, destruction, hazards, physics settings, needs, world size and difficulty.

- **Creative** has an unlimited part source, instant blueprint spawning, and optional gravity and destruction.
- **Free Roam** has a generated world with needs off.
- **Career** adds the company and contracts.
- **Survival** turns everything on.
- **Multiplayer** combines with any mode.

## 14. Multiplayer (planned, Phase 7; designed for from Phase 1)

- **The server owns the state.** Clients send input and construction commands; the server validates, applies and
  broadcasts them. Single player runs the same server inside the game process.
- **Commands from Phase 1 are already the replication stream.** Their stable ids, deterministic application and state
  hash are there so multiplayer doesn't need a rewrite.
- **Interest management by chunk.** Physics is snapshotted by the server, and clients predict the vehicle they drive.
- **Admin controls:** permissions, construction limits (parts per player or per assembly), physics settings and
  moderation tools are server rules.
- **Blueprint trading** reuses the blueprint format.

## 15. Rendering at brick scale (survival world built; instancing planned)

**Built (0.5.0): the survival world**, aimed at PCs from the last five to ten years and integrated graphics:

- **Culling.** `BrickRenderer::begin` works out the camera's view volume. Terrain chunks, merged nature, nearby
  features, workstations, animals, hit effects and placed parts are drawn only when their box or sphere is inside it,
  or (with sun shadows, 0.18) when their shadow can fall inside it: then only into the shadow map.
  Animals off screen keep living, moving and hunting (`pb_life`); they just aren't drawn.
- **Terrain: one draw per chunk.** The mesher merges flat tops into rectangles and side walls into strips, and puts each
  material's colour on the vertices. The `polybrick_terrain` shader (precompiled in Foundry) tiles a stud on faces that
  face up and a plate side elsewhere, from one two-tile texture, so the studs stay without costing geometry. Distant
  chunks merge 2 × 2 and 4 × 4 columns.
- **Nature: three levels of detail, merged per chunk.** Studded Blender models up close, drawn one by one; stud-less
  models with merged faces in the middle distance; models coarsened to 2 × 2-stud, 2-brick blocks far away
  (`art/nature`). Middle and far features of a chunk are merged into one mesh with a colour per vertex
  (`polybrick_litvc` shader), built within a 3 ms budget a frame and kept until the chunk changes.
- **Leaves and grass (0.18.1)** (`art/nature/build_nature.py`, `NatureRenderer`): tree canopies, bushes, grass and
  reeds are free-form plant pieces rather than cells: three-leaf sprays over a few overlapping clumps (broadleaf,
  bush), drooping saw-edged boughs in tiers over dark cones (conifer), big drooping leaves in rings (jungle),
  arching feathered fronds (palm), small sprays on flat pads (acacia), curved blades in clumps (grass, reeds, with
  cattail heads). They're double-sided, round a dark core that fills the gaps between them. Each vertex carries a
  grey shade in the OBJ (Foundry's loader reads `v x y z r g b`); the shader multiplies it by the group's colour, and
  the merged batches multiply it in on the CPU, so one draw per group still gives dark insides and light tips, and
  autumn colours keep the shading. The middle version has fewer, simpler leaves; the far one is a few lumpy balls,
  cones or pads the size of the canopy. In seed 7's forest (software rendering) the scene went from 607k to 680k
  triangles at the same 878 draws. Bare trees show more limbs.
- **A floating origin (0.15.0)**, so an infinite world stays precise in floats however far you walk:
  - Everything is drawn relative to the corner of the chunk the eye is in (`SurvivalGame::placeOrigin`,
    `BrickRenderer::setOrigin` and `rel`), so the numbers the GPU sees stay within a few hundred metres.
  - Terrain chunks are meshed relative to their own corner, with texture coordinates from it too, and drawn moved
    there; merged nature meshes likewise. Nothing drawn keeps positions relative to the origin from frame to frame,
    so it moves freely. Parts and outlines (in ticks) are moved by the renderer; animals, stations, lamps, projectiles
    and what's in your hand go through `rel`; hit effects keep their pieces relative to an anchor where they fly.
  - Before this, positions were whole-world floats: 1 mm apart 10 km out (where starts now land) and 6 cm apart
    1,000 km out, enough to make the ground shimmer and crack.
- **Water (0.16.1)** (`render/WaterRenderer`, `world/WaterSurface`, `world/Waves`, the `polybrick_water` shader):
  - One surface for the sea, rivers and lakes: square rings of mesh round an anchor that moves in 19.2 m steps, a
    vertex every 1.2 m out to 57.6 m and half as many in each ring beyond: three to five draws, by render distance. Each vertex
    carries the water's depth, the swell's strength there and a river's current, sampled per chunk from the terrain
    (about 15 µs a chunk) and redone when the chunk is edited or a new day's ice comes; land and ice read as no water.
  - The swell: four wave trains from the world's prevailing wind, moving at deep-water speed, with a sea state that
    swings between calm and rough over a quarter of an hour. They move the surface up and down within 46 m of the camera
    and tilt it everywhere; full strength from 2.5 m down, none at the waterline, a fifth on rivers and lakes. The
    shader gets each train's phase at the render origin, worked out in double precision, so it lines up exactly with
    `Waves::height`, which physics uses (swimmers, and boats since 0.17).
  - Shading: four finer ripple trains that drift downstream on rivers (two phases blended so they never stretch); sky
    reflected more at grazing angles (Fresnel); a sharp glint of the sun; colour from shallow to deep, turquoise in the
    tropics and grey-green in the cold; see-through in the shallows; foam where water meets dry land and on crests in a
    rough sea, from a tiling noise texture that drifts downwind.
  - Swimmers float with their head out and ride the swell (Jump climbs out, Sneak dives), and rivers carry them
    downstream at 0.3-1.5 m/s, fastest mid-stream on big rivers (`Walker::waterSurface`, `drift`).
- **Loading the ground without stalling (0.16.2).** Nothing on the main thread makes a whole chunk of ground any more:
  - The terrain renderer's workers make the columns of every chunk within the nature distance (up to 240 m), not just
    the near ones they mesh at full detail: far chunks are meshed straight from the generator, which leaves no columns
    behind, so the workers also queue "columns only" jobs for them, after the meshes about there.
  - `Terrain::column` reads a chunk's columns if they've been made, and otherwise asks the generator for that one
    column (a few microseconds) instead of making all 1,024 (a few milliseconds).
  - Trees and rocks carry their own biome and yearly temperature (`Feature::biome`, `temperature`), so their look
    needs no ground, and only an edit can take the ground from under one, so `standingFeatures` checks the edits
    alone. The game fills in features within 1.5 ms a frame rather than a number of chunks.
  - Animals' regions look at their five sample spots once, not once per species.
  - Noise remembers each thread's last 4,096 gradient directions (`noise::gradientDir`), keyed on the lattice point's
    hash, so the numbers are bit for bit the same; it was most of the cost of a column. A column takes about 2.5 µs
    on Linux and 5 µs in the Windows build (from 4.7 and 12.8: the Windows maths library's sine and cosine are five
    times slower).
  - Walking at seed 7 (the Windows build), the frame's update went from 18 ms to 1 ms on average, and the worst
    single update to about 7 ms. `--bench` now splits the update into its steps and gives the worst one.
- **Sun shadows (0.18.0)** (`BrickRenderer::aimShadows`, `Thing`; Foundry's shadow map):
  - Foundry draws a 2048² depth map from the sun each frame. `BrickRenderer::begin` aims it at a sphere a little ahead
    of the camera and below the eye (in the editor's orbit view, round what you orbit), 25 m or 50 m across by the
    **Sun shadows** setting (Settings > Graphics: Off, Short, Long). It moves in whole texels of the map, so shadows
    hold still as you walk. They fade (Foundry's `SetShadowStrength`) as the light gets low or dim, and are off
    at night with no moon, or a thin one.
  - What casts: everything drawn inside a `BrickRenderer::Thing`, the scope each terrain chunk, merged nature chunk,
    nearby tree and rock, workstation, animal, boat, projectile and placed part is drawn in. A Thing near the
    shadowed area casts as it's drawn (Foundry's `SetShadowCasting`, which keeps each draw's own model matrix, so GPU
    meshes cast too). One out of view whose shadow can still reach the view (its shadow runs down the light about its
    height, longer as the sun sinks) is drawn into the shadow map only (`SetShadowOnly`): a tree behind you still
    shades the path ahead. Water, the sky, ghosts and what's in your hand don't cast.
  - What receives: the `polybrick_litvc` shader (now used for single meshes as well as merged batches, so bricks,
    animals and models all take shadows) and `polybrick_terrain`. They dim the sun's light and its glint, not the sky's
    or the fill light's, by four filtered taps of the map (a soft 3 × 3 texel edge), offset along the normal by a
    texel and a half against acne, and fade out at the edge of the shadowed area. The sea floor takes the shadows of
    boats through the water; the water's surface takes none.
  - Foundry side: custom shaders declare `sampler2DShadow shadowMap`, `mat4 shadowMatrix` and `vec4 shadowParams`
    and get them filled in, on Vulkan, Direct3D 12, Direct3D 11 and OpenGL.
  - Cost (seed 3's grassland, software rendering): 605 draws without shadows, 632 with Long; on a graphics card the
    shadow pass is a millisecond or two. Off is there for slow chips.
- **Aiming without a long walk (0.18.1).** Working out what the crosshair is on asked the scene's ray (`Scene::raycast`)
  for a ground hit with no limit, and the survival ground is the terrain: looking level or up, with nothing in reach,
  the ray walked 20,000 cells (making the columns as it went) every frame, about 100 ms in seed 7's forest under wine.
  The scene's ray now takes a limit, and aiming, build placement and the player's ground check pass their reach. The
  frame's update in that forest went from 106 ms to 1 ms.
- **Graphics quality presets** (Settings > Display): Low, Medium, High, Ultra set the terrain distance, where the
  detailed models start, and the **3D resolution**: the world can be drawn at 50–100 % of the window and stretched,
  with the interface still sharp. The game suggests a lower preset if it runs under 24 fps for most of half a minute.
- **Render distance** (Settings > Graphics, in chunks of 32 studs = 9.6 m; 4–50, default 21): how far the ground,
  trees, rocks and animals are loaded and drawn, and where the fog closes in. At the default that is about 1,500
  terrain chunks meshed (a few hundred drawn, after culling) and features for about 1,850 chunks. Generated ground
  columns further than the render distance (or 180 m, where animals still roam) plus 3 chunks are let go from memory
  every two seconds (`Terrain::trimCache`), so exploring a big world doesn't keep every chunk passed.
- **Measuring:** F3 shows CPU time, draw calls and triangles per stage, chunk counts and the render distance;
  `--bench N` prints them for scripted runs. In play, any five seconds running at under 40 fps and at less than half
  the speed of the best stretch so far go in the log (`slow: ...`) with the same breakdown, so a slowdown someone
  reports can be traced.
  Seed 3's forest edge at High went from 5,500 draws and 3.4 million triangles to about 830 draws and 0.5 million.

**Planned, for builds:**

- **Instancing:**
  - Part bodies and studs are drawn as GPU instances, batched per mesh and material class, for each spatial cell of an
    assembly (16 × 16 studs).
  - Batches update from construction events, never rebuilt per frame.
- **Studs:** separate instances with levels of detail: with the OAB logo up close, plain further out, none at distance.
  Covered studs are never drawn.
- **Culling:** frustum culling per cell (Phase 1). Occlusion culling and merged far-distance meshes come with the open
  world (Phase 4).
- **Materials:** physically based shading. Plastic roughness and gloss, transparent, metallic and rubber come from the
  material library. Transparent parts render in a sorted pass.
- **Feel:** placement animations, connection sounds and the ghost preview are editor presentation, driven by events.

## 16. Modding (planned; data packs from Phase 1)

- **Data packs from Phase 1.** Everything a mod would add (parts, meshes, materials, colours, connector rules, and later
  processes, machines, contracts, maps and modes) is loaded from data folders with namespaced ids. The game's own content
  is the `pb` pack.
- **Planned for Phase 7:**
  - A mod loader, plus checks that data packs are valid.
  - Script hooks for game modes and UI extensions.
  - A community blueprint platform.

## 17. Foundry work, by phase

| Phase | Engine work |
|---|---|
| 1 | GPU-resident, instanced lit mesh drawing with per-instance transform and colour. Today the built-in lit path transforms every vertex on the CPU, about 69 µs for a 2,000-triangle part, which can't draw thousands of bricks. Also: a translucent pass, mesh ray picking helpers, and a JSON parser (in PolyBrick). |
| 2 | Jolt integration (bodies, compound shapes, constraints, queries), a job system, debug drawing |
| 3 | Gamepad and wheel input, audio events |
| 4 | glTF with skins and animation, 64-bit world positions with camera-relative rendering, streaming, cascaded shadows, sky and water, occlusion culling, GPU particles and decals (dust, splashes, sparks, and the hit effects in section 11) |
| 7 | Networking transport and serialization |

## 18. Content pipeline and testing

- **Blender build scripts produce every model** (see `CLAUDE.md`). In Phase 1 the brick script also writes the part JSON,
  body meshes without studs, the stud meshes, and browser icons.
- **Tests:**
  - **Unit tests** for `pb_core`.
  - **Data validation:** every part's definition matches its mesh, connectors sit on stud positions, and ids are unique.
  - **Command fuzzing:** random edits, then undo everything to get back the starting state hash.
  - **Blueprint round trips and old fixtures.**
  - **Render image tests** through `--render`.
  - **Benchmarks** with fixed budgets.
- **Windows builds run under Wine on Linux CI,** so every test runs on the shipping platform.

## 19. Repository layout

```
polybrick/
  external/foundry/   Foundry engine (git submodule)
  src/core/           pb_core: lattice, parts, connect, assembly, commands, blueprint
  src/render/         pb_render
  src/editor/         pb_editor
  src/app/            polybrick.exe
  src/physics/ mech/ electric/ logic/ vehicle/     Phases 2–3
  src/world/ game/ life/ economy/ career/ survival/ net/ mod/    Phases 4–7
  data/               the pb data pack: parts, connectors, materials, colours
  art/                Blender sources and build scripts
  tests/              unit, data, fuzz, fixture and image tests
  bench/              benchmarks
  tools/              pbtool (validate data, inspect blueprints, run command scripts), Blender helpers
  docs/
```

Folders for later phases are created when their phase starts, not before.

## 20. Roadmap

The phases are GAME_SPEC's, with the survival spec folded in. Each phase ends in something playable, and a test that proves it.

| Phase | Scope | Done when |
|---|---|---|
| 1. Construction foundation | PHASE1_PLAN.md: part library, connections, assemblies, commands, undo, blueprints, instanced rendering, editor | A 2,000-part build with inverted and sideways parts survives save, reload and full undo; 20,000 parts draw at 60 fps |
| 2. Physical construction | Rigid groups as bodies, compound collision, joints, mass and centre of mass, structural breakage, sleeping; editor tools from section 6 | A tower topples and breaks at weak connections; a hinge swings; 20,000 resting parts stay cheap |
| 3. Functional engineering | Mechanical networks, motors, gears, steering, suspension, vehicle controls, electrical and logic, buoyancy and lift | A geared car with steering and suspension drives; a crane lifts; a boat floats; a controller runs a drawbridge |
| 4. World integration | Player character, entering vehicles, building outside the editor, terrain and generator (first biomes), streaming, world saves, day and night, weather, simulation levels, Free Roam | Drive 5 km of generated world without a seam; edits survive a restart |
| 5. Career and manufacturing | Items, inventory, processes, machines, logistics, energy, contracts, company, research | Win a contract with a factory-made product that passes its simulated tests |
| 6. Survival | Resources, material tiers, workstations, needs, wildlife, NPCs and factions, agriculture, all biomes | From spawn to a working bronze-age workshop and cart, with relaxed needs |
| 7. Multiplayer and community | Dedicated and private servers, co-op building, admin tools, blueprint sharing, mod loader | Two players build one machine together with no desync |

## 21. Performance risks, and what handles them

| Risk | Handled by |
|---|---|
| Draw calls and vertex cost for thousands of parts | Instanced drawing (Phase 1, engine), cells, frustum culling |
| Survival world draw calls and triangles (forests, long view distances) | Frustum culling, one draw per terrain chunk, merged nature per chunk with three levels of detail, quality presets and a lower 3D resolution (section 15) |
| Stud triangle count (a 1 × 1 brick with logo is 537 triangles, mostly studs) | Studs drawn separately with LOD; covered studs skipped |
| Placement and picking cost growing with build size | Per-frame hash maps for connectors and solid boxes; picking through cells |
| Undo memory for huge pastes | Compact command storage; history limited by memory |
| Physics rebuilds on every edit | Only affected rigid groups rebuild; shapes come from cached boxes |
| Structural analysis cost | Event-driven, off the main thread, per affected group |
| Blueprint size and load time | Table-compressed rows; binary format only if measurements demand it |
| World-scale numbers losing precision | 64-bit positions, camera-relative rendering, double-precision physics |
| Boat physics cost for big hulls | One cell grid per hull, rebuilt only when its parts change; buoyancy by column and drag only on faces open to the water; only boats within 320 m are stepped (section 13) |
| Hitches while new ground loads | Chunks made and meshed on worker threads; single-column reads from the generator; per-frame time budgets; cached noise gradients (section 15) |

Each risk gets a benchmark in the phase that introduces it, with a budget that fails the build if it's exceeded.

## 22. Keeping PolyBrick its own game

- **No LEGO material:** no LEGO names, logos, minifigure shapes, colours named after theirs, packaging styles or licensed themes.
- **Studs and figures:** the studs carry the OAB mark, and the figures are our own designs.
- **The part catalog** follows the functional standard (stud pitch, hole pitch) because that's what makes parts combine.
  Names, shapes, details and branding are original.
- **The world is different:** studded voxel ground whose materials become bricks, brick-built nature, and
  material-driven engineering.
- **IP review:** have the part catalog and figure designs reviewed by an IP lawyer before release.

## Decided

- **World size:** infinite, as in Minecraft, with a far border 50,000 km out: 100,000 km across (section 9). Each
  world starts somewhere random.
- **Continents and biome size:** continents a few hundred km across with seas between; biomes in regions about 1.5 km
  across (neighbours of one biome merge into bigger stretches), never in smaller patches (section 9).
- **Seaways and rivers:** every continent is reached by open sea from every other, so a boat can go anywhere; rivers
  run to the sea and the larger ones end in deltas (section 9).
- **Boats:** built from wood bricks in any shape, not crafted as an item. The only boat parts are ones that do
  something (oars, sails, a rudder) or decorate; workbenches, furnaces and campfires work aboard.
- **Blood effects default:** Stylized (section 11).
- **Demanding difficulty:** wild animals have half again as much health, and twice as many enemies roam (section 11).
- **Platform:** Windows x64 only; Linux through Proton. This supersedes GAME_SPEC section 12's "Windows and Linux".
- **Lattice:** 0.8 mm ticks (stud = 10, plate = 4), world scale 37.5 : 1.
- **Terrain:** full 3D voxels of one stud × one brick, drawn studded (a texture, not geometry). Bricks snap to the stud
  grid on voxel tops. Trees, boulders, structures and animals are bricks. Dug ground drops its material for making
  bricks (section 9).

## Open questions

1. **Multiplayer size:** small co-op (2–8 players) or larger public servers?
2. **Mountain height:** are the tallest ranges (about 110 m before the Mountains setting) tall enough?
3. **Plastic in survival:** crude oil, plant resin, or both?
4. **Scale:** confirm 1 stud = 0.30 m (a figure about 1.8 m tall).
5. **Target PC for the 60 fps budgets:** which graphics card and CPU?
6. **Blood and gore:** whether Full ships at all. This decides the age rating to plan for.
