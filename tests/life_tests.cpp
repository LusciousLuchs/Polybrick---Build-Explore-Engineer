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
  double perchHeight = 4;  // a tree's top, for birds
  double groundY(double, double) const override { return 0; }
  bool findPerch(DVec3 near, double radius, DVec3& at) const override {
    double best = radius;
    bool found = false;
    for (const DVec3& p : trees) {
      const double d = std::hypot(p.x - near.x, p.z - near.z);
      if (d < best) {
        best = d;
        at = {p.x, perchHeight, p.z};
        found = true;
      }
    }
    return found;
  }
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
  const HitEvent& playerHit() const {  // the first blow on the player (call when playerHits() > 0)
    for (const HitEvent& h : hits)
      if (h.victim == kPlayer) return h;
    return hits.front();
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
  CHECK(g_lib.size() == 26);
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
  for (int i = 0; i < 120 && !browsed; ++i) {  // it may wander off first
    r.go(e, f, Observer{}, noon(), 0.5f);
    const Creature* g = e.find(id);
    browsed = g->mode == Mode::Browse && std::hypot(g->pos.x - 12, g->pos.z) < 2.5;
  }
  CHECK(browsed);
}


// Each animal fights its own way: a zebra or horse turns its back and kicks, an elephant charges and tosses you on
// its tusks, a lion rakes with alternate paws.
void testAttackStyles() {
  CHECK(g_lib.def(sp("pb:lion")).attack.style == AttackStyle::Swipe);
  CHECK(g_lib.def(sp("pb:bear")).attack.style == AttackStyle::Swipe);
  CHECK(g_lib.def(sp("pb:zebra")).attack.style == AttackStyle::Kick);
  CHECK(g_lib.def(sp("pb:giraffe")).attack.style == AttackStyle::Kick);
  CHECK(g_lib.def(sp("pb:elephant")).attack.style == AttackStyle::Gore);
  CHECK(g_lib.def(sp("pb:elephant")).has(kCharge) && g_lib.def(sp("pb:elephant")).attack.type == DamageType::Pierce);
  CHECK(g_lib.def(sp("pb:boar")).attack.style == AttackStyle::Gore);
  CHECK(g_lib.def(sp("pb:wolf")).attack.style == AttackStyle::Bite);
  CHECK(g_lib.def(sp("pb:giant_scorpion")).attack.style == AttackStyle::Sting);
  AttackStyle st;
  CHECK(attackStyleFromId("gore", st) && st == AttackStyle::Gore && !attackStyleFromId("headbutt", st));
  CHECK(std::string(attackStyleId(AttackStyle::Kick)) == "kick");
  // The horse: a herd grazer that kicks, can be tamed, and is hunted.
  const SpeciesDef& horse = g_lib.def(sp("pb:horse"));
  CHECK(!horse.enemy() && horse.has(kHerd) && horse.has(kKick) && horse.attack.style == AttackStyle::Kick);
  CHECK(horse.tameable() && horse.eats("pb:wild_grain"));
  CHECK(horse.density[int(world::Biome::Grasslands)] > 0);
  for (const char* hunter : {"pb:wolf", "pb:lion"}) {
    const auto& prey = g_lib.def(sp(hunter)).prey;
    CHECK(std::find(prey.begin(), prey.end(), sp("pb:horse")) != prey.end());
  }

  Field f;
  f.b = world::Biome::Savannah;
  auto rearOff = [](const Creature& c, DVec3 p) {  // how far its hindquarters are from pointing at p
    float a = float(std::atan2(p.x - c.pos.x, p.z - c.pos.z)) + 3.14159265f - c.yaw;
    while (a > 3.14159265f) a -= 2 * 3.14159265f;
    while (a < -3.14159265f) a += 2 * 3.14159265f;
    return std::abs(a);
  };
  // Slap a zebra (or a horse) that's facing you: it spins round and kicks you away.
  for (const char* kicker : {"pb:zebra", "pb:horse"}) {
    Ecosystem e = quiet();
    const std::uint32_t id = e.spawn(sp(kicker), {0, 0, 1.9});
    Creature* z = e.findMut(id);
    z->yaw = 3.14159265f;  // looking at you
    z->scale = 1;
    e.hit(id, 1, DamageType::Blunt, {0, 1, 1.9}, {0, 0, 1}, noon());
    Run r;
    const Observer me = at(0, 0);
    float offAtWindup = -1;
    for (int i = 0; i < 80 && r.playerHits() == 0; ++i) {
      const Creature* c = e.find(id);
      if (c->windup >= 0 && offAtWindup < 0) offAtWindup = rearOff(*c, me.pos);
      r.go(e, f, me, noon(), 0.05f);
    }
    CHECK(offAtWindup >= 0 && offAtWindup < 0.75f);  // its back was to you when it started the kick
    CHECK(r.playerHits() == 1);
    if (r.playerHits() == 1) {
      const HitEvent& h = r.playerHit();
      CHECK(h.type == DamageType::Blunt);
      CHECK(h.knock.z < -2 && h.knock.y > 1);  // back (away from it) and up
    }
    const Creature* c = e.find(id);
    CHECK(c->strikes == 1 && c->struck < 0.2f && c->windup < 0);
  }
  // Step back as it turns, and the kick misses.
  {
    Ecosystem e = quiet();
    const std::uint32_t id = e.spawn(sp("pb:zebra"), {0, 0, 1.9});
    e.findMut(id)->yaw = 3.14159265f;
    e.findMut(id)->scale = 1;
    e.hit(id, 1, DamageType::Blunt, {0, 1, 1.9}, {0, 0, 1}, noon());
    Run r;
    r.go(e, f, at(0, 0), noon(), 0.4f);
    CHECK(e.find(id)->mode == Mode::Attack || e.find(id)->mode == Mode::Chase);
    r.go(e, f, at(0, -2.5, true), noon(), 2.0f);
    CHECK(r.playerHits() == 0);
  }
  // Annoy an elephant from across the clearing: she charges, dips her tusks and throws you.
  {
    Ecosystem e = quiet();
    const std::uint32_t id = e.spawn(sp("pb:elephant"), {0, 0, 14});
    e.findMut(id)->yaw = 3.14159265f;
    e.hit(id, 5, DamageType::Pierce, {0, 1.5, 14}, {0, 0, 1}, noon());
    Run r;
    bool charged = false;
    for (int i = 0; i < 200 && r.playerHits() == 0; ++i) {
      r.go(e, f, at(0, 0), noon(), 0.05f);
      charged |= e.find(id)->mode == Mode::Charge;
    }
    CHECK(charged);
    CHECK(r.playerHits() == 1);
    if (r.playerHits() == 1) {
      const HitEvent& h = r.playerHit();
      CHECK(h.type == DamageType::Pierce && h.damage > 30);
      CHECK(h.knock.z < -4 && h.knock.y > 5);  // tossed: away from her and high
    }
  }
  // A lion swipes with one paw, then the other.
  {
    Ecosystem e = quiet();
    const std::uint32_t id = e.spawn(sp("pb:lion"), {0, 0, 2.2});
    e.findMut(id)->yaw = 3.14159265f;
    e.findMut(id)->target = kPlayer;
    e.findMut(id)->anger = 30;
    e.findMut(id)->angerAt = kPlayer;
    Run r;
    r.go(e, f, at(0, 0), night(), 4.0f);
    CHECK(r.playerHits() >= 2);
    CHECK(e.find(id)->strikes >= 2);
    for (const HitEvent& h : r.hits)
      if (h.victim == kPlayer) CHECK(h.type == DamageType::Claw && h.knock.z < 0 && h.knock.y < 1);
  }
}

