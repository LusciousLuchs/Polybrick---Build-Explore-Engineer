// Tests for the construction model (src/core/assembly/Scene). Run from the repository root.
#include <algorithm>
#include <cstdio>
#include <string>

#include "TestMain.hpp"
#include "core/assembly/Scene.hpp"

using namespace pb;

static PartLibrary g_lib;

static PartIndex P(const char* id) {
  PartIndex i = g_lib.findPart(id);
  if (i == kNoPart) std::printf("missing part %s\n", id);
  return i;
}

// Adds a part with the next id; returns its id, or 0 if it was refused.
static PartId add(Scene& s, const char* part, IVec3 pos, Orientation rot = {}, bool requireConnection = true) {
  PartInstance p{s.nextId(), P(part), 0, pos, rot, 0, 0, 0};
  PlacementOptions opt;
  opt.requireConnection = requireConnection;
  std::string why;
  if (!s.addPart(p, opt, &why)) return 0;
  return p.id;
}

static std::size_t groundLinks(const Scene& s, PartId id) {
  std::size_t n = 0;
  for (const Connection& c : s.connectionsOf(id)) n += c.b == kGround;
  return n;
}

static void testStacking() {
  Scene s(g_lib);
  PartId a = add(s, "pb:brick_2x4", {0, 0, 0});
  CHECK(a != 0);
  CHECK(groundLinks(s, a) == 8);

  // Not on the stud grid: the ground's studs would go through it.
  PlacementResult off = s.evaluate({P("pb:brick_2x4"), 0, {103, 0, 0}, {}});
  CHECK(!off.valid);
  CHECK(off.blockers.size() == 1 && off.blockers[0] == kGround);

  // Exactly on top: 8 studs into 8 anti-studs.
  PartId b = add(s, "pb:brick_2x4", {0, 12, 0});
  CHECK(b != 0);
  CHECK(s.connectionsOf(b).size() == 8);
  // One stud along: one column of four overlaps.
  PartId c = add(s, "pb:brick_2x4", {10, 24, 0});
  CHECK(c != 0);
  CHECK(s.connectionsOf(c).size() == 4);

  // Same place twice is an intersection.
  PlacementResult dup = s.evaluate({P("pb:brick_2x4"), 0, {0, 12, 0}, {}});
  CHECK(!dup.valid && std::find(dup.blockers.begin(), dup.blockers.end(), b) != dup.blockers.end());

  // Half a plate up: the studs below would go through its solid body.
  PlacementOptions loose;
  loose.requireConnection = false;
  PlacementResult half = s.evaluate({P("pb:plate_2x2"), 0, {0, 26, 40}, {}}, loose);
  CHECK(half.valid);  // clear of everything, floating
  PlacementResult sunk = s.evaluate({P("pb:plate_1x1"), 0, {10, 37, 0}, {}}, loose);
  CHECK(!sunk.valid);  // 1 tick into c's studs, not plugged in

  // A floating part needs a connection unless the caller allows it.
  PlacementResult floating = s.evaluate({P("pb:plate_2x2"), 0, {0, 26, 40}, {}});
  CHECK(!floating.valid && floating.reason == "not connected to anything");

  // A tile has no studs, so nothing attaches on top of it.
  PartId t = add(s, "pb:tile_2x2", {0, 36, 0});
  CHECK(t != 0);
  CHECK(add(s, "pb:plate_1x1", {0, 40, 0}) == 0);

  CHECK(s.assemblyOf(b).size() == 4);  // a, b, c and the tile, joined stud to stud
  CHECK(s.connectionCount() == 8 + 8 + 4 + 2);
}

static void testUnderneathAndInverted() {
  Scene s(g_lib);
  // A pillar holding up an overhanging plate.
  CHECK(add(s, "pb:brick_1x2", {0, 0, 0}) != 0);
  PartId deck = add(s, "pb:plate_2x4", {0, 12, 0});
  CHECK(deck != 0);
  // An upright plate under the overhang, held only by its studs in the deck's anti-studs.
  PartId under = add(s, "pb:plate_1x2", {10, 8, 0});
  CHECK(under != 0);
  CHECK(s.connectionsOf(under).size() == 2);
  for (const Connection& c : s.connectionsOf(under)) CHECK(c.b == deck || c.a == deck);

  // Upside-down parts: two inverted plates plug into each other (studs pointing down into anti-studs facing up).
  Orientation flip = Orientation::about(Axis::X, 2);
  PartId top = add(s, "pb:plate_2x2", {100, 50, 120}, flip, false);
  CHECK(top != 0);
  TickBox tb = s.worldBounds(*s.find(top));
  CHECK((tb.min == IVec3{100, 46, 100} && tb.max == IVec3{120, 50, 120}));
  // An inverted plate's studs face down and its anti-studs face up, so another inverted plate can plug in
  // below it (taking its studs) or above it (giving it studs).
  PartId lower = add(s, "pb:plate_2x2", {100, 46, 120}, flip);
  CHECK(lower != 0);
  CHECK(s.connectionsOf(lower).size() == 4);
  PartId above = add(s, "pb:plate_2x2", {100, 54, 120}, flip);
  CHECK(above != 0);
  CHECK(s.connectionsOf(above).size() == 4);

  // Inverted parts can't stand on the ground: their studs would go into it.
  CHECK(add(s, "pb:plate_2x2", {200, 4, 20}, flip) == 0);
}

