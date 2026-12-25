# PolyBrick on s&box: porting rules

The C++ game (`src/`) is translated to C# here, the way PolyGun's was (Project-Gunsmith-3D's `sbox/`). **`Code/Core`**
is the game itself in plain C#: the part library and construction model, world generation, wildlife, the survival
rules, vessels, the editor's placing logic. It never uses `Sandbox` types, so it also builds outside s&box: `Tests/`
compiles it with the .NET 8 SDK and runs the C++ test suites translated to C#, plus comparisons with the C++ game's own
output (`cd sbox/Tests && dotnet run -c Release`). **`Code/Game`** is the s&box side: components, input, UI and the
meshes s&box draws, with `using Sandbox;` at the top of each file. s&box draws, lights, plays sound and networks.

What's ported: everything under `src/core`, `src/world`, `src/life`, `src/survival` and `src/editor`, and the player's
walking (`src/game/Walker`). The client (`src/game/SurvivalGame`, the main menu) is rebuilt on s&box components and
panels, reading the same core. Not ported: Foundry and the renderers in `src/render` (s&box draws: their mesh-building
and animation maths is ported where the s&box side needs it), `src/net` (s&box networks), the updater, paths,
installers and the settings window (s&box has its own).

The translation is close to line for line, so a change in one game can be carried to the other, and the C# can be
checked against the C++ (the same worlds, the same animals, the same saves).

## Names and layout

- One C# file per C++ file (or a few for a big one), under `Code/Core/<module>`, named after it: `src/life/Ecosystem.cpp`
  becomes `Code/Core/Life/Ecosystem.cs`, plus `Ecosystem.Think.cs` and so on when it's long. A header and its source
  go in the same C# file unless the header is big enough to stand alone (`Ecosystem.Types.cs`).
- Everything is in `namespace PolyBrick;` (file-scoped).
- **Names stay exactly as in C++**: types, fields (with their trailing `_`), functions, parameters, enum values,
  constants (`kFeedReach`). Don't rename to C# style. C# keywords get an `@` (`@out`, `@in`, `@ref`, `@base`, `@fixed`,
  `@params`, `@object`, `@event`, `@lock`, `@checked`, `@operator`, `@string`, `@default`, `@const`, `@is`, `@as`).
- `pb`'s own types are top-level types in `PolyBrick`. `pb`'s **free functions and constants** go in
  `public static partial class G` (imported everywhere by `global using static PolyBrick.G;`).
- A **C++ namespace** under `pb` becomes `public static partial class <namespace>` with the same lowercase name
  (`world`, `life`, `survival`, `json`, `noise`). Its types are nested inside it (`world.Terrain`, `life.Creature`,
  `survival.SurvivalWorld`) and so are its free functions (`world.chunkKey(...)`, `life.modeName(...)`). Code inside the
  namespace sees them unqualified, as in C++; code outside writes `life.Creature`, as `life::Creature`.
- **File-local C++** (`static` functions and variables, anonymous namespaces, function-level `static` locals) goes in a
  `file static class L { ... }` at the bottom of the same C# file and is called as `L.name(...)`. Function-level static
  locals (caches) become static fields of `L`.
- Keep the C++ comments: they are the documentation.

## Types

- A C++ struct of plain values (numbers, enums, strings, other such structs) becomes a **C# `struct`** with public
  fields. Give it `public X() { }` when it has field initializers, so `new X()` sets the defaults. `default(X)`,
  `new X[n]` and `resize(list, n)` do **not** run initializers: use `new X()`, `arrayOf(n, () => new X())` or
  `resize(list, n, () => new X())`. C++ aggregate initialization `{a, b, c}` becomes a constructor call
  (`new IVec3(a, b, c)`) or an object initializer (`new Yield { item = "pb:milk", count = 4 }`).
- Elements of a `List<struct>` can't be changed in place (`list[i].w = 1` won't compile): copy, change and put it back
  (`var c = list[i]; c.w = 1; list[i] = c;`), or keep it in an array (`ref var c = ref arr[i];`).