void testKinds() {
  for (const char* id : {"pb:wolf", "pb:bear", "pb:lion", "pb:giant_scorpion", "pb:giant_spider"}) CHECK(g_lib.def(sp(id)).enemy());
  for (const char* id : {"pb:rabbit", "pb:fox", "pb:deer", "pb:boar", "pb:zebra", "pb:giraffe", "pb:elephant"})
    CHECK(!g_lib.def(sp(id)).enemy());
  for (const char* id : {"pb:rabbit", "pb:fox", "pb:deer", "pb:boar", "pb:wolf", "pb:elephant"}) CHECK(g_lib.def(sp(id)).tameable());
  for (const char* id : {"pb:bear", "pb:lion", "pb:giant_spider", "pb:giant_scorpion", "pb:zebra", "pb:giraffe"})
    CHECK(!g_lib.def(sp(id)).tameable());
  CHECK(g_lib.def(sp("pb:wolf")).eats("pb:raw_meat") && !g_lib.def(sp("pb:wolf")).eats("pb:berries"));
  CHECK(g_lib.def(sp("pb:wolf")).fighter() && !g_lib.def(sp("pb:rabbit")).fighter() && !g_lib.def(sp("pb:fox")).fighter());
  for (const SpeciesDef& d : g_lib.defs()) CHECK(d.tameMin <= d.tameMax);
  // The default follows the temperament; the file can say otherwise; nonsense is refused.
  CHECK(defaultKind(Temperament::Hostile) == Kind::Enemy && defaultKind(Temperament::Defensive) == Kind::Neutral);
  Kind k;
  CHECK(kindFromId("enemy", k) && k == Kind::Enemy && !kindFromId("friend", k));
  CHECK(std::string(kindName(Kind::Neutral)) == "Neutral");
}

