// Tests for wildlife (src/life): species data, spawning by region and biome, kills and regrowth, and behaviours,
// on a flat field instead of a generated world. Run from the repository root.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "TestMain.hpp"
#include "core/util/Json.hpp"
#include "life/Ecosystem.hpp"

using namespace pb;
using namespace pb::life;

namespace {

SpeciesLibrary g_lib;

SpeciesIndex sp(const char* id) {
  const SpeciesIndex s = g_lib.find(id);
  if (s == kNoSpecies) std::printf("missing species %s\n", id);
  return s;
}

// Flat ground at y = 0 in one biome; water east of `waterX`; boxes that block.
struct Field : Habitat {
  world::Biome b = world::Biome::Grasslands;
  double waterX = 1e9;
  std::vector<std::pair<DVec3, DVec3>> walls;
  std::vector<DVec3> trees, bushes;
  double groundY(double, double) const override { return 0; }
  bool water(double x, double) const override { return x > waterX; }
  world::Biome biome(double, double) const override { return b; }
  bool blocked(DVec3 lo, DVec3 hi) const override {
    for (auto& [a, c] : walls)
      if (lo.x < c.x && a.x < hi.x && lo.y < c.y && a.y < hi.y && lo.z < c.z && a.z < hi.z) return true;
    return false;
  }
  bool findFood(Food f, DVec3 near, double radius, DVec3& at) const override {
    const auto& list = f == Food::TallTree ? trees : bushes;
    double best = radius;
    bool found = false;
    for (const DVec3& p : list) {
      const double d = std::hypot(p.x - near.x, p.z - near.z);
      if (d < best) {
        best = d;
        at = p;
        found = true;
      }
    }
    return found;
  }
};

Clock noon() {
  Clock c;
  c.time = 1000;
  c.daySeconds = 1440;
  c.timeOfDay = 0.5f;
  return c;
}
Clock night() {
  Clock c = noon();
  c.timeOfDay = 0.05f;
  return c;
}

Observer at(double x, double z, bool sprinting = false) {
  Observer o;
  o.pos = {x, 0, z};
  o.present = true;
  o.sprinting = sprinting;
  return o;
}

// Runs the ecosystem; collects hits and notices.
struct Run {
  std::vector<HitEvent> hits;
  std::vector<Notice> notices;
  void go(Ecosystem& e, const Habitat& h, Observer o, Clock c, float seconds, float dt = 0.05f) {
    for (float t = 0; t < seconds; t += dt) {
      c.time += dt;
      e.update(dt, h, o, c);
      for (auto& x : e.takeHits()) hits.push_back(x);
      for (auto& x : e.takeNotices()) notices.push_back(x);
    }
  }
  int playerHits() const {
    int n = 0;
    for (auto& h : hits) n += h.victim == kPlayer;
    return n;
  }
};

int countOf(const Ecosystem& e, SpeciesIndex s) {
  int n = 0;
  for (const Creature& c : e.creatures()) n += c.species == s && c.alive();
  return n;
}

double dist(const Creature& c, Observer o) { return std::hypot(c.pos.x - o.pos.x, c.pos.z - o.pos.z); }

void testLibrary() {
  CHECK(g_lib.size() == 12);
  const SpeciesDef& rabbit = g_lib.def(sp("pb:rabbit"));
  CHECK(rabbit.has(kFreeze) && rabbit.has(kZigzag) && !rabbit.has(kHerd));
  CHECK(rabbit.temperament == Temperament::Skittish);
  CHECK(rabbit.density[int(world::Biome::Grasslands)] > 100);
  const SpeciesDef& wolf = g_lib.def(sp("pb:wolf"));
  CHECK(wolf.has(kPack));
  CHECK(std::find(wolf.prey.begin(), wolf.prey.end(), sp("pb:deer")) != wolf.prey.end());
  CHECK(g_lib.def(sp("pb:deer")).fears.size() == 2);
  CHECK(g_lib.def(sp("pb:giant_scorpion")).has(kBurrow));
  CHECK(!g_lib.def(sp("pb:giant_scorpion")).bleeds);
  CHECK(g_lib.def(sp("pb:bear")).warning.find("rears") != std::string::npos);
  // Every animal leaves something behind and has a model.
  for (const SpeciesDef& d : g_lib.defs()) {
    CHECK(!d.drops.empty());
    CHECK(!d.model.empty());
    CHECK(d.run >= d.walk);
  }
  // Bad data is reported.
  SpeciesLibrary bad;
  SpeciesDef d;
  d.id = "x";
  d.preyIds = {"nope"};
  bad.add(d);
  std::string err;
  CHECK(!bad.link(err) && err.find("nope") != std::string::npos);
}

void testSpawning() {
  Field grass;
  Ecosystem a(g_lib), b(g_lib);
  a.setSeed(42);
  b.setSeed(42);
  Run r1, r2;
  r1.go(a, grass, at(0, 0), noon(), 1.0f);
  r2.go(b, grass, at(0, 0), noon(), 1.0f);
  // The same world spawns the same animals.
  for (SpeciesIndex s = 0; s < g_lib.size(); ++s) CHECK(countOf(a, s) == countOf(b, s));
  CHECK(countOf(a, sp("pb:rabbit")) > 3);
  CHECK(countOf(a, sp("pb:elephant")) == 0);  // elephants live on the savannah and in jungles
  // Nothing spawns right next to the player.
  for (const Creature& c : a.creatures()) CHECK(dist(c, at(0, 0)) > 20);

  Field savannah;
  savannah.b = world::Biome::Savannah;
  Ecosystem s(g_lib);
  s.setSeed(42);
  Run r3;
  r3.go(s, savannah, at(0, 0), noon(), 1.0f);
  CHECK(countOf(s, sp("pb:zebra")) > 0);
  CHECK(countOf(s, sp("pb:deer")) == 0);
  CHECK(countOf(s, sp("pb:wolf")) == 0);
  // Herds share a group and have one leader.
  for (const Creature& c : s.creatures())
    if (c.species == sp("pb:zebra")) {
      CHECK(c.group != 0);
      int leaders = 0;
      for (const Creature& o : s.creatures()) leaders += o.group == c.group && o.leader;
      CHECK(leaders == 1);
    }

  // Walking far away puts the animals away; coming back brings them back.
  const std::size_t before = a.creatures().size();
  r1.go(a, grass, at(5000, 0), noon(), 1.1f);
  for (const Creature& c : a.creatures()) CHECK(dist(c, at(5000, 0)) < 400);
  r1.go(a, grass, at(0, 0), noon(), 1.1f);
  CHECK(a.creatures().size() == before);
}

void testDepletion() {
  Field grass;
  Ecosystem e(g_lib);
  e.setSeed(7);
  Run r;
  r.go(e, grass, at(0, 0), noon(), 1.0f);
  const SpeciesIndex rabbit = sp("pb:rabbit");
  const int before = countOf(e, rabbit);
  CHECK(before > 2);
  // Kill every rabbit.
  Clock c = noon();
  std::vector<std::uint32_t> ids;
  for (const Creature& x : e.creatures())
    if (x.species == rabbit) ids.push_back(x.id);
  for (std::uint32_t id : ids) {
    const Creature* x = e.find(id);
    CHECK(e.hit(id, 100, DamageType::Pierce, e.center(*x), {1, 0, 0}, c));
    CHECK(!e.find(id)->alive());
  }
  const auto hits = e.takeHits();
  CHECK(int(hits.size()) == before);
  CHECK(hits.empty() || hits.back().killed);
  // Leave and come back: the region is still empty of rabbits.
  r.go(e, grass, at(5000, 0), c, 1.1f);
  r.go(e, grass, at(0, 0), c, 1.1f);
  CHECK(countOf(e, rabbit) == 0);
  // Save and load the kills.
  json::Writer w;
  e.write(w);
  json::Document doc;
  std::string err;
  CHECK(doc.parse(w.text(), "life", err));
  Ecosystem e2(g_lib);
  e2.setSeed(7);
  e2.read(doc.root(), err);
  CHECK(err.empty());
  r.go(e2, grass, at(0, 0), c, 1.1f);
  CHECK(countOf(e2, rabbit) == 0);
  // A game day later (regrowDays 1) they're back.
  Clock later = c;
  later.time += 1.1 * later.daySeconds;
  r.go(e2, grass, at(5000, 0), later, 1.1f);
  r.go(e2, grass, at(0, 0), later, 1.1f);
  CHECK(countOf(e2, rabbit) == before);
}

Ecosystem quiet() {
  Ecosystem e(g_lib);
  e.autoSpawn = false;
  return e;
}

void testRabbit() {
  Field f;
  Clock c = noon();
  c.timeOfDay = 0.3f;  // morning twilight: rabbits are about
  {
    Ecosystem e = quiet();
    const std::uint32_t id = e.spawn(sp("pb:rabbit"), {10, 0, 0});
    Run r;
    r.go(e, f, at(0, 0), c, 1.0f);
    CHECK(e.find(id)->mode == Mode::Freeze);  // you walked near: it holds still
    r.go(e, f, at(6, 0), c, 1.0f);          // closer: it bolts
    CHECK(e.find(id)->mode == Mode::Flee);
    r.go(e, f, at(6, 0), c, 3.0f);
    CHECK(dist(*e.find(id), at(6, 0)) > 14);
  }
  {
    // Sprinting at it: no freezing, it runs straight away.
    Ecosystem e = quiet();
    const std::uint32_t id = e.spawn(sp("pb:rabbit"), {12, 0, 0});
    Run r;
    r.go(e, f, at(0, 0, true), c, 0.6f);
    CHECK(e.find(id)->mode == Mode::Flee);
  }
}

void testHerd() {
  Field f;
  Clock c = noon();
  c.timeOfDay = 0.3f;
  Ecosystem e = quiet();
  const std::uint32_t g = e.newGroup();
  std::vector<std::uint32_t> deer;
  for (int i = 0; i < 4; ++i) deer.push_back(e.spawn(sp("pb:deer"), {40.0 + i * 2, 0, double(i)}, g, i == 0));
  Run r;
  r.go(e, f, at(0, 0), c, 1.0f);
  for (auto id : deer) CHECK(e.find(id)->mode != Mode::Flee);  // too far to bother
  // A spear hits one: the whole herd runs.
  const Creature* first = e.find(deer[2]);
  CHECK(e.hit(deer[2], 10, DamageType::Pierce, e.center(*first), {1, 0, 0}, c));
  r.go(e, f, at(0, 0), c, 0.5f);
  for (auto id : deer) CHECK(e.find(id)->mode == Mode::Flee);
  const double before = dist(*e.find(deer[0]), at(0, 0));
  r.go(e, f, at(0, 0), c, 2.0f);
  CHECK(dist(*e.find(deer[0]), at(0, 0)) > before + 5);
}

void testBear() {
  Field f;
  Ecosystem e = quiet();
  const std::uint32_t id = e.spawn(sp("pb:bear"), {0, 0, 11});
  Run r;
  r.go(e, f, at(0, 0), noon(), 1.0f);
  CHECK(e.find(id)->mode == Mode::Warn);
  CHECK(!r.notices.empty() && r.notices[0].text.find("bear") != std::string::npos);
  CHECK(r.playerHits() == 0);
  // Back away slowly and it calms down.
  r.go(e, f, at(0, -12), noon(), 4.0f);
  CHECK(r.playerHits() == 0);
  CHECK(e.find(id)->mode != Mode::Charge && e.find(id)->mode != Mode::Attack);
  // Walk right up to it: it charges and hits hard.
  Run r2;
  const Creature* b = e.find(id);
  r2.go(e, f, at(b->pos.x, b->pos.z - 3), noon(), 6.0f);
  CHECK(r2.playerHits() > 0);
  if (r2.playerHits() > 0) CHECK(r2.hits[0].damage > 20);
}

void testWolvesHunt() {
  Field f;
  Ecosystem e = quiet();
  const std::uint32_t g = e.newGroup();
  std::vector<std::uint32_t> wolves;
  for (int i = 0; i < 3; ++i) wolves.push_back(e.spawn(sp("pb:wolf"), {double(i), 0, 0}, g, i == 0));
  for (auto id : wolves) e.findMut(id)->hunger = 1;
  const std::uint32_t deer = e.spawn(sp("pb:deer"), {0, 0, 22});
  Run r;
  r.go(e, f, Observer{}, night(), 40.0f);
  CHECK(!e.find(deer)->alive());
  bool eating = false;
  for (auto id : wolves) eating |= e.find(id)->mode == Mode::Eat;
  CHECK(eating);
  CHECK(e.depletion(e.find(deer)->home, sp("pb:deer"), night().time + 40, night().daySeconds) == 1);
}

void testHostile() {
  Field f;
  f.b = world::Biome::Desert;
  // A scorpion lies buried by day and bursts out when you step close.
  Ecosystem e = quiet();
  const std::uint32_t id = e.spawn(sp("pb:giant_scorpion"), {0, 0, 10});
  e.findMut(id)->mode = Mode::Burrowed;
  Run r;
  r.go(e, f, at(0, 0), noon(), 2.0f);
  CHECK(e.find(id)->mode == Mode::Burrowed);
  std::uint32_t hitId;
  double t;
  CHECK(!e.raycast({0, 0.3, 0}, {0, 0, 1}, 20, true, hitId, t));  // you can't hit what you can't see
  r.go(e, f, at(0, 8), noon(), 3.0f);
  CHECK(e.find(id)->mode != Mode::Burrowed);
  CHECK(r.playerHits() > 0);
  bool venom = false;
  for (auto& h : r.hits) venom |= h.victim == kPlayer && h.venom > 0;
  CHECK(venom);
  // A spider at night comes for you from a distance; by day it waits in ambush.
  Ecosystem s = quiet();
  const std::uint32_t sid = s.spawn(sp("pb:giant_spider"), {0, 0, 12});
  Run r2;
  r2.go(s, f, at(0, 0), noon(), 2.0f);
  CHECK(s.find(sid)->mode == Mode::Ambush);
  r2.go(s, f, at(0, 0), night(), 4.0f);
  CHECK(r2.playerHits() > 0);
}

void testElephants() {
  Field f;
  f.b = world::Biome::Savannah;
  Ecosystem e = quiet();
  const std::uint32_t g = e.newGroup();
  const std::uint32_t mum = e.spawn(sp("pb:elephant"), {0, 0, 30}, g, true);
  const std::uint32_t calf = e.spawn(sp("pb:elephant"), {4, 0, 22}, g, false, true);
  CHECK(e.find(calf)->young && e.find(calf)->scale < e.find(mum)->scale);
  Run r;
  r.go(e, f, at(30, 0), noon(), 2.0f);
  CHECK(r.playerHits() == 0);  // peaceful at a distance
  // Go near the calf: its mother warns, and the calf runs to safety.
  r.go(e, f, at(4, 16), noon(), 2.0f);
  bool warned = false;
  for (auto& n : r.notices) warned |= n.text.find("trumpet") != std::string::npos;
  CHECK(warned);
  CHECK(e.find(calf)->mode == Mode::Flee);
  CHECK(r.playerHits() == 0);
  // Ignore the warning and walk up to her: she charges.
  const Creature* m = e.find(mum);
  r.go(e, f, at(m->pos.x + 3, m->pos.z - 4), noon(), 6.0f);
  CHECK(r.playerHits() > 0);
}

void testObstacles() {
  Field f;
  f.walls.push_back({{4, 0, -50}, {5, 3, 50}});  // a long wall at x = 4..5
  f.waterX = 20;
  Ecosystem e = quiet();
  const std::uint32_t id = e.spawn(sp("pb:boar"), {0, 0, 0});
  Creature* b = e.findMut(id);
  b->mode = Mode::Wander;
  b->goal = {30, 0, 0};
  b->hold = 100;
  Run r;
  for (int i = 0; i < 200; ++i) {
    r.go(e, f, Observer{}, noon(), 0.1f);
    CHECK(e.find(id)->pos.x < 4.0);
  }
  // Animals never wade into the sea.
  Ecosystem w = quiet();
  const std::uint32_t z = w.spawn(sp("pb:deer"), {15, 0, 0});
  Run r2;
  for (int i = 0; i < 100; ++i) {
    r2.go(w, f, at(0, 0, true), noon(), 0.1f);
    CHECK(w.find(z)->pos.x <= 20.0);
  }
}

void testRaycastAndCarcass() {
  Field f;
  Ecosystem e = quiet();
  e.carcassSeconds = 5;
  const std::uint32_t id = e.spawn(sp("pb:deer"), {0, 0, 5});
  std::uint32_t got = 0;
  double t = 0;
  CHECK(e.raycast({0, 0.9, 0}, {0, 0, 1}, 10, false, got, t) && got == id && t > 3 && t < 5);
  CHECK(!e.raycast({0, 0.9, 0}, {0, 0, -1}, 10, false, got, t));
  e.hit(id, 1000, DamageType::Cut, {0, 0.9, 5}, {0, 0, 1}, noon());
  CHECK(!e.raycast({0, 0.2, 0}, {0, 0, 1}, 10, false, got, t));
  CHECK(e.raycast({0, 0.2, 0}, {0, 0, 1}, 10, true, got, t) && got == id);
  Run r;
  r.go(e, f, Observer{}, noon(), 6.0f);
  CHECK(e.find(id) == nullptr);  // the carcass rotted away
}

void testGiraffeBrowses() {
  Field f;
  f.b = world::Biome::Savannah;
  f.trees.push_back({12, 0, 0});
  Ecosystem e = quiet();
  const std::uint32_t id = e.spawn(sp("pb:giraffe"), {0, 0, 0});
  Run r;
  bool browsed = false;
  for (int i = 0; i < 60 && !browsed; ++i) {
    r.go(e, f, Observer{}, noon(), 0.5f);
    const Creature* g = e.find(id);
    browsed = g->mode == Mode::Browse && std::hypot(g->pos.x - 12, g->pos.z) < 2.5;
  }
  CHECK(browsed);
}

}  // namespace

int main() {
  std::string err;
  if (!g_lib.load("data/life/species.json", err)) {
    std::printf("species: %s\n", err.c_str());
    return 1;
  }
  testLibrary();
  testSpawning();
  testDepletion();
  testRabbit();
  testHerd();
  testBear();
  testWolvesHunt();
  testHostile();
  testElephants();
  testObstacles();
  testRaycastAndCarcass();
  testGiraffeBrowses();
  return testResult();
}