static void testSideways() {
  Scene s(g_lib);
  // A brick turned onto its side (quarter turn about Z): studs now point along -X.
  Orientation side = Orientation::about(Axis::Z, 1);
  PartId wall = add(s, "pb:brick_1x4", {100, 40, 0}, side, false);
  CHECK(wall != 0);
  TickBox wb = s.worldBounds(*s.find(wall));
  CHECK((wb.size() == IVec3{12, 10, 40}));
  std::vector<WorldConnector> wcs;
  s.worldConnectors(*s.find(wall), wcs);
  int sideStuds = 0;
  for (const WorldConnector& w : wcs) sideStuds += w.dir == Dir::NegX;
  CHECK(sideStuds == 4);

  // A plate turned the same way plugs onto those side studs: whole ticks, exact connections.
  PartId plate = add(s, "pb:plate_1x4", {88, 40, 0}, side);
  CHECK(plate != 0);
  CHECK(s.connectionsOf(plate).size() == 4);
  TickBox pb_ = s.worldBounds(*s.find(plate));
  CHECK(pb_.max.x == wb.min.x);  // flush against the brick's stud face
}

static void testAllOrientations() {
  Scene s(g_lib);
  const std::uint64_t empty = s.stateHash();
  PlacementOptions loose;
  loose.requireConnection = false;
  for (std::size_t i = 0; i < g_lib.partCount(); ++i)
    for (int o = 0; o < Orientation::kCount; ++o) {
      PartInstance p{s.nextId(), PartIndex(i), 0, {0, 1000, 0}, Orientation::fromIndex(o), 0, 0, 0};
      bool added = s.addPart(p, loose);
      CHECK(added);
      if (!added) continue;
      CHECK(s.removePart(p.id));
    }
  CHECK(s.partCount() == 0 && s.connectionCount() == 0);
  CHECK(s.stateHash() == empty);
  // Indexes are empty again: a part fits where every other one was.
  CHECK(s.evaluate({P("pb:brick_2x8"), 0, {0, 1000, 0}, {}}, loose).valid);
}

static void testRemoveAndEvents() {
  Scene s(g_lib);
  PartId a = add(s, "pb:brick_2x2", {0, 0, 0});
  PartId b = add(s, "pb:brick_2x2", {0, 12, 0});
  s.takeEvents();
  CHECK(s.removePart(a));
  CHECK(!s.removePart(a));
  CHECK(s.connectionsOf(b).empty());  // b now floats; connections to a are gone
  CHECK(s.connectionCount() == 0);
  auto ev = s.takeEvents();
  CHECK(ev.size() == 1 && ev[0].type == EventType::PartRemoved && ev[0].part == a);
  // a's spot is free again, and a new part there reconnects to b from below.
  PartId c = add(s, "pb:brick_2x2", {0, 0, 0});
  CHECK(c != 0);
  CHECK(s.connectionsOf(c).size() == 8);  // 4 to the ground, 4 up into b
  CHECK(s.setColor(c, 3));
  CHECK(s.find(c)->color == 3);
}

static void testRaycast() {
  Scene s(g_lib);
  PartId a = add(s, "pb:brick_2x4", {0, 0, 0});
  RayHit h;
  CHECK(s.raycast({5, 100, 5}, {0, -1, 0}, h));
  CHECK(h.part == a && h.face == Dir::PosY && std::abs(h.point.y - 12) < 1e-9);
  CHECK(s.raycast({50, 100, 5}, {0, -1, 0}, h));
  CHECK(h.part == kGround && std::abs(h.point.y) < 1e-9);
  CHECK(s.raycast({-50, 6, 5}, {1, 0, 0}, h));
  CHECK(h.part == a && h.face == Dir::NegX && std::abs(h.point.x) < 1e-9);
  PartId ignore[] = {a};
  CHECK(s.raycast({5, 100, 5}, {0, -1, 0}, h, ignore));
  CHECK(h.part == kGround);
  CHECK(!s.raycast({5, 100, 5}, {0, 1, 0}, h));
  // A limit: nothing beyond it, part or ground (the brick's top is 88 ticks below, the ground 100).
  CHECK(s.raycast({5, 100, 5}, {0, -1, 0}, h, {}, 90) && h.part == a);
  CHECK(!s.raycast({5, 100, 5}, {0, -1, 0}, h, {}, 80));
  CHECK(s.raycast({50, 100, 5}, {0, -1, 0}, h, {}, 101) && h.part == kGround);
  CHECK(!s.raycast({50, 100, 5}, {0, -1, 0}, h, {}, 99));
}

static void testStateHash() {
  Scene s1(g_lib), s2(g_lib);
  add(s1, "pb:brick_2x4", {0, 0, 0});
  add(s1, "pb:plate_2x2", {0, 12, 0});
  // Same parts with the same ids, added in the other order (the plate floats until the brick arrives).
  s2.addPart({2, P("pb:plate_2x2"), 0, {0, 12, 0}, {}, 0, 0, 0}, PlacementOptions{false});
  s2.addPart({1, P("pb:brick_2x4"), 0, {0, 0, 0}, {}, 0, 0, 0}, PlacementOptions{true});
  CHECK(s1.stateHash() == s2.stateHash());
  s2.setColor(2, 5);
  CHECK(s1.stateHash() != s2.stateHash());
}

int main() {
  std::string errors;
  if (!g_lib.loadPack("data", errors)) {
    std::printf("%s", errors.c_str());
    return 1;
  }
  testStacking();
  testUnderneathAndInverted();
  testSideways();
  testAllOrientations();
  testRemoveAndEvents();
  testRaycast();
  testStateHash();
  return testResult();
}