// Demanding: more enemies, tougher animals.
void testDifficulty() {
  Field forest;
  forest.b = world::Biome::Taiga;
  auto census = [&](float enemies, float health, int& enemyCount, int& neutralCount, float& wolfHealth) {
    Ecosystem e(g_lib);
    e.setSeed(5);
    e.maxCreatures = 5000;
    e.spawnRadius = 1500;
    e.despawnRadius = 1700;
    e.enemySpawnScale = enemies;
    e.healthScale = health;
    Run r;
    r.go(e, forest, at(0, 0), noon(), 0.1f);
    enemyCount = neutralCount = 0;
    wolfHealth = 0;
    for (const Creature& c : e.creatures()) {
      (g_lib.def(c.species).enemy() ? enemyCount : neutralCount) += 1;
      if (c.species == sp("pb:wolf") && !c.young) wolfHealth = std::max(wolfHealth, c.maxHealth);
    }
  };
  int en, nn, ed, nd;
  float wn, wd;
  census(1, 1, en, nn, wn);
  census(2, 1.5f, ed, nd, wd);
  std::printf("  enemies: normal %d, demanding %d; neutrals %d / %d; wolf health %.0f / %.0f\n", en, ed, nn, nd, wn, wd);
  CHECK(en > 5);
  CHECK(ed > en * 1.6 && ed < en * 2.4);
  CHECK(nd == nn);
  CHECK(std::abs(wd - wn * 1.5f) < 0.01f);
}

void testTaming() {
  Field f;
  Clock c = noon();
  c.timeOfDay = 0.3f;  // rabbits are about
  const SpeciesIndex rabbit = sp("pb:rabbit");
  Ecosystem e = quiet();
  const std::uint32_t id = e.spawn(rabbit, {9, 0, 0});
  const std::uint64_t home = e.find(id)->home;
  Observer me = at(0, 0);
  me.held = "pb:berries";
  Run r;
  // Holding berries and walking: it comes to you instead of freezing.
  r.go(e, f, me, c, 4.0f);
  CHECK(e.find(id)->lured);
  CHECK(dist(*e.find(id), me) < 3);
  // The wrong food: it doesn't eat that, and nothing is used up.
  CHECK(e.feed(id, "pb:raw_meat", me, c).what == Feed::WrongFood);
  // Feed it until it's yours (1 or 2 feeds).
  FeedResult fr;
  int feeds = 0;
  do {
    fr = e.feed(id, "pb:berries", me, c);
    ++feeds;
  } while (fr.what == Feed::Fed && feeds < 10);
  CHECK(fr.what == Feed::Tamed);
  CHECK(feeds >= 1 && feeds <= 2);
  const Creature* t = e.find(id);
  CHECK(t->tame && !t->name.empty() && t->group == 0);
  CHECK(e.tameCount() == 1);
  CHECK(e.depletion(home, rabbit, c.time, c.daySeconds) == 1);  // its home gets another, in time
  // It follows you.
  Observer away = me;
  away.pos = {25, 0, 0};
  r.go(e, f, away, c, 8.0f);
  CHECK(dist(*e.find(id), away) < 5);
  // Too far: it catches up at once.
  away.pos = {300, 0, 0};
  r.go(e, f, away, c, 1.0f);
  CHECK(dist(*e.find(id), away) < 6);
  // Told to stay, it stays.
  e.setStay(id, true);
  const DVec3 spot = e.find(id)->pos;
  away.pos = {340, 0, 0};
  r.go(e, f, away, c, 6.0f);
  CHECK(std::hypot(e.find(id)->pos.x - spot.x, e.find(id)->pos.z - spot.z) < 5);
  // Fed when not hurt: not hungry. Hurt: it heals.
  CHECK(e.feed(id, "pb:berries", away, c).what == Feed::Full);
  e.findMut(id)->health = 1;
  CHECK(e.feed(id, "pb:berries", away, c).what == Feed::Healed && e.find(id)->health > 1);
  // Called, it comes.
  CHECK(e.callTame(away.pos, 80) == 1);
  CHECK(!e.find(id)->stay);
  r.go(e, f, away, c, 10.0f);
  CHECK(dist(*e.find(id), away) < 5);
  e.rename(id, "  Flopsy  ");
  CHECK(e.find(id)->name == "Flopsy");

  // Saved with the world; nothing else alive is.
  e.setStay(id, true);
  e.spawn(rabbit, {50, 0, 50});
  json::Writer w;
  e.write(w);
  json::Document doc;
  std::string err;
  CHECK(doc.parse(w.text(), "life", err));
  Ecosystem e2 = quiet();
  e2.read(doc.root(), err);
  CHECK(err.empty());
  CHECK(e2.creatures().size() == 1);
  if (!e2.creatures().empty()) {
    const Creature& back = e2.creatures()[0];
    CHECK(back.tame && back.stay && back.name == "Flopsy" && back.species == rabbit);
    CHECK(std::hypot(back.pos.x - e.find(id)->pos.x, back.pos.z - e.find(id)->pos.z) < 0.01);
  }

  // Tame animals are never put away with their region.
  Ecosystem roam(g_lib);
  roam.setSeed(3);
  const std::uint32_t pet = roam.spawn(rabbit, {0, 0, 0});
  roam.findMut(pet)->tame = true;
  roam.findMut(pet)->stay = true;
  roam.findMut(pet)->stayAt = {0, 0, 0};
  Run rr;
  rr.go(roam, f, at(0, 0), c, 1.1f);
  rr.go(roam, f, at(5000, 0), c, 1.1f);
  CHECK(roam.find(pet) != nullptr);

  // Set free, it's wild again.
  e.release(id);
  CHECK(!e.find(id)->tame && e.find(id)->name.empty());
  CHECK(e.tameCount() == 0);

  // A rabbit you've just hit won't eat from your hand.
  Ecosystem h = quiet();
  const std::uint32_t hurt = h.spawn(rabbit, {2, 0, 0});
  CHECK(h.hit(hurt, 1, DamageType::Blunt, h.center(*h.find(hurt)), {1, 0, 0}, c));
  CHECK(h.feed(hurt, "pb:berries", me, c).what == Feed::Angry);
  // Animals with no "tame" entry can't be tamed.
  const std::uint32_t bear = h.spawn(sp("pb:bear"), {0, 0, 30});
  CHECK(h.feed(bear, "pb:raw_meat", me, c).what == Feed::CantTame);
}