- A C++ struct **with containers** (vectors, maps, arrays), or one the C++ holds in a vector and changes in place
  through references and pointers (`Creature`, `Vessel`, plots), becomes a **class**. When the C++ copies one anywhere,
  make it a `public record class X : ICloneable<X>` with an explicit `X ICloneable<X>.Clone()`: `var c = this with { };`
  then a deep copy of each container and each class member (`c.drops = copyList(drops);`). `x.Clone()` reads as it
  does on any class (`G.Clone` is an extension; null stays null). Every new container field goes into `Clone()`.
- **Copies.** C++ copies these by value; C# shares them. Wherever the C++ copies a class-type value (a local declared
  without `&` from an existing value, a by-value parameter that is changed, a member assigned from another object, a
  vector of them copied), call `.Clone()` (or `cloneList(list)` for `std::vector<Class>`, `copyList(list)` for
  `std::vector<struct or primitive>`). `const X&`, `X&` and `X*` are plain references: no clone.
- A member object the C++ assigns whole (`player_ = Player{}`) while others hold a reference to it keeps its identity
  in C#: give the class an `assign(X o)` that copies `o`'s values in (deep), and call `player_.assign(new Player())`.
- Records compare by value with `==`. To ask "the same object", as C++ does with pointers, use `ReferenceEquals(a, b)`.
- `std::vector<T>` -> `List<T>`. `std::array<T, N>` and `T x[N]` -> `T[]`. `std::map<K, V>` -> `SortedDictionary<K, V>`
  (strings with `newMap<V>()`: ordinal order, as C++). `std::set<std::string>` -> `newSet()`. `std::unordered_map` ->
  `Dictionary`, `std::unordered_set` -> `HashSet`, **but** their iteration order differs from libstdc++'s: where the
  C++ iterates one and the order shows (what's saved, which one is picked first, the order of random draws), sort or use
  a `SortedDictionary` and note it. Where the C++ order itself has to be kept (the ecosystem's active regions: which
  animal is swap-removed first, which region's prowlers spawn first), use `StdHashMap<K, V>` (Code/Core/StdHashMap.cs):
  libstdc++'s `unordered_map` step for step (identity hash for integers, prime bucket counts, insert at the bucket's
  front, rehash relinking, `clear()` keeping the buckets), so it walks in the same order as the C++. `std::deque` -> `List` (front removal with `RemoveAt(0)`) unless it's hot.
  `std::pair` -> a value tuple `(A a, B b)`. `std::span<T>` -> `T[]`/`List<T>` with an offset and count, or `Span<T>`.
  `std::optional<T>` -> `T?` (structs) or null (classes). `std::function` -> `Func<>`/`Action<>`.
- Enums: `enum class X : std::uint8_t` -> `public enum X : byte`. Arithmetic on them needs casts as in C++.
- Pointers: a `T*` that may be null -> a class reference that may be null, or an index. `T&` out-parameters -> `ref`
  (or `out` when only written). `std::unique_ptr`/`std::shared_ptr` -> a plain reference.
- Integers: `std::int64_t` -> `long`, `std::uint64_t` -> `ulong`, `std::uint32_t` -> `uint`, `std::int32_t` -> `int`,
  `std::uint16_t` -> `ushort`, `std::uint8_t` -> `byte`, `std::int8_t` -> `sbyte`, `std::size_t` -> `int` for counts and
  indexes (`ulong` where it is hashed). Integer overflow wraps as in C++ (C# is unchecked by default). C++ promotes
  small integer types to `int` in arithmetic, as C# does; assigning back needs a cast in C#.
- `float` stays `float` and `double` stays `double`: the game's numbers depend on which. A C++ `float x = 0.5;` is
  `float x = 0.5f;`. Mixed `float * double` is `double` in both languages.
- `std::string` -> `string` (immutable: `s += x` is fine). `s.empty()` -> `empty(s)`, `s.size()` -> `s.Length`,
  `std::string::npos` -> `-1` with `find(s, x)`, `substr(s, pos, len)`. `std::string_view` -> `string`.

## Behaviour that has to match

- **Maths through `G`**, never `Math.*`/`MathF.*` directly: `sqrt`, `sin`, `cos`, `tan`, `asin`, `acos`, `atan2`, `exp`,
  `log`, `pow`, `floor`, `ceil`, `fabs`, `abs`, `fmod`, `hypot`, `cbrt`, `erfc`, `lround`, `llround`, `round`. Each has
  a `float` and a `double` overload, so a call picks the same precision the C++ overload did (`std::sin(float)` is
  `sinf`); integer arguments go to the `double` one, as in C++. `clamp`, `max`, `min` behave as C++'s (`std::max` picks
  by `<`, `std::round` rounds halves away from zero, `std::clamp` doesn't throw). `hypot` and `erfc` are glibc's, bit
  for bit (glibc evaluates erfc's polynomials in pairs, not by Horner's rule: fdlibm's text gives 1-ulp differences).
  .NET on Linux calls glibc for the rest, so they match the C++ there.
- **Number bits**: `G.floatBits` (or `BitConverter`, which s&box allows) for `std::memcpy` of a float or double.
- **Sorting**: `std::sort` -> `G.sort(list, less)` and `std::stable_sort` -> `G.stableSort(list, less)`, with the C++
  comparator as a `Func<T, T, bool>` "less". `G.sort` is libstdc++'s introsort, step for step, so elements that compare
  equal end up in the same order as in the C++ game (List.Sort's order differs).
- `printf`/`snprintf` -> `sprintf("%.1f m", v)`: keep the C format strings as they are. It always writes a dot for
  decimals. `std::to_string` -> `toStr`. Don't use `$"..."` or `ToString()` for numbers the player reads or files store.
- JSON: `json.Value`, `json.Document`, `json.Writer` and `json.toText` (`Json.cs`) behave as the C++ ones over yyjson:
  the same number types (a whole number reads with `asInt`, a real doesn't), member order, error text, and the writer's
  bytes (`std::to_chars` shortest numbers: `1e+20`, `1.5e-07`).
- Files: never `System.IO` (s&box forbids it). Use `G.files` (`read`, `write`, `exists`, `list`...), which the host
  sets: s&box's mounted and data file systems in the game, the disk in `Tests/`. `std::filesystem` path work -> string
  work with '/'.
- No threads, locks, `unsafe`, pointers, reflection or `MemberwiseClone` in `Code/Core` (s&box's rules). Work the C++ did
  on a thread runs in line here; the s&box side may move it off the main thread.
- Copy an array with `copyArr(a)`, never `a.Clone()`: s&box refuses `Array.Clone`.
- Exceptions: `try { } catch (...) { }` -> `catch (Exception)`.

## Checking

`sbox/Tests` builds `Code/Core` with the .NET 8 SDK and runs the C++ test suites translated to C# (`tests/*.cpp` ->
`Tests/<Suite>.cs`, the same checks in the same order, `CHECK(cond)` printing the failing expression and line). Every
translated file must build with no errors. `dotnet run -c Release [suite]` runs one suite (`core`, `parts`, `scene`,
`command`, `placer`, `world`, `life`, `survival`, `vessel`, `client`) or all.

`dotnet run -c Release ref <mode>` prints what `tools/pbref <mode>` (the same script in C++, `tools/pbref.cpp`, linked
against the native build's libraries) prints: `core` is random edit runs with their state hashes and blueprints, and
every part in every orientation checked against a brick; later modes add worlds (heights, biomes, rivers, features at
sample points for several seeds), wildlife runs, survival play-throughs, vessel runs, the walking body, and the nature
models (every model file's arrays, each feature's looks through the year, merged chunks). `tools/build_pbref.sh` builds
pbref and writes its output to `Tests/ref/<mode>.txt`; `tools/compare_ref.sh` runs the C# modes and diffs them with
those files: they must match byte for byte. CI does both on every push, from the C++ of that same commit.

A reference script calls random numbers one at a time into named variables: C++ leaves the order of function
arguments unspecified, so `f(pick(3), pick(4))` can differ between the two compilers' builds.

## Checking against s&box's code rules

s&box refuses game code that uses parts of .NET outside its allow list. `tools/sboxcheck` reads that list from the
engine's own rule files (`engine/Sandbox.Compiling/Compiler/Access/Rules` in Facepunch's sbox-public) and checks every
framework type, method and field the compiled code uses:

    cd tools/sboxcheck/core && dotnet build -c Release && cd ..
    dotnet run -c Release -- <sbox-public>/engine/Sandbox.Compiling/Compiler/Access/Rules core/bin/Release/net8.0/PolyBrickCore.dll

It should print "Nothing s&box would refuse." CI runs it on every push, with the rules fetched from sbox-public.
(`Array.Clone` and `MemberwiseClone` are the usual offenders: copy with `copyArr` and `Clone()`. A `delegate`
declaration is fine: s&box checks base classes in the source, where a delegate has none, so the checker doesn't hold its
compiled `MulticastDelegate` base against it.)

## The s&box side (Code/Game)

The survival client's logic is in the core too: `Code/Core/Game/SurvivalClient*.cs` is `src/game/SurvivalGame` less its
drawing, translated like the rest (its members keep their C++ names and are public, so the s&box side reads them).
What it needs from the machine is in `Code/Core/Game/Controls.cs`: the action list (`Act`, app/Controls.hpp's),
`IControls` (the player's bindings), `IClientHost` (the mouse, the window, and the terrain and water streaming the
update drives) and `ClientSettings` (the settings it reads, with the C++ defaults). `Tests/ClientTests.cs` runs it
with a scripted keyboard and host.

`Code/Game` is s&box's half, with `using Sandbox;`:

- `Survivor.cs`: the scene's component. Loads data/, opens or makes the world (`worlds/<name>` in the game's data
  folder, the same files the C++ game saves), runs the client each frame, and places the camera, sun and ambient light.
- `Space.cs`: core metres (y up; yaw 0 along +z, +x on the left) to s&box inches (x forward, y left, z up): (x, y, z)
  -> (z, x, y), a turn and not a mirror. Positions are relative to an origin that follows the player in 256 m steps, so
  far worlds stay precise in floats; whatever was placed is placed again when it moves (`Space.Moved`).
- `TerrainView.cs`: the ground, chunk by chunk (TerrainRenderer's plan: missing, edited, the day's snow, then detail;
  three levels of detail by distance), meshed by the core's `world.meshChunk` within a few milliseconds a frame.
- `NatureView.cs`: trees, bushes, rocks, ores and workstations (NatureRenderer's plan). In chunks near the camera each
  feature is its own object with studs; further off a chunk's features are one merged model, stud-less in the middle
  distance and as blocks far off. The models and the merging are the core's: `Code/Core/Game/NatureMesh.cs`, a port of
  `src/render/NatureMesh.cpp` (the nature renderer's GPU-free part), checked byte for byte by the `nature` reference
  mode. A chunk is rebuilt only when its features, their looks today or its detail change.
- `Meshes.cs`: core mesh arrays as s&box models; colour in the vertices (`Assets/shaders/polybrick_vertex.shader`, the
  engine's vertex_color.shader with a roughness of its own).
- `SboxControls.cs` / `ProjectSettings/Input.config`: the actions on s&box's input actions (which players can rebind
  in s&box). s&box tracks at most 64, so actions that share a key in the C++ defaults share an input action. The C++
  rules for the Building overlay and Shift forms (R / Shift+R) are kept. Pause is Esc, taken from s&box's menu.
- `SboxHost.cs`: `IClientHost` on s&box. `Daylight.cs`: SurvivalGame::lighting. `Hud.cs`: the HUD and the pause,
  death, help and loading screens on s&box panels. `GameFiles.cs`: `IFiles` (data/ and art/ from the project's mounted
  Assets; everything written goes to the game's data folder).

`Assets/data` is a copy of `data/`, and `Assets/art/nature/models*` of the nature models: `tools/sync_assets.sh` makes
them, `--check` (CI) says whether one differs. Git keeps the two copies as one. s&box publishes these loose files only
because the project's `Resources` setting lists `data/*` and `art/*`; it also never publishes a loose file whose path
contains `/obj/`, so the brick models (`art/bricks/export/obj`) will need another folder name in the copy.

s&box itself doesn't run here, so `tools/sboxshim/Shim.cs` stands in for the parts of its interface Code/Game uses,
each member copied from the engine source (names, namespaces, parameters, defaults). Add a member only after finding
it there. `dotnet build tools/sboxshim/GameCheck.csproj` type-checks Code/Core and Code/Game together against it, and
`tools/sboxcheck` checks the result against the code rules; CI does both.

Not on the s&box side yet (the core has all of it): the sea's surface, animals, parts, vessels (and the workstations
aboard them), held items, placement ghosts, the inventory and workstation windows, building, and the settings. They
come next, a piece at a time.
