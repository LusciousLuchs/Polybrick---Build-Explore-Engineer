// Tests for commands, undo/redo and blueprints. Run from the repository root.
#include <cstdio>
#include <random>
#include <string>

#include "TestMain.hpp"
#include "core/blueprint/Blueprint.hpp"
#include "core/command/Commands.hpp"

using namespace pb;

static PartLibrary g_lib;
static PartIndex P(const char* id) { return g_lib.findPart(id); }

static PartInstance make(Scene& s, const char* part, IVec3 pos, Orientation rot = {}, ColorIndex color = 0) {
  return {s.allocateId(), P(part), 0, pos, rot, color, 0, 0};
}

static void testBasics() {
  Scene s(g_lib);
  History h;
  const std::uint64_t empty = s.stateHash();
  CHECK(h.run(s, PlaceParts{{make(s, "pb:brick_2x4", {0, 0, 0})}}));
  const std::uint64_t one = s.stateHash();
  PartInstance top = make(s, "pb:brick_2x2", {0, 12, 0});
  CHECK(h.run(s, PlaceParts{{top}}));
  CHECK(s.partCount() == 2);

  // A part in mid-air is refused and leaves nothing behind: no part, no undo step, no events.
  s.takeEvents();
  std::string err;
  CHECK(!h.run(s, PlaceParts{{make(s, "pb:plate_1x1", {200, 50, 200})}}, &err));
  CHECK(err == "not connected to anything");
  CHECK(s.partCount() == 2 && h.undoCount() == 2 && s.takeEvents().empty());

  CHECK(h.run(s, PaintParts{{top.id}, {4}}));
  CHECK(s.find(top.id)->color == 4);
  CHECK(h.undo(s));
  CHECK(s.find(top.id)->color == 0);
  CHECK(h.redo(s));
  CHECK(s.find(top.id)->color == 4);

  // Move the top brick one stud along: still on the brick below, so it's allowed.
  PartInstance moved = *s.find(top.id);
  moved.pos.x += 10;
  CHECK(h.run(s, MoveParts{{moved}}));
  CHECK(s.find(top.id)->pos.x == 10);
  // Moving it off into the air is refused and it stays put.
  PartInstance away = moved;
  away.pos = {500, 60, 500};
  CHECK(!h.run(s, MoveParts{{away}}));
  CHECK(s.find(top.id)->pos.x == 10);
  CHECK(s.connectionsOf(top.id).size() == 2);

  CHECK(h.run(s, RemoveParts{{top.id}}));
  CHECK(s.partCount() == 1 && s.stateHash() == one);
  while (h.undo(s)) {}
  CHECK(s.partCount() == 0 && s.stateHash() == empty);
  while (h.redo(s)) {}
  CHECK(s.partCount() == 1 && s.stateHash() == one);
}

// Random edits through the history, then undo everything and redo everything.
static void fuzz(unsigned seed) {
  Scene s(g_lib);
  History h;
  std::mt19937 rng(seed);
  auto pick = [&](int n) { return int(rng() % unsigned(n)); };
  const std::uint64_t start = s.stateHash();
  std::vector<std::uint64_t> hashes{start};
  for (int step = 0; step < 300; ++step) {
    const auto& parts = s.parts();
    int kind = parts.empty() ? 0 : pick(10);
    std::vector<Command> cmds;
    if (kind < 5) {  // place on the ground or on top of something
      PartInstance p = make(s, g_lib.part(PartIndex(pick(int(g_lib.partCount())))).id.c_str(),
                            {10 * (pick(12) - 6), 0, 10 * (pick(12) - 6)}, Orientation::yaw(pick(4)),
                            ColorIndex(pick(int(g_lib.colorCount()))));
      if (!parts.empty() && pick(2)) {
        TickBox b = s.worldBounds(parts[std::size_t(pick(int(parts.size())))]);
        p.pos.x = b.min.x + 10 * pick(3);
        p.pos.z = b.min.z + 10 * pick(3);
        p.pos.y = b.max.y;
      }
      // Yaw turns about the origin: keep the footprint where it was by moving the origin.
      TickBox local = place(g_lib.part(p.def).bounds, p.rot, {0, 0, 0});
      p.pos = p.pos - IVec3{local.min.x, 0, local.min.z};
      cmds.push_back(PlaceParts{{p}});
    } else if (kind < 7) {
      cmds.push_back(RemoveParts{{parts[std::size_t(pick(int(parts.size())))].id}});
    } else if (kind < 9) {
      cmds.push_back(PaintParts{{parts[std::size_t(pick(int(parts.size())))].id}, {ColorIndex(pick(int(g_lib.colorCount())))}});
    } else {
      PartInstance m = parts[std::size_t(pick(int(parts.size())))];
      m.pos.x += 10 * (pick(3) - 1);
      m.pos.z += 10 * (pick(3) - 1);
      cmds.push_back(MoveParts{{m}});
    }
    std::uint64_t before = s.stateHash();
    std::size_t undoBefore = h.undoCount();
    if (h.run(s, std::move(cmds))) {
      hashes.push_back(s.stateHash());
    } else {
      CHECK(s.stateHash() == before);  // a refused command changes nothing
      CHECK(h.undoCount() == undoBefore);
    }
  }
  const std::uint64_t end = s.stateHash();
  // Undo walks back through every recorded state exactly.
  for (std::size_t i = hashes.size() - 1; i-- > 0;) {
    CHECK(h.undo(s));
    CHECK(s.stateHash() == hashes[i]);
  }
  CHECK(!h.undo(s));
  CHECK(s.partCount() == 0 && s.stateHash() == start);
  while (h.redo(s)) {}
  CHECK(s.stateHash() == end);
}