void testTameWolf() {
  Field f;
  const SpeciesIndex wolf = sp("pb:wolf");
  Ecosystem e = quiet();
  const std::uint32_t id = e.spawn(wolf, {6, 0, 0});
  Observer me = at(0, 0);
  me.held = "pb:raw_meat";
  // An enemy only comes for food if you crouch.
  CHECK(!e.lured(*e.find(id), me));
  me.sneaking = true;
  CHECK(e.lured(*e.find(id), me));
  me.sprinting = true;
  CHECK(!e.lured(*e.find(id), me));
  me.sprinting = false;
  Clock c = noon();
  FeedResult fr;
  for (int i = 0; i < 10 && fr.what != Feed::Tamed; ++i) fr = e.feed(id, "pb:raw_meat", me, c);
  CHECK(fr.what == Feed::Tamed);
  CHECK(fr.needed >= 3 && fr.needed <= 5);

  // A spider comes for you at night: your wolf goes for it.
  const std::uint32_t spider = e.spawn(sp("pb:giant_spider"), {0, 0, 14});
  Run r;
  r.go(e, f, at(0, 0), night(), 12.0f);
  int bites = 0;
  for (auto& h : r.hits) bites += h.attacker == id && h.victim == spider;
  CHECK(bites > 0);
  // It never turns on you.
  for (auto& h : r.hits) CHECK(!(h.attacker == id && h.victim == kPlayer));

  // You strike a deer: your wolf joins in.
  Ecosystem d = quiet();
  const std::uint32_t w2 = d.spawn(wolf, {0, 0, 2});
  d.findMut(w2)->tame = true;
  const std::uint32_t deer = d.spawn(sp("pb:deer"), {0, 0, 6});
  CHECK(d.hit(deer, 1, DamageType::Pierce, d.center(*d.find(deer)), {0, 0, 1}, noon()));
  CHECK(d.find(w2)->target == deer);
  CHECK(d.find(w2)->mode == Mode::Chase);
}

}  // namespace

