// Reference outputs of the C++ game, for checking the C# port against (sbox/Tests/ref). Each mode prints what the
// same-named mode of `dotnet run -- ref <mode>` in sbox/Tests prints; tools/compare_ref.sh runs both and compares.
// Build it with tools/build_pbref.sh (it links the libraries of the native CMake build in build/). Run from the
// repository root, since it reads data/.
//   ./pbref core            scenes, hashes and blueprints from fixed scripts
#include <cinttypes>
#include <cstdio>
#include <random>
#include <string>
#include <vector>

#include "core/blueprint/Blueprint.hpp"
#include "core/command/Commands.hpp"

using namespace pb;

static PartLibrary g_lib;

// Random edits (the same script as command_tests' fuzz, with every pick in a fixed order): prints the hash after
// each step and after undoing and redoing everything, and a blueprint of the end state.
static void coreFuzz(unsigned seed) {
  Scene s(g_lib);
  History h;
  std::mt19937 rng(seed);
  auto pick = [&](int n) { return int(rng() % unsigned(n)); };
  for (int step = 0; step < 300; ++step) {
    const auto& parts = s.parts();
    int kind = parts.empty() ? 0 : pick(10);
    std::vector<Command> cmds;
    if (kind < 5) {
      std::string id = g_lib.part(PartIndex(pick(int(g_lib.partCount())))).id;
      std::int64_t x = 10 * (pick(12) - 6);
      std::int64_t z = 10 * (pick(12) - 6);
      Orientation rot = Orientation::yaw(pick(4));
      ColorIndex color = ColorIndex(pick(int(g_lib.colorCount())));
      PartInstance p{s.allocateId(), g_lib.findPart(id), 0, {x, 0, z}, rot, color, 0, 0};
      if (!parts.empty() && pick(2)) {
        TickBox b = s.worldBounds(parts[std::size_t(pick(int(parts.size())))]);
        p.pos.x = b.min.x + 10 * pick(3);
        p.pos.z = b.min.z + 10 * pick(3);
        p.pos.y = b.max.y;
      }
      TickBox local = place(g_lib.part(p.def).bounds, p.rot, {0, 0, 0});
      p.pos = p.pos - IVec3{local.min.x, 0, local.min.z};
      cmds.push_back(PlaceParts{{p}});
    } else if (kind < 7) {
      cmds.push_back(RemoveParts{{parts[std::size_t(pick(int(parts.size())))].id}});
    } else if (kind < 9) {
      PartId id = parts[std::size_t(pick(int(parts.size())))].id;
      cmds.push_back(PaintParts{{id}, {ColorIndex(pick(int(g_lib.colorCount())))}});
    } else {
      PartInstance m = parts[std::size_t(pick(int(parts.size())))];
      m.pos.x += 10 * (pick(3) - 1);
      m.pos.z += 10 * (pick(3) - 1);
      cmds.push_back(MoveParts{{m}});
    }
    std::string err;
    bool ok = h.run(s, std::move(cmds), &err);
    std::printf("%u %d %d %zu %zu %016" PRIx64 " %s\n", seed, step, int(ok), s.partCount(), s.connectionCount(), s.stateHash(),
                err.c_str());
  }
  BlueprintMeta meta;
  meta.name = "fuzz " + std::to_string(seed);
  std::printf("%s", writeBlueprint(blueprintFromScene(s, {}, meta), g_lib).c_str());
  int undone = 0;
  while (h.undo(s)) ++undone;
  std::printf("undone %d %zu %016" PRIx64 "\n", undone, s.partCount(), s.stateHash());
  int redone = 0;
  while (h.redo(s)) ++redone;
  std::printf("redone %d %zu %016" PRIx64 "\n", redone, s.partCount(), s.stateHash());
}

static int core() {
  for (unsigned seed = 1; seed <= 12; ++seed) coreFuzz(seed);
  // Every part in every orientation: bounds, connectors and keep-out placement checks against a brick.
  Scene s(g_lib);
  PlacementOptions loose;
  loose.requireConnection = false;
  s.addPart({1, g_lib.findPart("pb:brick_2x4"), 0, {0, 0, 0}, {}, 0, 0, 0}, loose);
  for (std::size_t i = 0; i < g_lib.partCount(); ++i)
    for (int o = 0; o < Orientation::kCount; ++o) {
      Placement p{PartIndex(i), 0, {0, 12, 0}, Orientation::fromIndex(o)};
      PlacementResult r = s.evaluate(p, loose);
      TickBox b = place(g_lib.part(PartIndex(i)).bounds, p.rot, p.pos);
      std::printf("%s %d %d %zu %zu %s | %lld %lld %lld %lld %lld %lld\n", g_lib.part(PartIndex(i)).id.c_str(), o, int(r.valid),
                  r.connections.size(), r.blockers.size(), r.reason.c_str(), (long long)b.min.x, (long long)b.min.y,
                  (long long)b.min.z, (long long)b.max.x, (long long)b.max.y, (long long)b.max.z);
    }
  return 0;
}

int main(int argc, char** argv) {
  std::string errors;
  if (!g_lib.loadPack("data", errors)) {
    std::printf("%s", errors.c_str());
    return 1;
  }
  std::string mode = argc > 1 ? argv[1] : "";
  if (mode == "core") return core();
  std::fprintf(stderr, "usage: pbref core\n");
  return 2;
}