static void testBlueprints() {
  Scene s(g_lib);
  History h;
  h.run(s, PlaceParts{{make(s, "pb:plate_4x4", {0, 0, 0}, {}, 2)}});
  h.run(s, PlaceParts{{make(s, "pb:brick_1x2", {0, 4, 0}, Orientation::yaw(0), 5)}});
  h.run(s, PlaceParts{{make(s, "pb:slope_2x2", {20, 4, 20}, {}, 7)}});
  PartInstance side = make(s, "pb:brick_1x4", {100, 40, 0}, Orientation::about(Axis::Z, 1));
  h.run(s, PlaceParts{{side}, false});

  BlueprintMeta meta;
  meta.name = "Test \"hut\"\n";
  meta.tags = {"test", "hut"};
  Blueprint bp = blueprintFromScene(s, {}, meta);
  CHECK(bp.parts.size() == 4);
  std::string text = writeBlueprint(bp, g_lib);

  Blueprint back;
  std::string errors;
  CHECK(readBlueprint(text, g_lib, back, errors));
  CHECK(back.meta.name == meta.name && back.meta.tags == meta.tags);
  CHECK(back.parts == bp.parts);
  CHECK(writeBlueprint(back, g_lib) == text);  // byte-identical round trip

  // Loading into an empty scene rebuilds the same construction.
  Scene s2(g_lib);
  CHECK(execute(s2, PlaceParts{back.parts, false}).ok);
  CHECK(s2.stateHash() == s.stateHash());

  // A part this build doesn't have (an uninstalled mod) and an unknown section survive a load and save.
  std::string modded = text;
  modded.replace(modded.find("\"pb:slope_2x2\""), 14, "\"zz:gizmo\"");
  modded.replace(modded.find("\"sections\":{}"), 13, "\"sections\":{\"mechanical\":{\"gears\":[1,2]}}");
  Blueprint m;
  errors.clear();
  CHECK(readBlueprint(modded, g_lib, m, errors));
  CHECK(m.parts.size() == 3 && m.missing.size() == 1 && m.missing[0].partId == "zz:gizmo");
  CHECK(m.sectionsJson == "{\"mechanical\":{\"gears\":[1,2]}}");
  std::string again = writeBlueprint(m, g_lib);
  CHECK(again.find("zz:gizmo") != std::string::npos && again.find("\"gears\":[1,2]") != std::string::npos);
  Blueprint m2;
  CHECK(readBlueprint(again, g_lib, m2, errors));
  CHECK(writeBlueprint(m2, g_lib) == again);

  // Bad files fail clearly.
  Blueprint bad;
  errors.clear();
  CHECK(!readBlueprint("{\"format\":\"polybrick.blueprint\",\"version\":9}", g_lib, bad, errors));
  CHECK(errors.find("newer version") != std::string::npos);
  errors.clear();
  CHECK(!readBlueprint("{\"format\":\"something\"}", g_lib, bad, errors));
  errors.clear();
  CHECK(!readBlueprint("{ nope", g_lib, bad, errors));

  // File save and load.
  const std::string path = "build_blueprint_test.pbb";
  errors.clear();
  CHECK(saveBlueprintFile(path, bp, g_lib, errors));
  Blueprint f;
  CHECK(loadBlueprintFile(path, g_lib, f, errors));
  CHECK(f.parts == bp.parts);
  std::remove(path.c_str());
}

int main() {
  std::string errors;
  if (!g_lib.loadPack("data", errors)) {
    std::printf("%s", errors.c_str());
    return 1;
  }
  testBasics();
  for (unsigned seed = 1; seed <= 40; ++seed) fuzz(seed);
  testBlueprints();
  return testResult();
}