// After dark, more of the night's enemies come up; by day the extras slip away. Schedules follow the sun.
void testNight() {
  {
    Clock c = noon();
    CHECK(c.daylight());
    c.sunHeight = -0.3f;  // a winter afternoon after sunset
    CHECK(!c.daylight());
    c = night();
    CHECK(!c.daylight());
    c.timeOfDay = 0.27f;  // just after sunrise on an even day
    CHECK(c.daylight());
    Clock a = noon(), b = noon();
    a.time = 1440 * 3.8;  // an evening...
    b.time = 1440 * 4.2;  // ...and the next morning: one night
    CHECK(a.night() == b.night());
  }
  Field jungle;
  jungle.b = world::Biome::Jungle;
  const SpeciesIndex spider = sp("pb:giant_spider");
  Ecosystem e(g_lib);
  e.setSeed(9);
  e.maxCreatures = 5000;
  e.spawnRadius = 1200;
  e.despawnRadius = 1400;
  Run r;
  r.go(e, jungle, at(0, 0), noon(), 0.1f);
  const int byDay = countOf(e, spider);
  int neutralDay = 0;
  for (const Creature& c : e.creatures()) neutralDay += !g_lib.def(c.species).enemy();
  // Night falls: the regions about you fill with prowlers.
  Clock dark = night();
  r.go(e, jungle, at(0, 0), dark, 1.1f);
  const int byNight = countOf(e, spider);
  int prowlers = 0, neutralNight = 0;
  for (const Creature& c : e.creatures()) {
    prowlers += c.prowler;
    neutralNight += !g_lib.def(c.species).enemy();
    if (c.prowler) CHECK(c.species == spider && !c.young);
  }
  std::printf("  spiders: %d by day, %d by night (%d prowlers)\n", byDay, byNight, prowlers);
  CHECK(byDay > 10);
  CHECK(byNight > byDay * 1.5 && byNight < byDay * 2.6);
  CHECK(neutralNight == neutralDay);
  // Still the same night a minute later: no more come.
  r.go(e, jungle, at(0, 0), dark, 1.1f);
  CHECK(countOf(e, spider) == byNight);
  // A prowler killed isn't one of the region's own: the region isn't short a spider tomorrow.
  for (const Creature& c : e.creatures())
    if (c.prowler) {
      const std::uint64_t home = c.home;
      CHECK(e.hit(c.id, 1e6f, DamageType::Cut, c.pos, {1, 0, 0}, dark));
      CHECK(e.depletion(home, spider, dark.time, dark.daySeconds) == 0);
      break;
    }
  // Day breaks: the prowlers slip away, those far from you at once.
  Clock dawn = noon();
  dawn.time = dark.time + 600;
  r.go(e, jungle, at(0, 0), dawn, 1.1f);
  int left = 0;
  for (const Creature& c : e.creatures())
    if (c.prowler && c.alive()) {
      ++left;
      CHECK(dist(c, at(0, 0)) <= 40 || c.mode == Mode::Chase || c.mode == Mode::Attack);
    }
  CHECK(countOf(e, spider) <= byDay + left);
  // No night bonus: as many by night as by day.
  Ecosystem plain(g_lib);
  plain.setSeed(9);
  plain.maxCreatures = 5000;
  plain.spawnRadius = 1200;
  plain.despawnRadius = 1400;
  plain.nightEnemies = 0;
  Run r2;
  r2.go(plain, jungle, at(0, 0), dark, 0.1f);
  CHECK(countOf(plain, spider) == byDay);
}

// Bears sleep through the winter: a sleeping bear stays asleep when you walk past at a distance it would hear in summer.
void testHibernation() {
  Field f;
  f.b = world::Biome::Taiga;
  CHECK(g_lib.def(sp("pb:bear")).has(kHibernate));
  CHECK(!g_lib.def(sp("pb:wolf")).has(kHibernate));
  Clock winter = noon(), summer = noon();
  winter.season = 3;
  summer.season = 1;
  CHECK(winter.winter() && !summer.winter());
  // Far from anyone, at noon: up and about in summer, asleep in winter.
  {
    Ecosystem e = quiet();
    const std::uint32_t a = e.spawn(sp("pb:bear"), {0, 0, 0});
    Run r;
    r.go(e, f, at(300, 300), summer, 3.0f);
    CHECK(e.find(a)->mode != Mode::Sleep);
  }
  Ecosystem e = quiet();
  const std::uint32_t b = e.spawn(sp("pb:bear"), {0, 0, 0});
  Run r;
  r.go(e, f, at(300, 300), winter, 3.0f);
  CHECK(e.find(b)->mode == Mode::Sleep);
  // Walk by at 14 m: it sleeps on.
  r.go(e, f, at(0, -14), winter, 3.0f);
  CHECK(e.find(b)->mode == Mode::Sleep);
  CHECK(r.playerHits() == 0);
  // Other animals keep their days.
  Ecosystem e2 = quiet();
  const std::uint32_t w = e2.spawn(sp("pb:deer"), {0, 0, 0});
  Run r2;
  r2.go(e2, f, at(300, 300), winter, 3.0f);
  CHECK(e2.find(w)->mode != Mode::Sleep);
}

// Birds (0.21): flight, roosting, swimming, the seagull's theft, a swan guarding a nest, the flock in the air, a rooster
// at dawn, geese gone in winter, a tame hen's eggs.
void testBirds() {
  const SpeciesDef& duck = g_lib.def(sp("pb:duck"));
  CHECK(duck.flies() && duck.has(kSwim) && duck.has(kDabble) && duck.lays == "pb:egg" && duck.tameable());
  const SpeciesDef& gull = g_lib.def(sp("pb:seagull"));
  CHECK(gull.has(kSteal) && gull.has(kSwim) && !gull.tameable());
  const SpeciesDef& swan = g_lib.def(sp("pb:swan"));
  CHECK(swan.has(kHiss) && swan.has(kGuardNest) && swan.attack.style == AttackStyle::Buffet && swan.attack.knock > 0);
  CHECK(g_lib.def(sp("pb:goose")).has(kMigrate) && g_lib.def(sp("pb:goose")).has(kHonk));
  CHECK(g_lib.def(sp("pb:wild_chicken")).has(kCrow) && g_lib.def(sp("pb:wild_chicken")).has(kPerch));
  CHECK(g_lib.def(sp("pb:wild_turkey")).has(kFan) && g_lib.def(sp("pb:peacock")).has(kFan));
  CHECK(g_lib.def(sp("pb:fox")).prey.size() == 4);
  CHECK(std::string(modeName(Mode::Fly)) == "fly" && std::string(modeName(Mode::Perch)) == "perch" &&
        std::string(modeName(Mode::Dead)) == "dead");

  // Run at a pigeon and it bursts into the air; with you gone it comes down again, well off.
  {
    Field f;
    Ecosystem e(g_lib);
    e.autoSpawn = false;
    const std::uint32_t id = e.spawn(sp("pb:pigeon"), {0, 0, 0});
    Run r;
    r.go(e, f, at(-5, 0, true), noon(), 2);
    const Creature& c = *e.find(id);
    CHECK(c.mode == Mode::Flee);
    CHECK(c.flying);
    CHECK(c.pos.y > 1.0);
    CHECK(c.flap != 0);
    // (It may well take off again on its own once it's down: look for the landing, not the moment.)
    bool landed = false;
    DVec3 where;
    for (int i = 0; i < 80 && !landed; ++i) {
      r.go(e, f, at(-400, 0), noon(), 0.5f);
      landed = !c.flying && c.pos.y == 0 && c.mode != Mode::Flee;
      where = c.pos;
    }
    CHECK(landed);
    CHECK(std::hypot(where.x, where.z) > 15);
    // Shot out of the air, a bird falls to the ground.
    r.go(e, f, at(c.pos.x - 5, c.pos.z, true), noon(), 1.5f);
    CHECK(c.flying && c.pos.y > 0.5);
    CHECK(e.hit(id, 100, DamageType::Pierce, c.pos, {1, 0, 0}, noon()));
    CHECK(!c.alive());
    r.go(e, f, at(-400, 0), noon(), 4);
    CHECK(!c.flying);
    CHECK(c.pos.y == 0);
  }
  // At night a pigeon flies up to roost in a tree, and comes down for the day.
  {
    Field f;
    f.trees.push_back({8, 0, 8});
    Ecosystem e(g_lib);
    e.autoSpawn = false;
    const std::uint32_t id = e.spawn(sp("pb:pigeon"), {0, 0, 0});
    Run r;
    r.go(e, f, at(-400, 0), night(), 25);
    const Creature& c = *e.find(id);
    CHECK(c.perched);
    CHECK(c.mode == Mode::Perch);
    CHECK(std::abs(c.pos.y - 4) < 0.01);
    CHECK(std::hypot(c.pos.x - 8, c.pos.z - 8) < 0.5);
    bool down = false;
    for (int i = 0; i < 140 && !down; ++i) {
      r.go(e, f, at(-400, 0), noon(), 0.5f);
      down = !c.perched && !c.flying && c.pos.y == 0;
    }
    CHECK(down);
  }
  // Ducks float; a fox can't follow them onto the water.
  {
    Field f;
    f.waterX = 5;
    Ecosystem e(g_lib);
    e.autoSpawn = false;
    const std::uint32_t d = e.spawn(sp("pb:duck"), {12, 0, 0});
    const std::uint32_t x = e.spawn(sp("pb:fox"), {-2, 0, 0});
    Creature& fox = *e.findMut(x);
    fox.hunger = 1;
    Run r;
    r.go(e, f, at(-400, 0), night(), 1);
    CHECK(e.find(d)->swimming);
    r.go(e, f, at(-400, 0), night(), 12);
    CHECK(e.find(x)->pos.x < 5.5);
    CHECK(e.find(d)->alive());
  }
  // A seagull snatches the food out of your hand, then makes off with it; nothing in your hand, nothing taken.
  {
    Field f;
    Ecosystem e(g_lib);
    e.autoSpawn = false;
    const std::uint32_t id = e.spawn(sp("pb:seagull"), {0, 0, 0});
    Observer o = at(16, 0);  // in sight, but not so close that a wary bird moves off
    o.held = "pb:bread";
    Clock c = noon();
    std::vector<std::uint32_t> thefts;
    for (float t = 0; t < 1.5f && thefts.empty(); t += 0.05f) {
      c.time += 0.05;
      e.update(0.05f, f, o, c);
      for (std::uint32_t th : e.takeThefts()) thefts.push_back(th);
    }
    CHECK(thefts.empty());  // not food, as far as the gull knows
    o.heldFood = true;  // a gull off on a flight of its own comes about for this as soon as it sees it
    for (float t = 0; t < 90 && thefts.empty(); t += 0.05f) {
      c.time += 0.05;
      e.update(0.05f, f, o, c);
      for (std::uint32_t th : e.takeThefts()) thefts.push_back(th);
    }
    CHECK(thefts.size() == 1 && thefts[0] == id);
    const Creature& g = *e.find(id);
    CHECK(g.flying && g.mode == Mode::Flee && g.cooldown > 20);
    Run r;
    r.go(e, f, o, c, 3);
    CHECK(e.takeThefts().empty());  // not again for a while
    CHECK(dist(g, o) > 6);
  }
  // Rob a nest and the swan beside it hisses and comes at you, beating with its wings.
  {
    Field f;
    Ecosystem e(g_lib);
    e.autoSpawn = false;
    const std::uint32_t id = e.spawn(sp("pb:swan"), {0, 0, 0});
    Run r;
    r.go(e, f, at(7, 0), noon(), 1);
    CHECK(e.find(id)->mode != Mode::Chase && e.find(id)->mode != Mode::Attack);
    e.disturb({3, 0, 0}, 16);
    r.go(e, f, at(7, 0), noon(), 1);
    const Creature& sw = *e.find(id);
    CHECK(sw.target == kPlayer);
    CHECK(sw.mode == Mode::Chase || sw.mode == Mode::Attack);
    bool hissed = false;
    for (const Notice& n : r.notices) hissed = hissed || n.text.find("hisses") != std::string::npos;
    CHECK(hissed);
    r.go(e, f, at(7, 0), noon(), 12);
    CHECK(r.playerHits() > 0);
    CHECK(r.playerHit().knock.x != 0 && r.playerHit().type == DamageType::Blunt);
  }
  // The flock takes to the air together.
  {
    Field f;
    Ecosystem e(g_lib);
    e.autoSpawn = false;
    const std::uint32_t grp = e.newGroup();
    std::vector<std::uint32_t> ids;
    for (int i = 0; i < 4; ++i) ids.push_back(e.spawn(sp("pb:duck"), {i * 1.5, 0, 0}, grp, i == 0));
    Run r;
    r.go(e, f, at(-6, 0, true), noon(), 2.5f);
    int flying = 0;
    for (std::uint32_t id : ids) flying += e.find(id)->flying;
    CHECK(flying == 4);
  }
  // The rooster crows at dawn, once.
  {
    Field f;
    Ecosystem e(g_lib);
    e.autoSpawn = false;
    const std::uint32_t grp = e.newGroup();
    e.spawn(sp("pb:wild_chicken"), {0, 0, 0}, grp, true);
    e.spawn(sp("pb:wild_chicken"), {1, 0, 1}, grp, false);
    Clock dawn = noon();
    dawn.timeOfDay = 0.27f;
    Run r;
    r.go(e, f, at(14, 0), dawn, 6);  // out of the hen's flight distance, or her alarm sends him into the air first
    int crows = 0;
    for (const Notice& n : r.notices) crows += n.text.find("crows") != std::string::npos;
    CHECK(crows == 1);
  }
  // Geese fly south: none in winter, back in summer.
  {
    SpeciesLibrary lib;
    lib.add(g_lib.def(sp("pb:goose")));
    std::string err;
    CHECK(lib.link(err));
    Field f;
    f.b = world::Biome::Swamp;
    Ecosystem e(lib);
    e.setSeed(11);
    e.spawnRadius = 320;
    e.despawnRadius = 400;
    Clock winter = noon();
    winter.season = 3;
    Run r;
    r.go(e, f, at(0, 0), winter, 1.1f);
    CHECK(countOf(e, 0) == 0);
    Ecosystem e2(lib);
    e2.setSeed(11);
    e2.spawnRadius = 320;
    e2.despawnRadius = 400;
    Clock summer = noon();
    summer.season = 1;
    r.go(e2, f, at(0, 0), summer, 1.1f);
    CHECK(countOf(e2, 0) > 0);
  }
  // A tame hen lays an egg a day; the eggs are saved with her.
  {
    Field f;
    Ecosystem e(g_lib);
    e.autoSpawn = false;
    const std::uint32_t id = e.spawn(sp("pb:wild_chicken"), {0, 0, 0});
    e.makeTame(id, 1000);
    Run r;
    r.go(e, f, at(2, 0), noon(), 1500, 0.1f);
    const Creature& hen = *e.find(id);
    CHECK(hen.eggs == 1);
    bool laid = false;
    for (const Notice& n : r.notices) laid = laid || n.text.find("laid an egg") != std::string::npos;
    CHECK(laid);
    json::Writer w;
    e.write(w);
    json::Document doc;
    std::string err;
    CHECK(doc.parse(w.text(), "life", err));
    Ecosystem e2(g_lib);
    e2.read(doc.root(), err);
    CHECK(err.empty());
    CHECK(e2.creatures().size() == 1 && e2.creatures()[0].eggs == 1 && e2.creatures()[0].tame);
    CHECK(e2.takeEggs(e2.creatures()[0].id) == 1);
    CHECK(e2.takeEggs(e2.creatures()[0].id) == 0);
    CHECK(e.takeEggs(id) == 1);
  }
}

void testLivestock() {
  const SpeciesDef& cow = g_lib.def(sp("pb:cow"));
  CHECK(cow.tameable() && cow.milk.item == "pb:milk" && cow.milk.count == 4 && cow.wool.item.empty());
  CHECK(cow.attack.style == AttackStyle::Gore && cow.has(kCharge) && cow.has(kGuardYoung) && cow.growDays > 0);
  const SpeciesDef& sheep = g_lib.def(sp("pb:sheep"));
  CHECK(sheep.wool.item == "pb:wool" && sheep.wool.count == 3 && sheep.wool.days == 6 && sheep.milk.item == "pb:milk");
  const SpeciesDef& llama = g_lib.def(sp("pb:llama"));
  CHECK(llama.wool.item == "pb:wool" && llama.milk.item.empty() && llama.has(kSentinel));
  CHECK(g_lib.def(sp("pb:goat")).milk.count == 2 && g_lib.def(sp("pb:pig")).has(kRoot));
  CHECK(g_lib.def(sp("pb:elephant")).has(kMatriarch) && !cow.has(kMatriarch));
  CHECK(std::string(traitId(kMatriarch)) == "matriarch");

  // Sexes: a herd has both; its leader is a bull, but an elephant herd follows a matriarch.
  {
    Ecosystem e(g_lib);
    e.autoSpawn = false;
    e.setSeed(3);
    int females = 0, males = 0;
    const std::uint32_t g = e.newGroup();
    const std::uint32_t bull = e.spawn(sp("pb:cow"), {0, 0, 0}, g, true);
    for (int i = 0; i < 40; ++i) {
      const Creature& c = *e.find(e.spawn(sp("pb:cow"), {double(i), 0, 0}, g));
      (c.female ? females : males)++;
    }
    CHECK(females >= 8 && males >= 8);
    CHECK(!e.find(bull)->female);
    const std::uint32_t matriarch = e.spawn(sp("pb:elephant"), {100, 0, 0}, e.newGroup(), true);
    CHECK(e.find(matriarch)->female);
  }
  // A calf grows up: smaller and weaker at first, full size and health in `growDays`.
  {
    Field f;
    Ecosystem e(g_lib);
    e.autoSpawn = false;
    const std::uint32_t id = e.spawn(sp("pb:cow"), {0, 0, 0}, 0, false, true);
    const Creature* c = e.find(id);
    CHECK(c->young && c->grow < 1 && c->scale < c->adultScale && c->maxHealth < cow.health);
    const float scale0 = c->scale;
    Clock k = noon();
    Run r;
    r.go(e, f, at(200, 0), k, 2);
    c = e.find(id);
    CHECK(c->scale > scale0);
    // Jump the clock most of the way: growth is by world time, not by ticks.
    k.time += double(cow.growDays) * k.daySeconds;
    r.go(e, f, at(200, 0), k, 1);
    c = e.find(id);
    CHECK(!c->young && c->grow >= 1 && std::abs(c->scale - c->adultScale) < 1e-4f && c->maxHealth == cow.health);
  }
  // Milk and wool: once a period, from a tame adult female (milk) or a tame adult (wool); saved and loaded.
  {
    Ecosystem e(g_lib);
    e.autoSpawn = false;
    e.setSeed(5);
    const std::uint32_t id = e.spawn(sp("pb:sheep"), {0, 0, 0});
    Clock k = noon();
    CHECK(e.milk(id, k) == 0 && e.shear(id, k) == 0);  // wild
    e.makeTame(id, k.time);
    Creature* c = e.findMut(id);
    c->female = true;
    c->young = false;
    CHECK(e.milk(id, k) == 1);
    CHECK(e.milk(id, k) == 0);
    CHECK(e.shear(id, k) == 3);
    CHECK(e.find(id)->shorn);
    CHECK(e.shear(id, k) == 0);
    c->female = false;
    k.time += 2 * k.daySeconds;
    CHECK(e.milk(id, k) == 0);  // a ram
    c->female = true;
    CHECK(e.milk(id, k) == 1);
    CHECK(e.shear(id, k) == 0);  // the fleece takes six days
    json::Writer w;
    e.write(w);
    json::Document doc;
    std::string err;
    CHECK(doc.parse(w.text(), "life", err));
    Ecosystem e2(g_lib);
    e2.autoSpawn = false;
    e2.read(doc.root(), err);
    CHECK(err.empty());
    const Creature* c2 = e2.find(id);
    CHECK(c2 && c2->female && c2->milked == e.find(id)->milked && c2->shornAt == e.find(id)->shornAt);
    Field f;
    Run r;
    r.go(e2, f, at(100, 0), k, 0.3f);
    CHECK(e2.find(id)->shorn);
    k.time += 5 * k.daySeconds;
    r.go(e2, f, at(100, 0), k, 0.3f);
    CHECK(!e2.find(id)->shorn);
    CHECK(e2.shear(id, k) == 3);
  }
}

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
  testAttackStyles();
  testKinds();
  testDifficulty();
  testTaming();
  testTameWolf();
  testNight();
  testHibernation();
  testBirds();
  testLivestock();
  return testResult();
}
