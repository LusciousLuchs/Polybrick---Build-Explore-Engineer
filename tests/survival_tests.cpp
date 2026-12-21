// Tests for survival rules and world state (src/survival): a play-through from bare hands to bronze, plus needs and
// saves. Run from the repository root.
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include "TestMain.hpp"
#include "editor/Placer.hpp"
#include "survival/SurvivalWorld.hpp"
#include "world/Climate.hpp"
#include "world/TerrainMesher.hpp"

using namespace pb;
using namespace pb::survival;
using world::CellPos;

static PartLibrary g_parts;
static world::FeatureLibrary g_features;
static Rules g_rules;
static life::SpeciesLibrary g_species;

static ItemIndex item(const char* id) {
  const ItemIndex i = g_rules.findItem(id);
  if (i == kNoItem) std::printf("missing item %s\n", id);
  return i;
}
static ProcessIndex proc(const char* id) { return g_rules.findProcess(id); }

static void runFor(SurvivalWorld& w, float seconds) {
  for (float t = 0; t < seconds; t += 0.5f) w.tick(0.5f, {});
}

// Stand a little west of a point (metres), on the ground.
static void standNear(SurvivalWorld& w, double x, double z) {
  const std::int64_t cx = std::int64_t(std::floor(x / world::kCellM)) - 3, cz = std::int64_t(std::floor(z / world::kCellM));
  w.player().pos = {(cx + 0.5) * world::kCellM, w.terrain().surfaceY(cx, cz) * kPlateM, (cz + 0.5) * world::kCellM};
}

// Finds a standing feature of the given kind near the player.
static bool findNear(SurvivalWorld& w, const char* defId, world::Feature& out, int radiusChunks = 4) {
  const int def = g_features.find(defId);
  const std::int64_t pcx = floorDiv(std::int64_t(std::floor(w.player().pos.x / world::kCellM)), world::kChunkCells);
  const std::int64_t pcz = floorDiv(std::int64_t(std::floor(w.player().pos.z / world::kCellM)), world::kChunkCells);
  std::vector<world::Feature> fs;
  for (int r = 0; r <= radiusChunks; ++r)
    for (std::int64_t i = -r; i <= r; ++i)
      for (std::int64_t k = -r; k <= r; ++k) {
        if (std::max(std::llabs(i), std::llabs(k)) != r) continue;
        fs.clear();
        w.standingFeatures(pcx + i, pcz + k, fs);
        for (const auto& f : fs)
          if (f.def == def) {
            out = f;
            return true;
          }
      }
  return false;
}

// Places the station in `slot` somewhere flat near the player; returns its id (0 if nowhere fit).
// Places the workstation in the given slot on the nearest spot that takes it, walking the player over to it (the
// ground where a test's wanderings end up need not be flat).
static std::uint32_t placeNearby(SurvivalWorld& w, int slot) {
  if (slot < 0) return 0;
  const DVec3 start = w.player().pos;
  const std::int64_t px = std::int64_t(std::floor(start.x / world::kCellM));
  const std::int64_t pz = std::int64_t(std::floor(start.z / world::kCellM));
  for (int r = 3; r < 40; ++r)
    for (std::int64_t dx = -r; dx <= r; ++dx)
      for (std::int64_t dz = -r; dz <= r; ++dz) {
        if (std::max(std::llabs(dx), std::llabs(dz)) != r) continue;
        const std::int64_t x = px + dx, z = pz + dz;
        const CellPos c{x, w.terrain().surfaceY(x, z), z};
        if (r > 8) standNear(w, (x + 0.5) * world::kCellM, (z + 0.5) * world::kCellM);  // too far to reach from here
        if (w.canPlaceStation(slot, c, 0).ok) {
          const std::size_t before = w.stations().size();
          if (w.placeStation(slot, c, 0).ok && w.stations().size() == before + 1) return w.stations().back().id;
        }
      }
  w.player().pos = start;
  return 0;
}

static int slotOf(SurvivalWorld& w, ItemIndex it) {
  for (int i = 0; i < Inventory::kSlots; ++i)
    if (w.player().inv.slots[std::size_t(i)].item == it) return i;
  return -1;
}

static void testRules() {
  CHECK(g_rules.items().size() > 30);
  CHECK(g_rules.stations().size() == 19);
  // Every catalog brick can be made from wood and from stone; boat parts from wood, by recipes of their own.
  const MaterialIndex wood = g_parts.findMaterial("pb:wood"), stone = g_parts.findMaterial("pb:stone");
  for (PartIndex p = 0; p < g_parts.parts().size(); ++p) {
    CHECK(g_rules.partProcess(p, wood) < g_rules.processes().size());
    if (g_parts.part(p).category == "Boat") CHECK(g_rules.partProcess(p, stone) == g_rules.processes().size());
    else CHECK(g_rules.partProcess(p, stone) < g_rules.processes().size());
  }
  {
    const ProcessDef& sail = g_rules.process(g_rules.partProcess(g_parts.findPart("pb:sail"), wood));
    CHECK(sail.isPart && g_rules.station(sail.station).id == "pb:workbench" && sail.inputs.size() == 3);
    CHECK(sail.inputs[0].item == item("pb:fiber") && sail.inputs[0].count == 18);
    CHECK(sail.outputs.size() == 1 && sail.outputs[0].part == g_parts.findPart("pb:sail"));
  }
  // A 2 x 4 brick is 24 cells: 4 planks of wood.
  const ProcessDef& b = g_rules.process(g_rules.partProcess(g_parts.findPart("pb:brick_2x4"), wood));
  CHECK(b.inputs.size() == 1 && b.inputs[0].item == item("pb:plank") && b.inputs[0].count == 4);
  CHECK(g_rules.station(b.station).id == "pb:workbench");
  // Plastic isn't made in survival yet.
  CHECK(g_rules.partProcess(g_parts.findPart("pb:brick_2x4"), g_parts.findMaterial("pb:abs")) == g_rules.processes().size());
  CHECK(g_rules.digItem(world::Mat::Grass) == item("pb:dirt"));
  CHECK(g_rules.item(item("pb:campfire")).placesStation == g_rules.findStation("pb:campfire"));
  CHECK(g_rules.item(item("pb:dirt")).placesTerrain);
}

static void testInventory() {
  Inventory inv(&g_rules);
  CHECK(inv.add(item("pb:stone"), 120) == 0);
  CHECK(inv.count(item("pb:stone")) == 120);
  CHECK(inv.slots[0].count == 50 && inv.slots[2].count == 20);
  CHECK(!inv.remove(item("pb:stone"), 121));
  CHECK(inv.remove(item("pb:stone"), 70));
  CHECK(inv.count(item("pb:stone")) == 50);
  // Tools don't stack and come with full durability; the best one is chosen.
  inv.add(item("pb:stone_axe"), 2);
  inv.add(item("pb:copper_axe"), 1);
  CHECK(inv.count(item("pb:stone_axe")) == 2);
  const int best = inv.bestTool("axe");
  CHECK(best >= 0 && inv.slots[std::size_t(best)].item == item("pb:copper_axe"));
  CHECK(inv.slots[std::size_t(best)].durability == 200);
  CHECK(!inv.wear(best, 199));
  CHECK(inv.wear(best, 1));
  CHECK(inv.count(item("pb:copper_axe")) == 0);
  // A full pack refuses more.
  Inventory full(&g_rules);
  CHECK(full.add(item("pb:log"), 20 * Inventory::kSlots + 5) == 5);
  CHECK(full.room(item("pb:log")) == 0);
}

static void testNeeds() {
  Needs n;
  Exposure mild;
  mild.airC = 18;
  for (int i = 0; i < 60 * 10; ++i) updateNeeds(n, Difficulty::Normal, mild, 1.0f);  // ten minutes
  CHECK(n.hunger < 95 && n.hunger > 80);
  CHECK(n.thirst < n.hunger);
  CHECK(n.health == 100);
  // Relaxed drains slower than Demanding.
  Needs a, b;
  for (int i = 0; i < 600; ++i) {
    updateNeeds(a, Difficulty::Relaxed, mild, 1.0f);
    updateNeeds(b, Difficulty::Demanding, mild, 1.0f);
  }
  CHECK(a.hunger > b.hunger && a.thirst > b.thirst);
  // Freezing hurts once warmth is gone; a fire saves you.
  Needs cold;
  Exposure arctic;
  arctic.airC = -20;
  for (int i = 0; i < 60 * 5; ++i) updateNeeds(cold, Difficulty::Normal, arctic, 1.0f);
  CHECK(cold.warmth == 0);
  CHECK(cold.health < 100);
  arctic.fireC = 40;
  for (int i = 0; i < 60; ++i) updateNeeds(cold, Difficulty::Normal, arctic, 1.0f);
  CHECK(cold.warmth > 50);
  // Starving to death.
  Needs s;
  s.hunger = 0;
  s.thirst = 0;
  for (int i = 0; i < 60 * 30 && s.alive(); ++i) updateNeeds(s, Difficulty::Normal, mild, 1.0f);
  CHECK(!s.alive());
}

static void testNutrition() {
  // Every food that fills you feeds at least one food group; water only quenches.
  NutrientSet sources{};
  for (const auto& d : g_rules.items()) {
    if (!d.isFood) continue;
    if (d.food.hunger > 0) {
      if (!d.food.nourishes()) std::printf("%s fills you but feeds no food group\n", d.id.c_str());
      CHECK(d.food.nourishes());
    }
    for (int i = 0; i < kNutrients; ++i)
      if (d.food.nutrients[std::size_t(i)] >= 5) sources[std::size_t(i)] += 1;
  }
  // Every group has several real sources, so no one food is the answer.
  for (int i = 0; i < kNutrients; ++i) {
    if (sources[std::size_t(i)] < 3) std::printf("only %d foods give %s\n", int(sources[std::size_t(i)]), nutrientId(Nutrient(i)));
    CHECK(sources[std::size_t(i)] >= 3);
  }
  // No single raw food covers all four groups.
  for (const auto& d : g_rules.items()) {
    if (!d.isFood) continue;
    int groups = 0;
    for (float v : d.food.nutrients) groups += v >= 5 ? 1 : 0;
    CHECK(groups < 4);
  }
  // The new dishes are cooked at a campfire.
  for (const char* id : {"bake_flatbread", "roast_roots", "cook_meat_stew", "cook_root_stew"}) {
    CHECK(proc(id) < g_rules.processes().size());
    if (proc(id) < g_rules.processes().size()) CHECK(g_rules.station(g_rules.process(proc(id)).station).id == "pb:campfire");
  }
  // Names round-trip.
  for (int i = 0; i < kNutrients; ++i) {
    Nutrient n{};
    CHECK(nutrientFromId(nutrientId(Nutrient(i)), n) && n == Nutrient(i));
    CHECK(std::string(nutrientName(Nutrient(i))).size() > 2 && std::string(dietLowTag(Nutrient(i))).size() > 2);
  }
  Nutrient bad{};
  CHECK(!nutrientFromId("vitamins", bad));

  // The diet runs down slowly; harder settings drain it faster.
  Exposure mild;
  mild.airC = 18;
  Needs r, nm, dm;
  for (int i = 0; i < 60 * 20; ++i) {
    updateNeeds(r, Difficulty::Relaxed, mild, 1.0f);
    updateNeeds(nm, Difficulty::Normal, mild, 1.0f);
    updateNeeds(dm, Difficulty::Demanding, mild, 1.0f);
  }
  CHECK(r[Nutrient::Protein] > nm[Nutrient::Protein] && nm[Nutrient::Protein] > dm[Nutrient::Protein]);
  CHECK(nm[Nutrient::Starch] < 70 && nm[Nutrient::Starch] > 40);
  // Work burns it faster.
  Needs idle, busy;
  Exposure working = mild;
  working.working = true;
  for (int i = 0; i < 600; ++i) {
    updateNeeds(idle, Difficulty::Normal, mild, 1.0f);
    updateNeeds(busy, Difficulty::Normal, working, 1.0f);
  }
  CHECK(busy[Nutrient::Fat] < idle[Nutrient::Fat]);

  // Well fed: everything at or above half.
  Needs fed;
  fed.diet = {80, 80, 80, 80};
  DietState ds = dietState(fed);
  CHECK(ds.wellFed && ds.lowCount() == 0 && ds.regen > 1 && ds.stamina > 1 && ds.hunger < 1);
  CHECK(ds.strike == 1 && ds.work == 1 && ds.cold == 1);
  // Each low group has its own cost.
  auto lowOnly = [](Nutrient n) {
    Needs x;
    x.diet = {60, 60, 60, 60};
    x[n] = 10;
    return dietState(x);
  };
  ds = lowOnly(Nutrient::Protein);
  CHECK(!ds.wellFed && ds.lowCount() == 1 && ds.low[0] && ds.strike < 1 && ds.work < 1 && ds.stamina == 1);
  ds = lowOnly(Nutrient::Starch);
  CHECK(ds.stamina < 1 && ds.strike == 1);
  ds = lowOnly(Nutrient::Produce);
  CHECK(ds.regen == 0);
  ds = lowOnly(Nutrient::Fat);
  CHECK(ds.cold > 1);

  // A well-fed player heals; one living on meat alone doesn't (no fruit and greens), and an empty group hurts.
  Needs good, meatOnly, empty;
  good.health = meatOnly.health = 60;
  good.diet = {90, 90, 90, 90};
  meatOnly.diet = {90, 30, 10, 60};
  empty.diet = {90, 90, 0, 90};
  for (int i = 0; i < 120; ++i) {
    updateNeeds(good, Difficulty::Normal, mild, 1.0f);
    updateNeeds(meatOnly, Difficulty::Normal, mild, 1.0f);
    updateNeeds(empty, Difficulty::Normal, mild, 1.0f);
  }
  CHECK(good.health > 60);
  CHECK(meatOnly.health == 60);
  CHECK(empty.health < 100);
  // Relaxed: an empty group stops you healing but never hurts.
  Needs relaxed;
  relaxed.diet = {0, 0, 0, 0};
  for (int i = 0; i < 600; ++i) updateNeeds(relaxed, Difficulty::Relaxed, mild, 1.0f);
  CHECK(relaxed.health == 100);
  // Low fat: you chill faster.
  Needs warmFat, coldFat;
  coldFat.diet = {60, 60, 60, 5};
  warmFat.diet = {60, 60, 60, 60};
  Exposure chilly;
  chilly.airC = 0;
  for (int i = 0; i < 60; ++i) {
    updateNeeds(warmFat, Difficulty::Normal, chilly, 1.0f);
    updateNeeds(coldFat, Difficulty::Normal, chilly, 1.0f);
  }
  CHECK(coldFat.warmth < warmFat.warmth);

  // Variety: each repeat fills less, down to a floor; harder settings tire of food faster.
  CHECK(varietyFactor(0, Difficulty::Normal) == 1.0f);
  CHECK(varietyFactor(1, Difficulty::Normal) < 1.0f && varietyFactor(2, Difficulty::Normal) < varietyFactor(1, Difficulty::Normal));
  CHECK(varietyFactor(100, Difficulty::Normal) == 0.25f);
  CHECK(varietyFactor(2, Difficulty::Relaxed) > varietyFactor(2, Difficulty::Demanding));
  CHECK(mealWeight(2) < mealWeight(32));
  // Fatigue fades away.
  FoodFatigue f{{"pb:berries", 2.0f}, {"pb:nuts", 0.2f}};
  fadeFatigue(f, Difficulty::Normal, 60 * 5);
  CHECK(f.count("pb:nuts") == 0 && f.count("pb:berries") == 1 && f["pb:berries"] < 2.0f);
  fadeFatigue(f, Difficulty::Normal, 60 * 60);
  CHECK(f.empty());
  // However much you binge, it's back to normal within the hour.
  for (int i = 0; i < 40; ++i) addMeal(f, "pb:cooked_meat", 32, Difficulty::Normal);
  CHECK(varietyFactor(f["pb:cooked_meat"], Difficulty::Normal) == 0.25f);
  fadeFatigue(f, Difficulty::Normal, 60 * 60);
  CHECK(f.empty());
}

// Features far out need no ground made (0.16.2): their look comes with them, and only a dig takes one away.
static void testFeatureGround() {
  WorldInfo info;
  info.name = "Ground";
  info.gen.seed = 2024;
  SurvivalWorld w(g_rules, g_features, info);
  w.startNew();
  const DVec3 p = w.player().pos;
  // 2 km away: nothing has made that ground.
  const std::int64_t cx = floorDiv(std::int64_t(std::floor((p.x + 2000) / world::kCellM)), world::kChunkCells);
  const std::int64_t cz = floorDiv(std::int64_t(std::floor(p.z / world::kCellM)), world::kChunkCells);
  std::vector<world::Feature> fs;
  std::int64_t at = cx;
  for (; at < cx + 40 && fs.empty(); ++at) {
    w.standingFeatures(at, cz, fs);
    fs.erase(std::remove_if(fs.begin(), fs.end(), [](const world::Feature& f) { return f.y <= 0; }), fs.end());
  }
  --at;
  CHECK(!fs.empty());
  if (fs.empty()) return;
  CHECK(!w.terrain().cachedChunk(at, cz));  // looked at without being made
  const world::Feature f = fs.front();
  world::Feature g = f;
  w.seasonLook(g);
  CHECK(g.leaves == f.leaves && g.inSeason == f.inSeason);
  CHECK(!w.terrain().cachedChunk(at, cz));
  auto listed = [&] {
    std::vector<world::Feature> now;
    w.standingFeatures(at, cz, now);
    for (const world::Feature& n : now)
      if (n.id == f.id) return true;
    return false;
  };
  const std::int64_t x = std::int64_t(std::floor(f.x / world::kCellM)), z = std::int64_t(std::floor(f.z / world::kCellM));
  const std::int64_t y = std::int64_t(std::floor((f.y - 0.01) / kPlateM));
  CHECK(w.terrain().solid(x, y, z));  // it stands on its column's top cell
  w.terrain().setCell(x, y, z, world::Mat::Air);
  CHECK(!listed());  // dug out from under it
  w.terrain().setCell(x, y, z, world::Mat::Dirt);
  CHECK(listed());  // filled back in
}

static void testPlayThrough() {
  WorldInfo info;
  info.name = "Test";
  info.gen.seed = 2024;
  info.difficulty = Difficulty::Normal;
  SurvivalWorld w(g_rules, g_features, info);
  w.startNew();
  Player& pl = w.player();
  CHECK(pl.pos.y > 0);
  CHECK(std::abs(w.timeOfDay() - 0.30f) < 0.01f);
  CHECK(w.day() == 1);

  // ---- Bare hands: sticks ----
  world::Feature f;
  const bool found = findNear(w, "fallen_branch", f);
  CHECK(found);
  if (found) {
    standNear(w, f.x, f.z);
    float secs = 0;
    CHECK(w.canHarvest(f.id, &secs).ok);
    CHECK(secs > 0 && secs < 5);
    CHECK(w.harvest(f.id).ok);
    CHECK(pl.inv.count(item("pb:stick")) >= 2);
    CHECK(!w.canHarvest(f.id).ok);  // gone until it grows back
    runFor(w, float(2.1 * w.daySeconds()));
    pl.needs = Needs{};
    CHECK(w.canHarvest(f.id).ok);   // regrows after two days
    pl.pos.x += 50;
    CHECK(!w.canHarvest(f.id).ok);  // out of reach
    pl.pos.x -= 50;
  }
  // The rest of the stone-age kit, without walking all over the map.
  pl.inv.add(item("pb:fiber"), 30);
  pl.inv.add(item("pb:stone"), 40);
  pl.inv.add(item("pb:stick"), 20);
  pl.inv.add(item("pb:flint"), 2);

  // ---- Hand crafting ----
  CHECK(!w.canQueue(0, proc("split_planks"), 1).ok);  // needs a workbench
  CHECK(w.queue(0, proc("twist_cordage"), 9).ok);
  CHECK(pl.inv.count(item("pb:fiber")) == 3);        // taken when queued
  runFor(w, 3 * 9 + 1);
  CHECK(pl.inv.count(item("pb:cordage")) == 9);
  CHECK(w.queue(0, proc("make_stone_axe"), 1).ok);
  CHECK(w.queue(0, proc("make_stone_pick"), 1).ok);
  CHECK(w.queue(0, proc("make_stone_hammer"), 1).ok);
  CHECK(w.queue(0, proc("knap_flint_knife"), 1).ok);
  // Cancelling gives the materials back.
  CHECK(w.queue(0, proc("twist_cordage"), 1).ok);
  CHECK(pl.inv.count(item("pb:fiber")) == 0);
  CHECK(!w.canQueue(0, proc("twist_cordage"), 1).ok);  // nothing left to twist
  CHECK(w.cancel(0, pl.handQueue.size() - 1).ok);
  CHECK(pl.inv.count(item("pb:fiber")) == 3);
  runFor(w, 30);
  CHECK(pl.inv.bestTool("axe") >= 0 && pl.inv.bestTool("pick") >= 0 && pl.inv.bestTool("hammer") >= 0 &&
        pl.inv.bestTool("knife") >= 0);

  // ---- Trees need the axe ----
  if (findNear(w, "tree_broadleaf", f) || findNear(w, "tree_conifer", f) || findNear(w, "tree_jungle", f) ||
      findNear(w, "tree_palm", f) || findNear(w, "tree_acacia", f)) {
    standNear(w, f.x, f.z);
    const int axe = pl.inv.bestTool("axe");
    const ItemStack saved = pl.inv.slots[std::size_t(axe)];
    pl.inv.slots[std::size_t(axe)] = {};
    CHECK(!w.canHarvest(f.id).ok);
    pl.inv.slots[std::size_t(axe)] = saved;
    CHECK(w.harvest(f.id).ok);
    CHECK(pl.inv.count(item("pb:log")) >= 2);
    CHECK(pl.inv.slots[std::size_t(axe)].durability < saved.durability);
  } else {
    CHECK(false);  // a tree near spawn
  }
  pl.inv.add(item("pb:log"), 12);

  // ---- Digging ----
  {
    const std::int64_t x = std::int64_t(std::floor(pl.pos.x / world::kCellM)) + 2;
    const std::int64_t z = std::int64_t(std::floor(pl.pos.z / world::kCellM));
    const std::int64_t top = w.terrain().surfaceY(x, z) - 1;
    const CellPos c{x, top, z};
    const world::Mat m = w.terrain().cell(x, top, z);
    const Result can = w.canDig(c);
    if (!can.ok) std::printf("can't dig at the test spot: %s\n", can.message.c_str());
    if (can.ok) {
      const int before = pl.inv.count(g_rules.digItem(m));
      CHECK(w.dig(c).ok);
      CHECK(w.terrain().cell(x, top, z) == world::Mat::Air);
      CHECK(pl.inv.count(g_rules.digItem(m)) == before + 1);
      // Put it back.
      CHECK(w.placeTerrain(c, slotOf(w, g_rules.digItem(m))).ok);
      CHECK(w.terrain().solid(x, top, z));
    }
    // Deep stone needs a pick.
    const CellPos deep{x, top - 30, z};
    for (std::int64_t y = top - 29; y <= top; ++y) w.terrain().setCell(x, y, z, world::Mat::Air);  // a shaft
    const int pick = pl.inv.bestTool("pick");
    const ItemStack saved = pl.inv.slots[std::size_t(pick)];
    pl.inv.slots[std::size_t(pick)] = {};
    const DVec3 up = pl.pos;
    pl.pos = {(x + 0.5) * world::kCellM, (top - 29) * kPlateM, (z + 0.5) * world::kCellM};  // down the shaft
    CHECK(w.terrain().cell(x, top - 30, z) == world::Mat::Stone);
    CHECK(!w.canDig(deep).ok);
    pl.inv.slots[std::size_t(pick)] = saved;
    CHECK(w.canDig(deep).ok);
    pl.pos = up;
  }

  // ---- Workbench and wooden parts ----
  CHECK(w.queue(0, proc("build_workbench"), 1).ok);
  CHECK(w.queue(0, proc("build_campfire"), 1).ok);
  runFor(w, 20);
  const int benchSlot = slotOf(w, item("pb:workbench"));
  CHECK(benchSlot >= 0);
  const std::uint32_t bench = placeNearby(w, benchSlot);
  CHECK(bench != 0);
  if (bench) {
    CHECK(w.queue(bench, proc("split_planks"), 3).ok);
    runFor(w, 16);
    CHECK(w.takeOutput(bench).ok);
    CHECK(pl.inv.count(item("pb:plank")) == 12);
    const PartIndex brick = g_parts.findPart("pb:brick_2x4");
    const MaterialIndex wood = g_parts.findMaterial("pb:wood");
    const ProcessIndex make = g_rules.partProcess(brick, wood);
    CHECK(!w.canQueue(0, make, 1).ok);  // parts are made at the bench, not by hand
    CHECK(w.queue(bench, make, 2).ok);
    runFor(w, 20);
    CHECK(w.takeOutput(bench).ok);
    CHECK(pl.inv.partCount(brick, wood) == 2);
    CHECK(pl.inv.count(item("pb:plank")) == 4);

    // Build on the terrain: snap to the ground's studs a few cells away.
    HeldGroup g;
    g.parts.push_back({0, brick, 0, {0, 0, 0}, {}, 0, wood, 0});
    g.normalize(g_parts);
    const std::int64_t px = std::int64_t(std::floor(pl.pos.x / world::kCellM));
    const std::int64_t pz = std::int64_t(std::floor(pl.pos.z / world::kCellM));
    bool built = false;
    std::string why;
    // Somewhere flat enough for a brick within a few metres (the ground is a slope in places).
    for (std::int64_t dx = -10; dx <= 10 && !built; ++dx)
    for (std::int64_t dz = -10; dz <= 10 && !built; ++dz) {
      if (std::max(std::llabs(dx), std::llabs(dz)) < 4) continue;
      const std::int64_t x = px + dx, zz = pz + dz;
      RayHit hit;
      hit.part = kGround;
      hit.face = Dir::PosY;
      const std::int64_t y = w.terrain().surfaceY(x, zz);
      hit.point = {double(x * 10 + 5), double(y * 4), double(zz * 10 + 5)};
      const PlacementTry t = findPlacement(w.scene(), g, hit, {});
      if (!t.valid) continue;
      PartInstance p = placedParts(g, t.offset)[0];
      p.material = wood;
      const Result r = w.placePart(p);
      built = r.ok;
      why = r.message;
    }
    if (!built) std::printf("couldn't build: %s\n", why.c_str());
    CHECK(built);
    CHECK(w.scene().partCount() == 1);
    CHECK(pl.inv.partCount(brick, wood) == 1);
    if (built) {
      // You can't dig out the ground a part stands on; dismantling gives the part back.
      const PartInstance p = w.scene().parts().front();
      const TickBox b = w.scene().worldBounds(p);
      const CellPos under{floorDiv(b.min.x, 10), floorDiv(b.min.y, 4) - 1, floorDiv(b.min.z, 10)};
      CHECK(!w.canDig(under).ok);
      CHECK(w.dismantle(p.id).ok);
      CHECK(pl.inv.partCount(brick, wood) == 2);
      CHECK(w.scene().partCount() == 0);
    }
    // A station with work queued can't be picked up.
    CHECK(w.queue(bench, proc("split_planks"), 1).ok);
    CHECK(!w.pickUpStation(bench).ok);
    runFor(w, 6);
    w.takeOutput(bench);
  }

  // ---- Fire: fuel, light, charcoal, warmth ----
  const std::uint32_t fire = placeNearby(w, slotOf(w, item("pb:campfire")));
  CHECK(fire != 0);
  if (fire) {
    CHECK(!w.setLit(fire, true).ok);  // no fuel
    CHECK(w.queue(fire, proc("burn_charcoal"), 2).ok);
    runFor(w, 40);
    CHECK(w.station(fire)->output.empty());  // not lit: nothing happens
    CHECK(w.addFuel(fire, slotOf(w, item("pb:log")), 3).ok);
    CHECK(w.setLit(fire, true).ok);
    CHECK(w.fireWarmth(w.stationCenter(*w.station(fire))) > 10);
    runFor(w, 61);
    CHECK(w.takeOutput(fire).ok);
    CHECK(pl.inv.count(item("pb:charcoal")) == 6);
    // Fuel burns down and the fire goes out by itself.
    runFor(w, 3 * 90);
    CHECK(!w.station(fire)->lit);
  }

  // ---- Metal: stoneworking bench, furnace, casting ----
  pl.inv.add(item("pb:clay"), 20);
  pl.inv.add(item("pb:stone"), 30);
  pl.inv.add(item("pb:copper_ore"), 12);
  pl.inv.add(item("pb:tin_ore"), 2);
  pl.inv.add(item("pb:charcoal"), 10);
  pl.needs = Needs{};
  if (bench) {
    CHECK(w.queue(bench, proc("build_stoneworking_bench"), 1).ok);
    runFor(w, 16);
    w.takeOutput(bench);
  }
  const std::uint32_t mason = placeNearby(w, slotOf(w, item("pb:stoneworking_bench")));
  CHECK(mason != 0);
  if (mason) {
    CHECK(w.queue(mason, proc("build_furnace"), 1).ok);
    CHECK(w.queue(mason, proc("build_casting_station"), 1).ok);
    runFor(w, 41);
    CHECK(w.takeOutput(mason).ok);
  }
  const std::uint32_t furnace = placeNearby(w, slotOf(w, item("pb:furnace")));
  CHECK(furnace != 0);
  if (furnace) {
    CHECK(w.queue(furnace, proc("smelt_copper"), 5).ok);
    CHECK(w.queue(furnace, proc("smelt_tin"), 1).ok);
    CHECK(w.addFuel(furnace, slotOf(w, item("pb:charcoal")), 2).ok);
    CHECK(w.setLit(furnace, true).ok);
    runFor(w, 181);
    CHECK(w.takeOutput(furnace).ok);
    CHECK(pl.inv.count(item("pb:copper_ingot")) == 5);
    CHECK(pl.inv.count(item("pb:tin_ingot")) == 1);
    CHECK(w.queue(furnace, proc("alloy_bronze"), 1).ok);
    w.addFuel(furnace, slotOf(w, item("pb:charcoal")), 1);
    w.setLit(furnace, true);
    runFor(w, 41);
    w.takeOutput(furnace);
    CHECK(pl.inv.count(item("pb:bronze_ingot")) == 5);
    CHECK(pl.inv.count(item("pb:copper_ingot")) == 1);
  }
  // The casting station only works next to a lit furnace: stand by the furnace so it lands within reach of it.
  if (const Station* fs = w.station(furnace))
    standNear(w, (fs->cell.x + 0.5) * world::kCellM, (fs->cell.z + 0.5) * world::kCellM);
  const std::uint32_t cast = placeNearby(w, slotOf(w, item("pb:casting_station")));
  CHECK(cast != 0);
  if (cast && furnace) {
    CHECK(w.queue(cast, proc("cast_bronze_pick"), 1).ok);
    const DVec3 a = w.stationCenter(*w.station(cast)), b = w.stationCenter(*w.station(furnace));
    const bool close = std::hypot(a.x - b.x, a.z - b.z) <= 4 && std::abs(a.y - b.y) < 2;
    w.addFuel(furnace, slotOf(w, item("pb:charcoal")), 2);
    w.setLit(furnace, false);
    std::string why;
    CHECK(!w.stationWorking(*w.station(cast), &why));
    CHECK(why.find("Furnace") != std::string::npos);
    w.setLit(furnace, true);
    std::printf("casting station %s the furnace\n", close ? "is next to" : "is not next to");
    if (close) {
      CHECK(w.stationWorking(*w.station(cast)));
      runFor(w, 16);
      w.takeOutput(cast);
      CHECK(pl.inv.count(item("pb:bronze_pick")) == 1);
    }
  }

  // ---- Eating, needs over time, death ----
  pl.inv.add(item("pb:berries"), 5);
  pl.needs.hunger = 50;
  CHECK(w.consume(slotOf(w, item("pb:berries"))).ok);
  CHECK(pl.needs.hunger == 56);
  CHECK(!w.consume(slotOf(w, item("pb:stone"))).ok);
  pl.needs.hunger = 0;
  pl.needs.thirst = 0;
  runFor(w, 60 * 15);
  CHECK(pl.dead);
  const int logs = pl.inv.count(item("pb:log"));
  w.respawn();
  CHECK(!pl.dead && pl.needs.health == 100);
  CHECK(pl.inv.count(item("pb:log")) == logs);  // Normal keeps your pack

  // ---- Eating the same food again fills less; a varied diet keeps you well ----
  {
    pl.inv.add(item("pb:cooked_meat"), 6);
    pl.fatigue.clear();
    std::vector<float> gains;
    for (int i = 0; i < 5; ++i) {
      pl.needs.hunger = 10;
      const Result r = w.consume(slotOf(w, item("pb:cooked_meat")));
      CHECK(r.ok);
      gains.push_back(pl.needs.hunger - 10);
      if (i == 4) CHECK(r.message.find("sick of") != std::string::npos || r.message.find("%") != std::string::npos);
    }
    CHECK(gains[0] == 32);
    for (std::size_t i = 1; i < gains.size(); ++i) CHECK(gains[i] <= gains[i - 1]);
    CHECK(gains[1] < gains[0] && gains[2] < gains[1] && gains[4] >= 32 * 0.25f - 0.01f);
    CHECK(w.variety(item("pb:cooked_meat")) < 0.5f);
    // Something else is still a full meal.
    pl.inv.add(item("pb:flatbread"), 1);
    CHECK(w.variety(item("pb:flatbread")) == 1.0f);
    pl.needs.hunger = 10;
    CHECK(w.consume(slotOf(w, item("pb:flatbread"))).ok);
    CHECK(pl.needs.hunger == 28);
    // Full of food, but short of greens: you can still eat them.
    pl.inv.add(item("pb:wild_greens"), 1);
    pl.needs.hunger = 100;
    pl.needs[Nutrient::Produce] = 20;
    CHECK(w.consume(slotOf(w, item("pb:wild_greens"))).ok);
    CHECK(pl.needs[Nutrient::Produce] == 32);
    pl.inv.add(item("pb:berries"), 1);
    pl.needs[Nutrient::Produce] = 100;
    pl.needs[Nutrient::Starch] = 100;
    pl.needs.thirst = 100;
    CHECK(!w.consume(slotOf(w, item("pb:berries"))).ok);  // nothing it gives is wanted: full
    // A stew feeds every group and gives the pot back.
    pl.inv.add(item("pb:meat_stew"), 1);
    const int pots = pl.inv.count(item("pb:fired_pot"));
    pl.needs.hunger = 20;
    pl.needs.diet = {20, 20, 20, 20};
    CHECK(w.consume(slotOf(w, item("pb:meat_stew"))).ok);
    for (float v : pl.needs.diet) CHECK(v > 20);
    CHECK(pl.inv.count(item("pb:fired_pot")) == pots + 1);
    // The fatigue fades with time.
    const float tired = w.variety(item("pb:cooked_meat"));
    runFor(w, 60 * 20);
    CHECK(!pl.dead && w.variety(item("pb:cooked_meat")) > tired);
    // Weak from too little protein: blows and work are slower.
    pl.needs = Needs{};
    pl.needs[Nutrient::Protein] = 5;
    CHECK(dietState(pl.needs).work < 1);
    pl.needs = Needs{};
    // Something to save: a little fatigue and a lean diet.
    pl.fatigue["pb:berries"] = 1.5f;
    pl.needs.diet = {41, 32, 23, 14};
  }

  // ---- Save and load ----
  // Something built, so the build file has content.
  {
    const PartIndex plate = g_parts.findPart("pb:plate_2x4");
    const MaterialIndex stone = g_parts.findMaterial("pb:stone");
    pl.inv.addPart(plate, stone, 3);
    HeldGroup g;
    g.parts.push_back({0, plate, 0, {0, 0, 0}, {}, 0, stone, 0});
    g.normalize(g_parts);
    const std::int64_t x = std::int64_t(std::floor(pl.pos.x / world::kCellM)) + 5;
    const std::int64_t z = std::int64_t(std::floor(pl.pos.z / world::kCellM));
    for (std::int64_t dz = -6; dz <= 6 && w.scene().partCount() == 0; ++dz) {
      RayHit hit;
      hit.part = kGround;
      hit.face = Dir::PosY;
      hit.point = {double(x * 10 + 5), double(w.terrain().surfaceY(x, z + dz) * 4), double((z + dz) * 10 + 5)};
      const PlacementTry t = findPlacement(w.scene(), g, hit, {});
      if (t.valid) {
        PartInstance p = placedParts(g, t.offset)[0];
        p.material = stone;
        w.placePart(p);
      }
    }
    CHECK(w.scene().partCount() == 1);
  }
  const std::string dir = "build/test_world";
  std::filesystem::remove_all(dir);
  std::string errors;
  CHECK(w.save(dir, errors));
  if (!errors.empty()) std::printf("save: %s\n", errors.c_str());
  WorldInfo info2;
  double t2 = 0;
  CHECK(SurvivalWorld::readInfo(dir, info2, &t2, errors));
  CHECK(info2.name == "Test" && info2.gen.seed == 2024 && info2.difficulty == Difficulty::Normal);
  CHECK(std::abs(t2 - w.time()) < 1e-6);
  SurvivalWorld w2(g_rules, g_features, info2);
  errors.clear();
  CHECK(w2.load(dir, errors));
  if (!errors.empty()) std::printf("load: %s\n", errors.c_str());
  CHECK(w2.stations().size() == w.stations().size());
  for (std::size_t i = 0; i < w.stations().size() && i < w2.stations().size(); ++i) {
    CHECK(w2.stations()[i].id == w.stations()[i].id && w2.stations()[i].def == w.stations()[i].def);
    CHECK(w2.stations()[i].cell == w.stations()[i].cell);
    CHECK(w2.stations()[i].queue.size() == w.stations()[i].queue.size());
    CHECK(w2.stations()[i].lit == w.stations()[i].lit);
  }
  for (int i = 0; i < Inventory::kSlots; ++i) {
    CHECK(w2.player().inv.slots[std::size_t(i)].item == pl.inv.slots[std::size_t(i)].item);
    CHECK(w2.player().inv.slots[std::size_t(i)].count == pl.inv.slots[std::size_t(i)].count);
  }
  CHECK(w2.player().inv.parts == pl.inv.parts);
  for (int i = 0; i < kNutrients; ++i) CHECK(std::abs(w2.player().needs.diet[std::size_t(i)] - pl.needs.diet[std::size_t(i)]) < 1e-3f);
  CHECK(w2.player().fatigue.count("pb:berries") == 1 && std::abs(w2.player().fatigue.at("pb:berries") - pl.fatigue.at("pb:berries")) < 1e-3f);
  CHECK(w2.scene().partCount() == 1);
  CHECK(w2.scene().stateHash() == w.scene().stateHash());
  CHECK(std::abs(w2.player().pos.x - pl.pos.x) < 1e-9);
  CHECK(w2.terrain().edits().size() == w.terrain().edits().size());
  // Saving again gives the same bytes.
  CHECK(w2.save(dir + "_2", errors));
  auto slurp = [](const std::string& p) {
    std::FILE* fp = std::fopen(p.c_str(), "rb");
    std::string s;
    if (!fp) return s;
    char buf[4096];
    std::size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, fp)) > 0) s.append(buf, n);
    std::fclose(fp);
    return s;
  };
  CHECK(!slurp(dir + "/terrain.json").empty());
  CHECK(slurp(dir + "/terrain.json") == slurp(dir + "_2/terrain.json"));
  CHECK(slurp(dir + "/build.pbb") == slurp(dir + "_2/build.pbb"));
  CHECK(slurp(dir + "/world.json") == slurp(dir + "_2/world.json"));
  std::filesystem::remove_all(dir);
  std::filesystem::remove_all(dir + "_2");
}

static void testDemandingDeath() {
  WorldInfo info;
  info.gen.seed = 5;
  info.difficulty = Difficulty::Demanding;
  SurvivalWorld w(g_rules, g_features, info);
  w.startNew();
  w.player().inv.add(item("pb:log"), 5);
  w.player().needs.health = 0.5f;
  w.player().needs.hunger = 0;
  runFor(w, 30);
  CHECK(w.player().dead);
  w.respawn();
  CHECK(w.player().inv.count(item("pb:log")) == 0);  // Demanding: you lose your pack
}

static void tickFine(SurvivalWorld& w, float seconds, Activity a = {}) {
  for (float t = 0; t < seconds; t += 0.05f) w.tick(0.05f, a);
}

static DVec3 eyeOf(const SurvivalWorld& w) { return {w.player().pos.x, w.player().pos.y + 1.62, w.player().pos.z}; }

static DVec3 aimAt(const SurvivalWorld& w, std::uint32_t id) {
  const DVec3 e = eyeOf(w), c = w.life()->center(*w.life()->find(id));
  const double l = std::sqrt((c.x - e.x) * (c.x - e.x) + (c.y - e.y) * (c.y - e.y) + (c.z - e.z) * (c.z - e.z));
  return {(c.x - e.x) / l, (c.y - e.y) / l, (c.z - e.z) / l};
}

// Puts an animal a few metres in front of the player (+z), on the ground.
static std::uint32_t placeAnimal(SurvivalWorld& w, const char* species, double ahead) {
  const DVec3& p = w.player().pos;
  const double x = p.x, z = p.z + ahead;
  const double y = double(w.terrain().surfaceY(std::int64_t(std::floor(x / world::kCellM)), std::int64_t(std::floor(z / world::kCellM)))) * kPlateM;
  return w.life()->spawn(g_species.find(species), {x, y, z});
}

static void clearAnimals(SurvivalWorld& w) {
  w.life()->autoSpawn = false;
  w.safeRadius = 0;  // these tests want enemies right at the spawn
  std::vector<std::uint32_t> ids;
  for (const auto& c : w.life()->creatures()) ids.push_back(c.id);
  for (auto id : ids) w.life()->remove(id);
}

static void testWildlife() {
  // Every item an animal leaves exists.
  for (const auto& d : g_species.defs())
    for (const auto& dr : d.drops) CHECK(g_rules.findItem(dr.item) != kNoItem);
  CHECK(g_rules.weapon(item("pb:flint_spear")).damage > g_rules.weapon(item("pb:flint_knife")).damage);
  CHECK(g_rules.weapon(item("pb:flint_spear")).reach > g_rules.weapon(kNoItem).reach);
  CHECK(g_rules.weapon(item("pb:bronze_spear")).damage > g_rules.weapon(item("pb:flint_spear")).damage);

  WorldInfo info;
  info.gen.seed = 2024;
  info.gen.generatorVersion = 3;  // animals placed a few metres ahead need open ground: a known start (0.15.0 worlds)
  SurvivalWorld w(g_rules, g_features, info, &g_species);
  w.startNew();
  CHECK(w.life() != nullptr);
  // Animals come out around you, on dry ground.
  tickFine(w, 2.0f);
  CHECK(w.life()->creatures().size() > 3);
  for (const auto& c : w.life()->creatures()) {
    const life::SpeciesDef& sd = g_species.def(c.species);
    if (sd.flies() || sd.has(life::kSwim)) continue;  // birds take to the air and the water (checked in life_tests)
    const std::int64_t x = std::int64_t(std::floor(c.pos.x / world::kCellM)), z = std::int64_t(std::floor(c.pos.z / world::kCellM));
    CHECK(std::abs(c.pos.y - w.terrain().surfaceY(x, z) * kPlateM) < 0.7);
    CHECK(!w.terrain().water(x, w.terrain().surfaceY(x, z), z));
  }

  // ---- Hunting: a spear into a sleeping deer ----
  clearAnimals(w);
  Player& pl = w.player();
  pl.inv.clear();
  pl.inv.add(item("pb:flint_spear"), 1);
  pl.hotbar = slotOf(w, item("pb:flint_spear"));
  const std::uint32_t deer = placeAnimal(w, "pb:deer", 2.6);
  w.life()->findMut(deer)->mode = life::Mode::Sleep;
  w.life()->findMut(deer)->hold = 100;
  CHECK(w.canStrike(deer, eyeOf(w), aimAt(w, deer)).ok);
  CHECK(!w.canStrike(deer, eyeOf(w), {0, 0, -1}).ok);  // looking the other way
  const Result r = w.strike(deer, eyeOf(w), aimAt(w, deer));
  CHECK(r.ok && r.message.find("killed the deer") != std::string::npos);
  CHECK(!w.life()->find(deer)->alive());
  CHECK(pl.inv.slots[std::size_t(pl.hotbar)].durability > 0);  // the spear wore a little
  bool hitEvent = false;
  for (const auto& h : w.takeHits()) hitEvent |= h.victim == deer && h.killed;
  CHECK(hitEvent);
  // Butchering needs a knife.
  CHECK(!w.canButcher(deer).ok && w.canButcher(deer).message.find("knife") != std::string::npos);
  pl.inv.add(item("pb:flint_knife"), 1);
  float secs = 0;
  CHECK(w.canButcher(deer, &secs).ok && secs > 1);
  CHECK(w.butcher(deer).ok);
  CHECK(w.life()->find(deer) == nullptr);
  CHECK(pl.inv.count(item("pb:raw_meat")) >= 3);
  CHECK(pl.inv.count(item("pb:hide")) >= 1);
  CHECK(pl.inv.count(item("pb:bone")) >= 1);
  CHECK(w.life()->depletion(life::Ecosystem::regionAt(pl.pos.x, pl.pos.z + 2.6), g_species.find("pb:deer"), w.time(),
                            w.daySeconds()) == 1);

  // Raw meat makes you ill; cooked meat is a good meal.
  pl.needs.health = 50;
  pl.needs.hunger = 20;
  const Result ate = w.consume(slotOf(w, item("pb:raw_meat")));
  CHECK(ate.ok && ate.message.find("queasy") != std::string::npos);
  CHECK(pl.needs.health < 50);
  pl.inv.add(item("pb:campfire"), 1);
  pl.inv.add(item("pb:log"), 2);
  const std::uint32_t fire = placeNearby(w, slotOf(w, item("pb:campfire")));
  CHECK(fire != 0);
  CHECK(w.addFuel(fire, slotOf(w, item("pb:log")), 2).ok);
  CHECK(w.setLit(fire, true).ok);
  CHECK(w.queue(fire, proc("roast_meat"), 2).ok);
  runFor(w, 25);
  CHECK(w.takeOutput(fire).ok);
  CHECK(pl.inv.count(item("pb:cooked_meat")) == 2);
  const float hungerBefore = pl.needs.hunger;
  CHECK(w.consume(slotOf(w, item("pb:cooked_meat"))).ok);
  CHECK(pl.needs.hunger > hungerBefore + 25);

  // ---- A bear: walk up to it and it hurts ----
  pl.needs = Needs{};
  w.takeHits();
  const std::uint32_t bear = placeAnimal(w, "pb:bear", 3.5);
  tickFine(w, 6.0f);
  CHECK(pl.needs.health < 85);
  float normalHit = 0;
  for (const auto& h : w.takeHits())
    if (h.victim == life::kPlayer && h.attacker == bear) normalHit = h.damage;
  CHECK(normalHit > 20);
  // Keep standing there and it kills you.
  tickFine(w, 20.0f);
  CHECK(pl.dead);
  CHECK(pl.killedBy == "Bear");
  w.respawn();
  CHECK(!pl.dead && pl.killedBy.empty());

  // ---- Relaxed: animals bite softly ----
  {
    WorldInfo ri = info;
    ri.difficulty = Difficulty::Relaxed;
    SurvivalWorld rw(g_rules, g_features, ri, &g_species);
    rw.startNew();
    clearAnimals(rw);
    const std::uint32_t b2 = placeAnimal(rw, "pb:bear", 3.5);
    tickFine(rw, 6.0f);
    float relaxedHit = 0;
    for (const auto& h : rw.takeHits())
      if (h.victim == life::kPlayer && h.attacker == b2) relaxedHit = h.damage;
    CHECK(relaxedHit > 0 && relaxedHit < 18);
  }

  // ---- Venom keeps hurting after the sting ----
  {
    SurvivalWorld vw(g_rules, g_features, info, &g_species);
    vw.startNew();
    clearAnimals(vw);
    const std::uint32_t sc = placeAnimal(vw, "pb:giant_scorpion", 3.0);
    vw.setTime(vw.daySeconds() * (vw.day() - 1 + 1.0));  // midnight: scorpions are out
    float poisoned = 0;
    for (int i = 0; i < 200 && poisoned <= 0; ++i) {
      vw.tick(0.05f, {});
      poisoned = vw.player().poison;
    }
    CHECK(poisoned > 0);
    vw.life()->remove(sc);
    const float h0 = vw.player().needs.health;
    tickFine(vw, 2.0f);
    CHECK(vw.player().needs.health < h0 - 1);
  }

  // ---- Kills are saved with the world ----
  const std::string dir = "build/test_world_life";
  std::filesystem::remove_all(dir);
  std::string errors;
  CHECK(w.save(dir, errors));
  WorldInfo info2;
  double t2 = 0;
  CHECK(SurvivalWorld::readInfo(dir, info2, &t2, errors));
  SurvivalWorld w2(g_rules, g_features, info2, &g_species);
  CHECK(w2.load(dir, errors));
  if (!errors.empty()) std::printf("load: %s\n", errors.c_str());
  CHECK(w2.life()->depletion(life::Ecosystem::regionAt(w.player().spawn.x, w.player().spawn.z + 2.6),
                             g_species.find("pb:deer"), w2.time(), w2.daySeconds()) == 1);
}


static void testTamingInWorld() {
  // Every food an animal can be tamed with exists.
  for (const auto& d : g_species.defs())
    for (const auto& f : d.tameFoods) CHECK(g_rules.findItem(f) != kNoItem && g_rules.item(g_rules.findItem(f)).isFood);

  WorldInfo info;
  info.gen.seed = 2024;
  SurvivalWorld w(g_rules, g_features, info, &g_species);
  w.startNew();
  clearAnimals(w);
  Player& pl = w.player();
  pl.inv.clear();
  CHECK(!w.callPets().ok);
  const std::uint32_t rabbit = placeAnimal(w, "pb:rabbit", 2.4);
  // Nothing in hand, or the wrong food: no feeding (the right mouse button eats it yourself instead).
  CHECK(!w.canFeed(rabbit).ok);
  pl.inv.add(item("pb:raw_meat"), 1);
  pl.hotbar = slotOf(w, item("pb:raw_meat"));
  CHECK(!w.canFeed(rabbit).ok && w.canFeed(rabbit).message.find("doesn't eat") != std::string::npos);
  pl.inv.add(item("pb:berries"), 5);
  pl.hotbar = slotOf(w, item("pb:berries"));
  CHECK(w.canFeed(rabbit).ok);
  Result r;
  int used = 0;
  do {
    r = w.feed(rabbit);
    ++used;
  } while (r.ok && !w.isPet(rabbit) && used < 5);
  CHECK(w.isPet(rabbit));
  CHECK(r.message.find("tame") != std::string::npos);
  CHECK(pl.inv.count(item("pb:berries")) == 5 - used);
  // You can't strike your own animal.
  const Result s = w.canStrike(rabbit, eyeOf(w), aimAt(w, rabbit));
  CHECK(!s.ok && s.message.find("your rabbit") != std::string::npos);
  CHECK(w.renamePet(rabbit, "Clover").ok);
  CHECK(w.setPetStay(rabbit, true).ok && w.life()->find(rabbit)->stay);
  CHECK(w.callPets().ok && !w.life()->find(rabbit)->stay);
  // It follows you about the world.
  tickFine(w, 1.0f);
  CHECK(w.life()->find(rabbit) != nullptr);

  // Saved with the world.
  const std::string dir = "build/test_world_pets";
  std::filesystem::remove_all(dir);
  std::string errors;
  CHECK(w.save(dir, errors));
  WorldInfo info2;
  double t2 = 0;
  CHECK(SurvivalWorld::readInfo(dir, info2, &t2, errors));
  SurvivalWorld w2(g_rules, g_features, info2, &g_species);
  CHECK(w2.load(dir, errors));
  int pets = 0;
  for (const auto& c : w2.life()->creatures())
    if (c.tame) {
      ++pets;
      CHECK(c.name == "Clover" && c.species == g_species.find("pb:rabbit"));
    }
  CHECK(pets == 1);
  CHECK(w2.releasePet(w2.life()->creatures()[0].id).ok || pets != 1);
  std::filesystem::remove_all(dir);

  // Demanding: wild animals are tougher, and there are more enemies.
  WorldInfo di = info;
  di.difficulty = Difficulty::Demanding;
  SurvivalWorld dw(g_rules, g_features, di, &g_species);
  dw.startNew();
  tickFine(dw, 0.1f);
  CHECK(dw.life()->enemySpawnScale == 2.0f && dw.life()->healthScale == 1.5f);
  const std::uint32_t deer = placeAnimal(dw, "pb:deer", 6);
  CHECK(std::abs(dw.life()->find(deer)->maxHealth - g_species.def(g_species.find("pb:deer")).health * 1.5f) < 0.01f);
  CHECK(w.life()->healthScale == 1.0f);
}

static void testWeapons() {
  // Every weapon kind is known to Rules::weapon, and every ranged weapon has something to shoot.
  std::map<std::string, int> ammoKinds;
  for (const auto& d : g_rules.items())
    if (d.isAmmo) ammoKinds[d.ammo.kind] += 1;
  for (std::size_t i = 0; i < g_rules.items().size(); ++i) {
    const ItemDef& d = g_rules.items()[i];
    if (!d.isTool) continue;
    const WeaponStats ws = g_rules.weapon(ItemIndex(i));
    CHECK(ws.ranged || ws.damage > 3);  // better than a bare fist
    if (ws.ranged) {
      if (!ammoKinds.count(ws.ammo)) std::printf("%s shoots %s, which nothing is\n", d.id.c_str(), ws.ammo.c_str());
      CHECK(ammoKinds.count(ws.ammo) == 1 && ws.draw > 0 && ws.launch > 10);
    }
  }
  // Every weapon and ammo can be made.
  std::map<ItemIndex, int> made;
  for (const auto& pr : g_rules.processes())
    for (const auto& o : pr.outputs) made[o.item] += 1;
  for (const char* id : {"pb:wooden_spear", "pb:copper_spear", "pb:wooden_club", "pb:stone_mace", "pb:copper_mace",
                         "pb:bronze_mace", "pb:copper_sword", "pb:bronze_sword", "pb:bronze_war_axe", "pb:short_bow",
                         "pb:recurve_bow", "pb:sling", "pb:flint_arrow", "pb:bone_arrow", "pb:bronze_arrow"}) {
    if (!made.count(item(id))) std::printf("nothing makes %s\n", id);
    CHECK(made.count(item(id)) == 1);
  }
  // Each kind has its own character.
  const WeaponStats sword = g_rules.weapon(item("pb:bronze_sword")), mace = g_rules.weapon(item("pb:bronze_mace"));
  const WeaponStats spear = g_rules.weapon(item("pb:bronze_spear")), waraxe = g_rules.weapon(item("pb:bronze_war_axe"));
  const WeaponStats club = g_rules.weapon(item("pb:wooden_club")), knife = g_rules.weapon(item("pb:bronze_knife"));
  CHECK(sword.sweep > 0 && sword.stagger == 0 && sword.swing < mace.swing);
  CHECK(mace.stagger > club.stagger && club.stagger > 0 && mace.type == life::DamageType::Blunt);
  CHECK(spear.charge > 1 && spear.reach > sword.reach && spear.type == life::DamageType::Pierce);
  CHECK(waraxe.damage > sword.damage && waraxe.damage > mace.damage && waraxe.stamina > sword.stamina);
  CHECK(knife.swing < sword.swing);
  CHECK(g_rules.weapon(item("pb:copper_sword")).damage < sword.damage);
  CHECK(g_rules.weapon(item("pb:stone_mace")).damage < g_rules.weapon(item("pb:copper_mace")).damage);
  const WeaponStats bow = g_rules.weapon(item("pb:short_bow")), recurve = g_rules.weapon(item("pb:recurve_bow"));
  CHECK(bow.ranged && bow.ammo == "arrow" && recurve.power > bow.power && recurve.launch > bow.launch);
  CHECK(g_rules.weapon(item("pb:sling")).ammo == "shot" && g_rules.item(item("pb:stone")).isAmmo);
  CHECK(!g_rules.weapon(item("pb:stone_axe")).ranged);

  WorldInfo info;
  info.gen.seed = 2024;
  SurvivalWorld w(g_rules, g_features, info, &g_species);
  w.startNew();
  clearAnimals(w);
  Player& pl = w.player();
  pl.inv.clear();
  tickFine(w, 0.1f);

  // ---- The bow ----
  pl.inv.add(item("pb:short_bow"), 1);
  pl.hotbar = slotOf(w, item("pb:short_bow"));
  CHECK(!w.canDraw().ok && w.canDraw().message == "No arrows");
  CHECK(w.ammoSlot() < 0);
  pl.inv.add(item("pb:flint_arrow"), 10);
  pl.inv.add(item("pb:bronze_arrow"), 2);
  CHECK(w.canDraw().ok);
  CHECK(w.ammoSlot() == slotOf(w, item("pb:bronze_arrow")));  // the best arrows first
  // A twitch of the string isn't a shot.
  CHECK(w.drawWeapon(0.05f).ok);
  CHECK(w.drawFraction() > 0 && w.drawFraction() < 0.2f);
  CHECK(!w.loose(eyeOf(w), {0, 0, 1}).ok);
  CHECK(pl.inv.count(item("pb:bronze_arrow")) == 2 && pl.draw < 0);
  // Full draw at a deer.
  const std::uint32_t deer = placeAnimal(w, "pb:deer", 9);
  tickFine(w, 0.1f);
  const float deerHealth = w.life()->find(deer)->health;
  for (int i = 0; i < 20; ++i) CHECK(w.drawWeapon(0.05f).ok);
  CHECK(w.drawFraction() == 1.0f);
  CHECK(w.loose(eyeOf(w), aimAt(w, deer)).ok);
  CHECK(pl.inv.count(item("pb:bronze_arrow")) == 1);
  CHECK(w.projectiles().size() == 1 && !w.projectiles()[0].landed);
  tickFine(w, 1.0f);
  CHECK(w.life()->find(deer)->health < deerHealth);
  CHECK(w.projectiles().empty() || w.projectiles()[0].landed);
  // A full draw hits harder than a half one.
  {
    SurvivalWorld a(g_rules, g_features, info, &g_species), b(g_rules, g_features, info, &g_species);
    for (SurvivalWorld* x : {&a, &b}) {
      x->startNew();
      x->player().inv.clear();
      x->player().inv.add(item("pb:short_bow"), 1);
      x->player().inv.add(item("pb:flint_arrow"), 1);
      x->player().hotbar = 0;
    }
    a.drawWeapon(0.8f);
    b.drawWeapon(0.4f);
    a.loose(eyeOf(a), {0, 0.2, 1});
    b.loose(eyeOf(b), {0, 0.2, 1});
    CHECK(a.projectiles().size() == 1 && b.projectiles().size() == 1);
    if (a.projectiles().size() == 1 && b.projectiles().size() == 1) {
      CHECK(a.projectiles()[0].damage > b.projectiles()[0].damage);
      CHECK(a.projectiles()[0].vel.z > b.projectiles()[0].vel.z);
    }
  }
  // Arrows shot into the ground: some can be picked up again by walking over them.
  w.life()->remove(deer);
  w.player().inv.remove(item("pb:bronze_arrow"), pl.inv.count(item("pb:bronze_arrow")));
  for (int i = 0; i < 6; ++i) {
    for (int k = 0; k < 20; ++k) w.drawWeapon(0.05f);
    CHECK(w.loose(eyeOf(w), {0.1 * (i - 3), -0.5, 0.86}).ok);
    tickFine(w, 0.4f);
  }
  CHECK(pl.inv.count(item("pb:flint_arrow")) == 4);
  int whole = 0;
  DVec3 spot;
  for (const Projectile& p : w.projectiles())
    if (p.landed && p.keep) {
      ++whole;
      spot = p.pos;
    }
  CHECK(whole >= 1);
  if (whole >= 1) {
    pl.pos = {spot.x, pl.pos.y, spot.z - 0.5};
    tickFine(w, 0.2f);
    CHECK(pl.inv.count(item("pb:flint_arrow")) >= 5);
  }
  tickFine(w, 5.0f);
  for (const Projectile& p : w.projectiles()) CHECK(p.landed && p.keep);  // broken ones are gone
  // Put the bow away mid-draw: the draw is dropped.
  w.drawWeapon(0.3f);
  pl.hotbar = (pl.hotbar + 1) % 9;
  tickFine(w, 0.1f);
  CHECK(pl.draw < 0 && w.drawFraction() == 0);

  // ---- A sling stone stuns ----
  pl.inv.clear();
  pl.inv.add(item("pb:sling"), 1);
  pl.inv.add(item("pb:stone"), 5);
  pl.hotbar = 0;
  const std::uint32_t boar = placeAnimal(w, "pb:boar", 6);
  tickFine(w, 0.1f);
  for (int k = 0; k < 12; ++k) w.drawWeapon(0.05f);
  CHECK(w.loose(eyeOf(w), aimAt(w, boar)).ok);
  bool stunned = false;
  for (int k = 0; k < 20 && !stunned; ++k) {
    tickFine(w, 0.05f);
    stunned = w.life()->find(boar)->stunned > 0;
  }
  CHECK(stunned);
  CHECK(w.life()->find(boar)->health < w.life()->find(boar)->maxHealth);
  w.life()->remove(boar);

  // ---- Melee ----
  // A mace stuns, and loses the animal the attack it was winding up.
  pl.inv.clear();
  pl.inv.add(item("pb:bronze_mace"), 1);
  pl.hotbar = 0;
  pl.swing = 0;
  const std::uint32_t wolf = placeAnimal(w, "pb:wolf", 2.2);
  w.life()->findMut(wolf)->windup = 0.1f;
  const float stam = pl.needs.stamina;
  CHECK(w.strike(wolf, eyeOf(w), aimAt(w, wolf)).ok);
  CHECK(w.life()->find(wolf)->stunned > 0 && w.life()->find(wolf)->windup < 0);
  CHECK(pl.needs.stamina <= stam - mace.stamina + 0.01f);
  // While stunned it doesn't move.
  const DVec3 at = w.life()->find(wolf)->pos;
  tickFine(w, 0.2f);
  CHECK(std::abs(w.life()->find(wolf)->pos.x - at.x) < 0.05 && std::abs(w.life()->find(wolf)->pos.z - at.z) < 0.05);
  // A bigger animal shakes it off sooner.
  const std::uint32_t bear = placeAnimal(w, "pb:bear", 9);
  w.life()->stagger(bear, 1.0f);
  w.life()->stagger(wolf, 1.0f);
  CHECK(w.life()->find(bear)->stunned < w.life()->find(wolf)->stunned);
  w.life()->remove(bear);
  w.life()->remove(wolf);

  // A sword sweeps: two animals side by side both take it.
  pl.inv.clear();
  pl.inv.add(item("pb:bronze_sword"), 1);
  pl.hotbar = 0;
  pl.swing = 0;
  pl.needs = Needs{};
  const std::uint32_t d1 = placeAnimal(w, "pb:deer", 2.0);
  const std::uint32_t d2 = placeAnimal(w, "pb:deer", 2.0);
  w.life()->findMut(d2)->pos.x += 0.9;
  w.life()->findMut(d1)->pos.x -= 0.4;
  const float h2 = w.life()->find(d2)->health;
  CHECK(w.strike(d1, eyeOf(w), aimAt(w, d1)).ok);
  CHECK(w.life()->find(d2)->health < h2);
  CHECK(w.life()->find(d1)->maxHealth - w.life()->find(d1)->health > h2 - w.life()->find(d2)->health);  // the swept one takes less
  w.life()->remove(d1);
  w.life()->remove(d2);
  // An axe doesn't sweep.
  pl.inv.clear();
  pl.inv.add(item("pb:bronze_axe"), 1);
  pl.swing = 0;
  const std::uint32_t e1 = placeAnimal(w, "pb:deer", 2.0);
  const std::uint32_t e2 = placeAnimal(w, "pb:deer", 2.0);
  w.life()->findMut(e2)->pos.x += 0.9;
  w.life()->findMut(e1)->pos.x -= 0.4;
  CHECK(w.strike(e1, eyeOf(w), aimAt(w, e1)).ok);
  CHECK(w.life()->find(e2)->health == w.life()->find(e2)->maxHealth);
  w.life()->remove(e1);
  w.life()->remove(e2);

  // A set spear: an animal charging at you takes far more.
  float calm = 0, charge = 0;
  for (int k = 0; k < 2; ++k) {
    pl.inv.clear();
    pl.inv.add(item("pb:bronze_spear"), 1);
    pl.swing = 0;
    const std::uint32_t b = placeAnimal(w, "pb:bear", 3.0);
    life::Creature& c = *w.life()->findMut(b);
    if (k == 1) {
      c.mode = life::Mode::Chase;
      c.target = life::kPlayer;
      c.speed = 6;
    }
    const float before = c.health;
    const Result r = w.strike(b, eyeOf(w), aimAt(w, b));
    CHECK(r.ok);
    (k == 0 ? calm : charge) = before - w.life()->find(b)->health;
    if (k == 1) CHECK(r.message.find("ran onto") != std::string::npos);
    w.life()->remove(b);
  }
  CHECK(charge > calm * 1.4f);
}

static void testThrown() {
  // Data: javelins stack and throw themselves; the atlatl throws darts; the slingshot shoots stones.
  const WeaponStats jav = g_rules.weapon(item("pb:flint_javelin")), atl = g_rules.weapon(item("pb:atlatl"));
  const WeaponStats shot = g_rules.weapon(item("pb:slingshot")), sling = g_rules.weapon(item("pb:sling"));
  CHECK(jav.ranged && jav.ammo == "javelin" && g_rules.item(item("pb:flint_javelin")).isAmmo);
  CHECK(atl.ranged && atl.ammo == "dart" && atl.launch > jav.launch);
  CHECK(shot.ranged && shot.ammo == "shot" && shot.draw < sling.draw);
  CHECK(g_rules.item(item("pb:bronze_javelin")).ammo.damage > g_rules.item(item("pb:flint_javelin")).ammo.damage);
  CHECK(g_rules.item(item("pb:flint_dart")).ammo.damage > g_rules.item(item("pb:flint_arrow")).ammo.damage);
  std::map<ItemIndex, int> made;
  for (const auto& pr : g_rules.processes())
    for (const auto& o : pr.outputs) made[o.item] += 1;
  for (const char* id : {"pb:flint_javelin", "pb:bronze_javelin", "pb:atlatl", "pb:flint_dart", "pb:bronze_dart",
                         "pb:slingshot"}) {
    if (!made.count(item(id))) std::printf("nothing makes %s\n", id);
    CHECK(made.count(item(id)) == 1);
  }

  WorldInfo info;
  info.gen.seed = 2024;
  info.name = "Thrown";
  SurvivalWorld w(g_rules, g_features, info, &g_species);
  w.startNew();
  clearAnimals(w);
  Player& pl = w.player();
  pl.inv.clear();
  tickFine(w, 0.1f);

  // ---- Javelins stack in one slot and are thrown from the hand ----
  pl.inv.add(item("pb:flint_javelin"), 5);
  pl.hotbar = slotOf(w, item("pb:flint_javelin"));
  CHECK(pl.inv.slots[std::size_t(pl.hotbar)].count == 5);
  CHECK(w.ammoSlot() == pl.hotbar && w.canDraw().ok);
  const std::uint32_t bear = placeAnimal(w, "pb:bear", 7);
  w.life()->findMut(bear)->mode = life::Mode::Sleep;
  w.life()->findMut(bear)->hold = 1000;
  tickFine(w, 0.1f);
  const float bearHealth = w.life()->find(bear)->health;
  for (int i = 0; i < 4; ++i) {
    for (int k = 0; k < 20; ++k) w.drawWeapon(0.05f);
    w.life()->findMut(bear)->health = bearHealth;  // keep it alive to collect them
    CHECK(w.loose(eyeOf(w), aimAt(w, bear)).ok);
    tickFine(w, 0.6f);
  }
  CHECK(pl.inv.count(item("pb:flint_javelin")) == 1);
  CHECK(pl.inv.slots[std::size_t(pl.hotbar)].durability > 0);  // throwing doesn't wear what's left
  const int stuck = w.lodgedIn(bear);
  CHECK(stuck >= 2 && stuck <= 4);
  // The last one kills it; butchering gets the javelins back.
  w.life()->findMut(bear)->health = 1;
  for (int k = 0; k < 20; ++k) w.drawWeapon(0.05f);
  CHECK(w.loose(eyeOf(w), aimAt(w, bear)).ok);
  tickFine(w, 0.6f);
  CHECK(pl.inv.count(item("pb:flint_javelin")) == 0);
  CHECK(!w.life()->find(bear)->alive());
  const int stuckAll = w.lodgedIn(bear);
  CHECK(stuckAll >= stuck);
  pl.inv.add(item("pb:flint_knife"), 1);
  pl.pos.z += 4.5;
  tickFine(w, 0.1f);
  const Result b = w.butcher(bear);
  CHECK(b.ok && b.message.find("back") != std::string::npos);
  CHECK(pl.inv.count(item("pb:flint_javelin")) == stuckAll);
  CHECK(w.lodgedIn(bear) == 0);
  // A javelin's stack keeps together in the pack.
  if (stuckAll > 1) CHECK(pl.inv.slots[std::size_t(slotOf(w, item("pb:flint_javelin")))].count == stuckAll);

  // ---- Atlatl darts, picked up by aiming at them ----
  pl.inv.clear();
  pl.inv.add(item("pb:atlatl"), 1);
  pl.inv.add(item("pb:flint_dart"), 8);
  pl.hotbar = slotOf(w, item("pb:atlatl"));
  CHECK(w.ammoSlot() == slotOf(w, item("pb:flint_dart")));
  std::uint32_t spent = 0;
  for (int i = 0; i < 8 && !spent; ++i) {
    for (int k = 0; k < 20; ++k) w.drawWeapon(0.05f);
    CHECK(w.loose(eyeOf(w), {0.05 * (i - 4), -0.45, 0.89}).ok);
    tickFine(w, 0.5f);
    for (const Projectile& p : w.projectiles())
      if (p.landed && p.keep && g_rules.item(p.ammo).id == "pb:flint_dart") spent = p.id;
  }
  CHECK(spent != 0);
  if (spent) {
    DVec3 at;
    for (const Projectile& p : w.projectiles())
      if (p.id == spent) at = p.pos;
    const DVec3 e = eyeOf(w);
    const double l = std::sqrt((at.x - e.x) * (at.x - e.x) + (at.y - e.y) * (at.y - e.y) + (at.z - e.z) * (at.z - e.z));
    double t = 0;
    CHECK(w.raycastProjectile(e, {(at.x - e.x) / l, (at.y - e.y) / l, (at.z - e.z) / l}, 6, t) == spent);
    CHECK(w.raycastProjectile(e, {0, 1, 0}, 6, t) == 0);
    const int before = pl.inv.count(item("pb:flint_dart"));
    const Result r = w.pickUp(spent);
    CHECK(r.ok && r.message.find("dart") != std::string::npos);
    CHECK(pl.inv.count(item("pb:flint_dart")) == before + 1);
    CHECK(!w.pickUp(spent).ok);
  }

  // ---- Slingshot ----
  pl.inv.clear();
  pl.inv.add(item("pb:slingshot"), 1);
  pl.inv.add(item("pb:stone"), 3);
  pl.hotbar = 0;
  CHECK(w.canDraw().ok);
  for (int k = 0; k < 8; ++k) w.drawWeapon(0.05f);
  CHECK(w.drawFraction() > 0.99f);  // quick to draw
  CHECK(w.loose(eyeOf(w), {0, 0.1, 1}).ok);
  CHECK(pl.inv.count(item("pb:stone")) == 2);

  // ---- Spent shots lying about are saved ----
  pl.inv.clear();
  pl.inv.add(item("pb:short_bow"), 1);
  pl.inv.add(item("pb:flint_arrow"), 10);
  pl.hotbar = 0;
  for (int i = 0; i < 10; ++i) {
    for (int k = 0; k < 20; ++k) w.drawWeapon(0.05f);
    w.loose(eyeOf(w), {0.1 * (i - 5), -0.5, -0.86});
    tickFine(w, 0.4f);
  }
  int lying = 0;
  for (const Projectile& p : w.projectiles()) lying += p.landed && p.keep;
  CHECK(lying >= 1);
  const std::string dir = "build/test_thrown";
  std::filesystem::remove_all(dir);
  std::string errors;
  CHECK(w.save(dir, errors));
  SurvivalWorld w2(g_rules, g_features, info, &g_species);
  CHECK(w2.load(dir, errors));
  if (!errors.empty()) std::printf("thrown save: %s\n", errors.c_str());
  int lying2 = 0;
  for (const Projectile& p : w2.projectiles()) lying2 += p.landed && p.keep;
  if (lying2 != lying) std::printf("lying %d, after load %d of %zu\n", lying, lying2, w2.projectiles().size());
  CHECK(lying2 == lying);
}

static void testGear() {
  // ---- Iron and steel ----
  CHECK(g_rules.findStation("pb:anvil") != survival::kHand);
  const ProcessIndex bloom = g_rules.findProcess("smelt_iron"), work = g_rules.findProcess("work_bloom"),
                     steel = g_rules.findProcess("make_steel");
  CHECK(bloom < g_rules.processes().size() && work < g_rules.processes().size() && steel < g_rules.processes().size());
  if (work < g_rules.processes().size()) {
    CHECK(g_rules.process(bloom).station == g_rules.findStation("pb:furnace"));
    CHECK(g_rules.process(work).station == g_rules.findStation("pb:anvil"));
    CHECK(g_rules.process(work).tools.size() == 1 && g_rules.process(work).tools[0] == "hammer");
  }
  bool ironOre = false;
  for (const auto& d : g_features.defs())
    for (const auto& dr : d.drops) ironOre |= dr.item == "pb:iron_ore" && d.tier >= 1;
  CHECK(ironOre);
  const WeaponStats bs = g_rules.weapon(item("pb:bronze_sword")), is = g_rules.weapon(item("pb:iron_sword")),
                    ss = g_rules.weapon(item("pb:steel_sword"));
  CHECK(is.damage > bs.damage && ss.damage > is.damage);
  CHECK(g_rules.item(item("pb:steel_pick")).tool.durability > g_rules.item(item("pb:iron_pick")).tool.durability);
  CHECK(g_rules.item(item("pb:iron_pick")).tool.durability > g_rules.item(item("pb:bronze_pick")).tool.durability);

  // ---- Every shield and piece of armour can be made, and they get better from hide to steel ----
  std::map<ItemIndex, int> made;
  for (const auto& pr : g_rules.processes())
    for (const auto& o : pr.outputs) made[o.item] += 1;
  int shields = 0, bodies = 0, helmets = 0;
  for (std::size_t i = 0; i < g_rules.items().size(); ++i) {
    const ItemDef& d = g_rules.items()[i];
    if (!d.wearable()) continue;
    shields += d.isShield;
    bodies += d.isArmor && d.armor.slot == WornSlot::Body;
    helmets += d.isArmor && d.armor.slot == WornSlot::Head;
    if (!made.count(ItemIndex(i))) std::printf("nothing makes %s\n", d.id.c_str());
    CHECK(made.count(ItemIndex(i)) == 1);
    CHECK(d.stack == 1 && d.maxDurability() > 0);
  }
  CHECK(shields == 5 && bodies == 10 && helmets == 6);
  auto A = [](const char* id) { return g_rules.item(item(id)).armor; };
  auto S = [](const char* id) { return g_rules.item(item(id)).shield; };
  CHECK(S("pb:hide_shield").block < S("pb:copper_shield").block && S("pb:copper_shield").block < S("pb:bronze_shield").block);
  CHECK(S("pb:bronze_shield").block < S("pb:iron_shield").block && S("pb:iron_shield").block < S("pb:steel_shield").block);
  const char* line[] = {"pb:hide_coat", "pb:leather_armor", "pb:copper_lamellar", "pb:bronze_lamellar", "pb:bronze_scale",
                        "pb:iron_scale", "pb:steel_plate"};
  for (int i = 1; i < 7; ++i) CHECK(A(line[i]).cut > A(line[i - 1]).cut);
  CHECK(A("pb:iron_mail").cut > A("pb:iron_scale").cut && A("pb:iron_mail").blunt < A("pb:iron_scale").blunt);  // mail
  CHECK(A("pb:iron_plate").weight > A("pb:iron_mail").weight && A("pb:hide_coat").warmth > A("pb:iron_plate").warmth);

  WorldInfo info;
  info.gen.seed = 2024;
  info.gen.generatorVersion = 3;  // animals placed a few metres ahead need open ground: a known start (0.15.0 worlds)
  info.name = "Gear";
  SurvivalWorld w(g_rules, g_features, info, &g_species);
  w.startNew();
  clearAnimals(w);
  Player& pl = w.player();
  pl.inv.clear();
  tickFine(w, 0.1f);

  // ---- Putting it on and taking it off ----
  pl.inv.add(item("pb:steel_plate"), 1);
  pl.inv.add(item("pb:steel_helmet"), 1);
  pl.inv.add(item("pb:hide_coat"), 1);
  pl.inv.add(item("pb:flint_knife"), 1);
  CHECK(!w.putOn(slotOf(w, item("pb:flint_knife"))).ok);
  CHECK(w.protection(life::DamageType::Cut) == 0 && w.load() == 0);
  CHECK(w.putOn(slotOf(w, item("pb:hide_coat"))).ok);
  CHECK(w.worn(WornSlot::Body).item == item("pb:hide_coat") && pl.inv.count(item("pb:hide_coat")) == 0);
  CHECK(w.wornWarmth() > 5);
  CHECK(w.putOn(slotOf(w, item("pb:steel_plate"))).ok);  // swaps: the coat goes back in the pack
  CHECK(w.worn(WornSlot::Body).item == item("pb:steel_plate") && pl.inv.count(item("pb:hide_coat")) == 1);
  CHECK(w.putOn(slotOf(w, item("pb:steel_helmet"))).ok);
  const float body = A("pb:steel_plate").cut, head = A("pb:steel_helmet").cut;
  CHECK(std::abs(w.protection(life::DamageType::Cut) - (1 - (1 - body) * (1 - head))) < 1e-4f);
  CHECK(w.protection(life::DamageType::Claw) == w.protection(life::DamageType::Cut));
  CHECK(w.protection(life::DamageType::Cut) <= SurvivalWorld::kMaxProtection);
  CHECK(w.speedScale() < 0.95f && w.speedScale() >= 0.9f);
  CHECK(w.takeOff(WornSlot::Head).ok && pl.inv.count(item("pb:steel_helmet")) == 1);
  CHECK(!w.takeOff(WornSlot::Head).ok);
  CHECK(w.putOn(slotOf(w, item("pb:steel_helmet"))).ok);

  // ---- Armour takes its share of a bear's claws, and wears ----
  {
    WorldInfo bi = info;
    SurvivalWorld bare(g_rules, g_features, bi, &g_species);
    bare.startNew();
    clearAnimals(bare);
    bare.player().inv.clear();
    const std::uint32_t b1 = placeAnimal(bare, "pb:bear", 3.5);
    const std::uint32_t b2 = placeAnimal(w, "pb:bear", 3.5);
    tickFine(bare, 5.0f);
    tickFine(w, 5.0f);
    float rawHit = 0, armHit = 0, armTook = 0;
    double rawKnock = 0, armKnock = 0;
    for (const auto& h : bare.takeHits())
      if (h.victim == life::kPlayer && h.attacker == b1) {
        rawHit = h.damage;
        rawKnock = std::hypot(h.knock.x, h.knock.z);
      }
    for (const auto& h : w.takeHits())
      if (h.victim == life::kPlayer && h.attacker == b2) {
        armHit = h.damage;
        armTook = h.armour;
        armKnock = std::hypot(h.knock.x, h.knock.z);
      }
    CHECK(rawHit > 20 && armHit > 0);
    CHECK(rawKnock > 3 && armKnock > 3);  // a bear's paw shoves you back, armour or not
    CHECK(armHit < rawHit * 0.5f);
    CHECK(std::abs(armTook / (armHit + armTook) - w.protection(life::DamageType::Claw)) < 0.01f);
    CHECK(w.worn(WornSlot::Body).durability < A("pb:steel_plate").durability);
    CHECK(w.worn(WornSlot::Head).durability < A("pb:steel_helmet").durability);
    w.life()->remove(b2);
  }
  pl.needs = Needs{};

  // ---- A raised shield ----
  pl.inv.add(item("pb:bronze_sword"), 1);
  pl.hotbar = slotOf(w, item("pb:bronze_sword"));
  CHECK(!w.canBlock().ok);  // no shield yet
  pl.inv.add(item("pb:steel_shield"), 1);
  CHECK(w.putOn(slotOf(w, item("pb:steel_shield"))).ok);
  CHECK(w.canBlock().ok);
  const float walk = w.speedScale();
  w.setBlocking(true, {0, 0, 1});  // facing the bear
  CHECK(pl.blocking && w.speedScale() < walk * 0.6f);
  const std::uint32_t b3 = placeAnimal(w, "pb:bear", 3.5);
  CHECK(!w.canStrike(b3, eyeOf(w), aimAt(w, b3)).ok);  // not behind a raised shield
  w.takeHits();
  float blockedHit = -1, rawAgain = 0;
  double blockedKnock = -1;
  bool stunned = false;
  for (int k = 0; k < 120 && blockedHit < 0; ++k) {
    w.setBlocking(true, {0, 0, 1});
    tickFine(w, 0.05f);
    for (const auto& h : w.takeHits())
      if (h.victim == life::kPlayer && h.attacker == b3) {
        CHECK(h.blocked);
        blockedHit = h.damage;
        blockedKnock = std::hypot(h.knock.x, h.knock.z);
        rawAgain = h.damage + h.armour;
        stunned = w.life()->find(b3)->stunned > 0;
      }
  }
  CHECK(blockedHit >= 0 && blockedHit < 3);  // a steel shield and plate: barely a scratch
  CHECK(stunned);                             // shoved back
  CHECK(blockedKnock >= 0 && blockedKnock < 2);  // and you stand your ground
  CHECK(pl.needs.stamina < 100);
  CHECK(w.worn(WornSlot::Shield).durability < S("pb:steel_shield").durability);
  (void)rawAgain;
  // Keep facing it, as a player would: nearly every blow lands on the shield.
  {
    int blocked = 0, all = 0;
    for (int k = 0; k < 300; ++k) {
      const DVec3 to = aimAt(w, b3);
      w.setBlocking(true, to);
      pl.needs.stamina = 100;
      pl.needs.health = 100;
      tickFine(w, 0.05f);
      for (const auto& h : w.takeHits())
        if (h.victim == life::kPlayer) {
          ++all;
          blocked += h.blocked;
          if (!h.blocked) {
            const life::Creature* c = w.life()->find(h.attacker);
            std::printf("unblocked: dir %.2f %.2f, bear at %.2f %.2f, player %.2f %.2f\n", h.dir.x, h.dir.z,
                        c ? c->pos.x : 0, c ? c->pos.z : 0, pl.pos.x, pl.pos.z);
          }
        }
    }
    CHECK(all >= 3 && blocked == all);
  }
  // From behind, the shield doesn't help.
  w.takeHits();
  bool behind = false;
  for (int k = 0; k < 120 && !behind; ++k) {
    w.setBlocking(true, {0, 0, -1});
    pl.needs.stamina = 100;
    tickFine(w, 0.05f);
    for (const auto& h : w.takeHits())
      if (h.victim == life::kPlayer && h.attacker == b3) {
        behind = true;
        CHECK(!h.blocked);
      }
  }
  CHECK(behind);
  // Too tired, it drops.
  pl.needs.stamina = 0;
  w.setBlocking(true, {0, 0, 1});
  CHECK(!pl.blocking && !w.canBlock().ok);
  w.setBlocking(false, {0, 0, 1});
  w.life()->remove(b3);
  // No drawing a bow behind it either.
  pl.needs = Needs{};
  pl.inv.add(item("pb:short_bow"), 1);
  pl.inv.add(item("pb:flint_arrow"), 5);
  pl.hotbar = slotOf(w, item("pb:short_bow"));
  w.setBlocking(true, {0, 0, 1});
  CHECK(!w.canDraw().ok);
  w.setBlocking(false, {0, 0, 1});
  CHECK(w.canDraw().ok);

  // ---- A worn-out shield breaks ----
  pl.worn[std::size_t(WornSlot::Shield)].durability = 0.5f;
  const std::uint32_t b4 = placeAnimal(w, "pb:bear", 3.5);
  bool broke = false;
  for (int k = 0; k < 120 && !broke; ++k) {
    w.setBlocking(true, {0, 0, 1});
    pl.needs.stamina = 100;
    pl.needs.health = 100;
    tickFine(w, 0.05f);
    broke = w.worn(WornSlot::Shield).empty();
  }
  CHECK(broke && !pl.blocking);
  bool told = false;
  for (const auto& n : w.takeNotices()) told |= n.text.find("broke") != std::string::npos;
  CHECK(told);
  w.life()->remove(b4);

  // ---- Warm in the cold: armour adds to how warm you feel ----
  {
    Exposure e;
    e.airC = 0;
    const float bare = feltTemperature(e);
    e.clothingC = 7;
    CHECK(feltTemperature(e) == bare + 7);
    Needs a, b;
    Exposure light, heavy;
    light.sprinting = heavy.sprinting = true;
    heavy.load = 15;
    updateNeeds(a, Difficulty::Normal, light, 1.0f);
    updateNeeds(b, Difficulty::Normal, heavy, 1.0f);
    CHECK(b.stamina < a.stamina);  // heavy armour tires you sooner
  }

  // ---- What you wear is saved ----
  pl.inv.add(item("pb:copper_shield"), 1);
  CHECK(w.putOn(slotOf(w, item("pb:copper_shield"))).ok);
  const float bodyLeft = w.worn(WornSlot::Body).durability;
  const std::string dir = "build/test_gear";
  std::filesystem::remove_all(dir);
  std::string errors;
  CHECK(w.save(dir, errors));
  SurvivalWorld w2(g_rules, g_features, info, &g_species);
  CHECK(w2.load(dir, errors));
  CHECK(w2.worn(WornSlot::Body).item == item("pb:steel_plate"));
  CHECK(std::abs(w2.worn(WornSlot::Body).durability - bodyLeft) < 0.01f);
  CHECK(w2.worn(WornSlot::Head).item == item("pb:steel_helmet"));
  CHECK(w2.worn(WornSlot::Shield).item == item("pb:copper_shield"));
}

static void testSafeSpawn() {
  WorldInfo info;
  info.gen.seed = 7;  // savannah: lions about
  info.gen.generatorVersion = 3;  // a known start with lions about (0.15.0 worlds)
  SurvivalWorld w(g_rules, g_features, info, &g_species);
  w.startNew();
  CHECK(w.safeRadius == SurvivalWorld::kSafeRadius);
  // Walk round the spawn so the regions round it fill: no enemy starts inside the safe area.
  const DVec3 spawn = w.player().spawn;
  for (int i = 0; i < 8; ++i) {
    const double a = i * 0.785;
    w.player().pos = {spawn.x + std::sin(a) * 40, spawn.y, spawn.z + std::cos(a) * 40};
    tickFine(w, 0.5f);
  }
  w.player().pos = spawn;
  tickFine(w, 1.0f);
  int enemies = 0;
  for (const auto& c : w.life()->creatures()) {
    if (!g_species.def(c.species).enemy()) continue;
    ++enemies;
    CHECK(std::hypot(c.pos.x - spawn.x, c.pos.z - spawn.z) >= SurvivalWorld::kSafeRadius - 1);
  }
  std::printf("  safe spawn: %d enemies about, none inside\n", enemies);

  // A lion that finds itself inside walks out, and doesn't touch you on the way.
  w.life()->autoSpawn = false;
  {
    std::vector<std::uint32_t> ids;
    for (const auto& c : w.life()->creatures()) ids.push_back(c.id);
    for (auto id : ids) w.life()->remove(id);
  }
  Player& pl = w.player();
  pl.needs = Needs{};
  const std::uint32_t lion = placeAnimal(w, "pb:lion", 4);
  w.takeHits();
  tickFine(w, 50.0f);
  CHECK(pl.needs.health >= 99);
  const life::Creature* c = w.life()->find(lion);
  if (c) std::printf("  lion at %.1f m, mode %s\n", std::hypot(c->pos.x - spawn.x, c->pos.z - spawn.z), life::modeName(c->mode));
  CHECK(c && std::hypot(c->pos.x - spawn.x, c->pos.z - spawn.z) > SurvivalWorld::kSafeRadius - 2);
  // Step out to it and it's a lion again.
  if (c) {
    const double dx = c->pos.x - spawn.x, dz = c->pos.z - spawn.z, l = std::hypot(dx, dz);
    const double x = c->pos.x + dx / l * 3, z = c->pos.z + dz / l * 3;  // just beyond it, outside the safe area
    pl.pos = {x, w.terrain().surfaceY(std::int64_t(std::floor(x / world::kCellM)), std::int64_t(std::floor(z / world::kCellM))) * kPlateM, z};
    tickFine(w, 15.0f);
    CHECK(pl.needs.health < 95 || pl.dead);
  }
}

// The calendar, the sun through the year, the moon, and the season length a world keeps.
static void testSkyAndCalendar() {
  const double ds = 1200;  // a 20-minute day
  auto calAt = [&](double day, int seasonDays = 12) { return calendarAt(day * ds, ds, seasonDays); };
  {
    const Calendar c = calAt(0.3);
    CHECK(c.day == 1 && c.year == 1 && c.season == Season::Spring && c.dayOfSeason == 1 && c.seasonDays == 12);
  }
  CHECK(calAt(11.9).season == Season::Spring && calAt(11.9).dayOfSeason == 12);
  CHECK(calAt(12).season == Season::Summer && calAt(12).dayOfSeason == 1);
  CHECK(calAt(36.5).season == Season::Winter);
  CHECK(calAt(47.99).season == Season::Winter && calAt(47.99).dayOfSeason == 12 && calAt(47.99).year == 1);
  CHECK(calAt(48).season == Season::Spring && calAt(48).year == 2 && calAt(48).day == 49);
  CHECK(calAt(6, 6).season == Season::Summer && calAt(30, 6).year == 2);
  CHECK(calAt(30, 24).season == Season::Summer && calAt(30, 24).dayOfSeason == 7);
  CHECK(clampSeasonDays(0) == 3 && clampSeasonDays(500) == 96 && clampSeasonDays(12) == 12);
  CHECK(std::string(seasonName(Season::Autumn)) == "Autumn");

  // Long summer days, short winter ones; even at the equinoxes.
  const double spring = daylightHours(0), summer = daylightHours(0.25), autumn = daylightHours(0.5), winter = daylightHours(0.75);
  std::printf("  daylight: spring %.1f h, summer %.1f h, autumn %.1f h, winter %.1f h\n", spring, summer, autumn, winter);
  CHECK(std::abs(spring - 12) < 0.05 && std::abs(autumn - 12) < 0.05);
  CHECK(summer > 14.5 && summer < 15.2);
  CHECK(winter > 8.8 && winter < 9.5);
  CHECK(noonSunHeight(0.25) > noonSunHeight(0) && noonSunHeight(0) > noonSunHeight(0.75));

  auto sunAt = [&](double day) { return skyAt(day * ds, ds, 12).sun; };
  // Noon: due south, as high as the day allows.
  for (double d : {0.0, 12.0, 36.0}) {
    const DVec3 s = sunAt(d + 0.5);
    CHECK(std::abs(s.x) < 0.01 && s.z > 0);
    CHECK(std::abs(s.y - noonSunHeight((d + 0.5) / 48)) < 0.01);
  }
  // Six in the morning: rising in the east at the equinox, well up in summer, still down in winter.
  CHECK(std::abs(sunAt(0.25).y) < 0.03 && sunAt(0.25).x > 0.95);
  CHECK(sunAt(12.25).y > 0.1);
  CHECK(sunAt(36.25).y < -0.1);
  // Midnight: below the horizon.
  CHECK(sunAt(5).y < -0.4);

  // The moon starts full, rises as the sun sets, and is new half a cycle later; a winter full moon rides higher
  // than a summer one.
  const SkyState full = skyAt(0, ds, 12);
  CHECK(std::abs(full.moonPhase - 0.5f) < 1e-4f && full.moonLit > 0.99f && full.moon.y > 0.3);
  CHECK(std::string(moonPhaseName(full.moonPhase)) == "Full moon");
  const SkyState newMoon = skyAt(4 * ds, ds, 12);
  CHECK(newMoon.moonLit < 0.01f && std::string(moonPhaseName(newMoon.moonPhase)) == "New moon");
  CHECK(skyAt(40 * ds, ds, 12).moon.y > skyAt(16 * ds, ds, 12).moon.y + 0.3);
  // The stars turn: the same hour a season apart shows a different sky.
  const SkyState a = skyAt(0.0 * ds, ds, 12), b = skyAt(12.0 * ds, ds, 12);
  CHECK(std::abs(a.ex.x - b.ex.x) + std::abs(a.ex.z - b.ex.z) > 0.5);

  // A world: 20-minute days by default, starts on day 1 of spring, and keeps its season length.
  WorldInfo info;
  CHECK(info.dayMinutes == 20 && info.seasonDays == 12);
  info.seasonDays = 6;
  info.gen.seed = 11;
  SurvivalWorld w(g_rules, g_features, info);
  w.startNew();
  CHECK(w.calendar().day == 1 && w.calendar().season == Season::Spring && w.calendar().seasonDays == 6);
  w.setTime((6 + 0.5) * w.daySeconds());
  CHECK(w.calendar().season == Season::Summer);
  CHECK(std::abs(w.sunHeight() - float(noonSunHeight(6.5 / 24))) < 0.01f);
  CHECK(w.clock().daylight() && std::abs(w.clock().sunNoon - w.noonSunHeight()) < 1e-5f);
  // Summer noon is warmer than spring noon, and midnight colder than either.
  const DVec3 here = w.player().pos;
  const float summerNoon = w.airTemperature(here);
  w.setTime(0.5 * w.daySeconds());
  const float springNoon = w.airTemperature(here);
  w.setTime(1.0 * w.daySeconds());
  const float springNight = w.airTemperature(here);
  CHECK(summerNoon > springNoon && springNoon > springNight + 8);
  CHECK(!w.clock().daylight());
  const std::string dir = "build/test_world_sky";
  std::filesystem::remove_all(dir);
  std::string errors;
  CHECK(w.save(dir, errors));
  WorldInfo back;
  double t = 0;
  CHECK(SurvivalWorld::readInfo(dir, back, &t, errors));
  CHECK(back.seasonDays == 6 && back.dayMinutes == 20);
}

// The seasons in a world: warmer summers, colder winters, leaves that turn and fall, berries only in season.
static void testSeasons() {
  WorldInfo info;
  info.gen.seed = 4;
  info.gen.generatorVersion = 3;  // a known start with bushes and trees near (0.15.0 worlds)
  SurvivalWorld w(g_rules, g_features, info);
  w.startNew();
  const double ds = w.daySeconds();
  // A temperate spot with a berry bush and a broadleaf tree.
  world::Feature bush, tree;
  bool haveBush = false, haveTree = false;
  const std::int64_t half = std::int64_t(info.gen.sizeKm * 500 / world::kCellM);
  std::vector<world::Feature> fs;
  for (std::int64_t z = -half / 2; z < half / 2 && !(haveBush && haveTree); z += 211)
    for (std::int64_t x = -half / 2; x < half / 2 && !(haveBush && haveTree); x += 173) {
      const world::Column c = w.terrain().column(x, z);
      if (c.biome != world::Biome::TemperateForest || c.temperature > 13) continue;
      fs.clear();
      w.standingFeatures(floorDiv(x, world::kChunkCells), floorDiv(z, world::kChunkCells), fs);
      for (const world::Feature& f : fs) {
        const std::string& id = g_features.def(f.def).id;
        if (id == "berry_bush" && !haveBush) bush = f, haveBush = true;
        if (id == "tree_broadleaf" && !haveTree) tree = f, haveTree = true;
      }
    }
  CHECK(haveBush && haveTree);
  if (!haveBush || !haveTree) return;
  const DVec3 spot{tree.x, tree.y, tree.z};
  auto at = [&](double day) { w.setTime(day * ds); };
  at(15.5);  // midsummer noon (12-day seasons)
  const float summer = w.airTemperature(spot);
  world::Feature t = tree;
  w.seasonLook(t);
  CHECK(t.leaves == world::LeafStage::Green && t.inSeason == world::kSummerBit);
  at(39.5);  // midwinter noon
  const float winter = w.airTemperature(spot);
  w.seasonLook(t);
  std::printf("  temperate: %.1f C at midsummer noon, %.1f C at midwinter noon; winter leaves %d\n", summer, winter,
              int(t.leaves));
  CHECK(summer - winter > 15);
  CHECK(t.leaves == world::LeafStage::Bare && t.inSeason == world::kWinterBit);
  at(30.5);  // autumn
  w.seasonLook(t);
  CHECK(t.leaves != world::LeafStage::Green && t.leaves != world::LeafStage::Budding);
  // The loaded list carries today's look too.
  fs.clear();
  w.standingFeatures(floorDiv(std::int64_t(std::floor(tree.x / world::kCellM)), world::kChunkCells),
                     floorDiv(std::int64_t(std::floor(tree.z / world::kCellM)), world::kChunkCells), fs);
  for (const world::Feature& f : fs)
    if (f.id == tree.id) CHECK(f.leaves == t.leaves && f.inSeason == world::kAutumnBit);
  // No berries in winter; berries in summer.
  const ItemIndex berries = g_rules.findItem("pb:berries");
  auto pick = [&](double day) {
    at(day);
    w.player().pos = {bush.x + 0.8, bush.y, bush.z};
    const int before = w.player().inv.count(berries);
    const Result r = w.harvest(bush.id);
    CHECK(r.ok);
    return w.player().inv.count(berries) - before;
  };
  CHECK(pick(40.5) == 0);
  CHECK(pick(50 + 16.5) >= 2);  // the next summer, long after it grew back
}


// Food spoilage: freshness by temperature, stages, rot, food poisoning, containers and cellars, saving.
static void testSpoilage() {
  // The arithmetic.
  CHECK(std::abs(spoilRate(20) - 1) < 1e-5f && std::abs(spoilRate(30) - 2) < 1e-5f && std::abs(spoilRate(10) - 0.5f) < 1e-5f);
  CHECK(std::abs(spoilRate(-5) - 0.25f / 20) < 1e-6f);
  CHECK(freshStage(0.6f) == FreshStage::Fresh && freshStage(0.3f) == FreshStage::Stale &&
        freshStage(0.1f) == FreshStage::Spoiled && freshStage(0) == FreshStage::Rotten);
  const ItemIndex meat = item("pb:raw_meat"), cooked = item("pb:cooked_meat"), berries = item("pb:berries");
  const ItemIndex nuts = item("pb:nuts"), rot = item("pb:rot"), stone = item("pb:stone");
  const ItemDef& md = g_rules.item(meat);
  CHECK(md.perishable() && md.shelf == 1.5f && md.rotsTo == rot);
  CHECK(!g_rules.item(rot).perishable() && !g_rules.item(stone).perishable());
  CHECK(g_rules.item(nuts).dry && g_rules.item(cooked).cooked);
  CHECK(std::abs(freshLoss(md, {20, 1, 1}, 1.5) - 1) < 1e-5f);
  CHECK(std::abs(freshLoss(md, {30, 1, 1}, 0.75) - 1) < 1e-5f);    // twice as fast 10 C warmer
  CHECK(std::abs(freshLoss(md, {20, 0.5f, 1}, 1.5) - 0.5f) < 1e-5f);  // Slow
  CHECK(freshLoss(md, {20, 0, 1}, 100) == 0);                           // Off
  CHECK(std::abs(daysUntil(g_rules.item(nuts), 1, 0, {20, 1, 2}) - 300) < 1e-3);  // a jar doubles dry food's life
  CHECK(std::abs(daysUntil(md, 1, 0, {20, 1, 2}) - 1.5) < 1e-3);                    // but not meat's
  CHECK(!std::isfinite(daysUntil(g_rules.item(stone), 1, 0, {20, 1, 1})));
  CHECK(defaultSpoilage(Difficulty::Relaxed) == Spoilage::Slow && defaultSpoilage(Difficulty::Normal) == Spoilage::Normal);

  // Stacks merge by count; rotten food turns into rot, count for count.
  Inventory inv(&g_rules);
  inv.add(meat, 2, -1, 1.0f);
  inv.add(meat, 2, -1, 0.5f);
  CHECK(inv.slots[0].count == 4 && std::abs(inv.slots[0].fresh - 0.75f) < 1e-5f);
  float took = 0;
  inv.remove(meat, 1, &took);
  CHECK(std::abs(took - 0.75f) < 1e-5f);
  inv.slots[1] = {meat, 5, 0, 0.1f};
  inv.slots[2] = {stone, 5, 0, 1};
  CHECK(spoilStacks(inv.slots, g_rules, {20, 1, 1}, 0.5) == 1);
  CHECK(inv.slots[1].item == rot && inv.slots[1].count == 5 && inv.slots[2].item == stone);
  CHECK(inv.slots[0].item == meat && std::abs(inv.slots[0].fresh - (0.75f - 1.0f / 3)) < 1e-4f);

  WorldInfo info;
  info.gen.seed = 2024;
  SurvivalWorld w(g_rules, g_features, info);
  w.startNew();
  Player& pl = w.player();
  pl.inv.clear();

  // In the pack, food spoils at the air temperature.
  pl.inv.slots[0] = {meat, 3, 0, 1};
  const float air = w.airTemperature(pl.pos);
  runFor(w, 60);
  const float expect = 1 - freshLoss(md, {air, 1, 1}, 60 / w.daySeconds());
  std::printf("  raw meat in the pack at %.1f C: %.3f after a minute (expected about %.3f)\n", air, pl.inv.slots[0].fresh, expect);
  CHECK(std::abs(pl.inv.slots[0].fresh - expect) < 0.01f);

  // Eating: stale food is worth less; spoiled food may make you ill.
  pl.needs.hunger = 30;
  pl.inv.slots[1] = {berries, 3, 0, 0.3f};
  const float h0 = pl.needs.hunger;
  Result r = w.consume(1);
  CHECK(r.ok && r.message.find("stale") != std::string::npos);
  CHECK(std::abs(pl.needs.hunger - h0 - 6 * 0.7f) < 0.05f);
  pl.inv.slots[2] = {meat, 10, 0, 0.1f};
  int meals = 0;
  while (pl.sick <= 0 && meals < 10) {
    pl.needs.hunger = 20;
    pl.needs.health = 100;
    r = w.consume(2);
    ++meals;
  }
  std::printf("  food poisoning after %d spoiled meals: %.0f s\n", meals, pl.sick);
  CHECK(pl.sick >= kSickMinSeconds && pl.sick <= kSickMaxSeconds);
  CHECK(r.message.find("food poisoning") != std::string::npos);
  {
    // Sick, hunger drains twice as fast.
    Needs a, b;
    Exposure e;
    updateNeeds(a, Difficulty::Normal, e, 30);
    e.sick = true;
    updateNeeds(b, Difficulty::Normal, e, 30);
    CHECK(std::abs((100 - b.hunger) - 2 * (100 - a.hunger)) < 1e-3f);
  }
  w.takeNotices();
  runFor(w, kSickMaxSeconds + 5);
  CHECK(pl.sick == 0);
  bool retched = false, better = false;
  for (const life::Notice& n : w.takeNotices()) {
    retched |= n.text.find("lost some of what you ate") != std::string::npos;
    better |= n.text.find("feel better") != std::string::npos;
  }
  CHECK(retched && better);

  // Cooking keeps freshness: half-fresh raw meat roasts into half-fresh cooked meat.
  pl.inv.clear();
  pl.needs = Needs{};
  pl.inv.add(item("pb:campfire"), 1);
  const std::uint32_t fire = placeNearby(w, 0);
  CHECK(fire != 0);
  pl.inv.add(item("pb:log"), 4);
  CHECK(w.addFuel(fire, 0, 4).ok && w.setLit(fire, true).ok);
  pl.inv.add(meat, 1, -1, 0.5f);
  CHECK(w.queue(fire, proc("roast_meat"), 1).ok);
  runFor(w, 12);
  CHECK(w.takeOutput(fire).ok);
  CHECK(pl.inv.count(cooked) == 1);
  for (const ItemStack& st : pl.inv.slots)
    if (st.item == cooked) {
      std::printf("  roasted half-fresh meat: cooked meat %.3f fresh\n", st.fresh);
      CHECK(st.fresh < 0.5f && st.fresh > 0.48f);
    }

  // A crate on the ground: things go in and out, and it keeps food at the air temperature.
  pl.inv.clear();
  pl.inv.add(item("pb:crate"), 1);
  const std::uint32_t crate = placeNearby(w, 0);
  CHECK(crate != 0);
  const Station* cs = w.station(crate);
  CHECK(cs && cs->items.size() == 9 && w.contents(crate) && w.contents(fire) == nullptr);
  CHECK(w.burial(*cs) == 0 && w.underSky(*cs));
  // Out in the open, the sun warms it by day.
  const float sunNow = std::max(0.0f, w.sunHeight());
  CHECK(std::abs(w.storageTemperature(*cs) - w.airTemperature(w.stationCenter(*cs)) - SurvivalWorld::kSunWarmC * sunNow) < 1e-3f);
  pl.inv.add(meat, 4, -1, 1.0f);
  pl.inv.add(stone, 10);
  pl.inv.add(item("pb:flint_knife"), 1);
  CHECK(w.storeAll(crate, true).ok);                   // food only
  CHECK(pl.inv.count(meat) == 0 && pl.inv.count(stone) == 10);
  CHECK(w.contents(crate)->at(0).item == meat && w.contents(crate)->at(0).count == 4);
  pl.inv.add(meat, 4, -1, 0.5f);
  int slot = -1;
  for (int i = 0; i < Inventory::kSlots; ++i)
    if (pl.inv.slots[std::size_t(i)].item == meat) slot = i;
  CHECK(w.store(crate, slot, 2).ok);                   // two of them; they merge with the fresh ones
  CHECK(pl.inv.count(meat) == 2 && w.contents(crate)->at(0).count == 6);
  CHECK(std::abs(w.contents(crate)->at(0).fresh - (4 * 1.0f + 2 * 0.5f) / 6) < 0.01f);
  CHECK(!w.pickUpStation(crate).ok);                   // not while it's full
  CHECK(w.retrieve(crate, 0, 1).ok && pl.inv.count(meat) == 3);
  CHECK(w.takeAll(crate).ok && pl.inv.count(meat) == 8);
  CHECK(w.storeAll(crate, false).ok);                  // everything below the hotbar, and food from anywhere
  for (int i = 0; i < Inventory::kSlots; ++i) {
    const ItemStack& st = pl.inv.slots[std::size_t(i)];
    CHECK(st.empty() || (i < Inventory::kHotbar && !g_rules.item(st.item).perishable()));
  }
  CHECK(w.takeAll(crate).ok);

  // A cellar: dig a pit, put a crate at the bottom, and heap earth over it.
  pl.inv.clear();
  const std::int64_t px = std::int64_t(std::floor(pl.pos.x / world::kCellM));
  const std::int64_t pz = std::int64_t(std::floor(pl.pos.z / world::kCellM));
  std::uint32_t cellar = 0;
  std::int64_t x0 = 0, z0 = 0, floorY = 0;
  for (int attempt = 0; attempt < 12 && !cellar; ++attempt) {
    x0 = px + 3 + attempt * 9;
    z0 = pz - 2;
    std::int64_t top = 1 << 30;
    for (std::int64_t x = x0; x < x0 + 6; ++x)
      for (std::int64_t z = z0; z < z0 + 5; ++z) top = std::min(top, w.terrain().surfaceY(x, z));
    floorY = top - 20;
    for (std::int64_t x = x0; x < x0 + 6; ++x)
      for (std::int64_t z = z0; z < z0 + 5; ++z)
        for (std::int64_t y = floorY; y < w.terrain().surfaceY(x, z) + 1; ++y) w.terrain().setCell(x, y, z, world::Mat::Air);
    pl.pos = {(x0 - 1.5) * world::kCellM, double(w.terrain().surfaceY(x0 - 2, z0 + 2)) * kPlateM, (z0 + 2.5) * world::kCellM};
    pl.inv.add(item("pb:crate"), 1);
    if (w.placeStation(0, {x0 + 1, floorY, z0 + 1}, 0).ok) cellar = w.stations().back().id;
    else pl.inv.clear();
  }
  CHECK(cellar != 0);
  if (!cellar) return;
  const Station& cellarSt = *w.station(cellar);
  const float open = w.burial(cellarSt);
  // Earth over it: fill the pit's top 10 plates (1.2 m).
  const std::int64_t rim = w.terrain().column(x0 + 3, z0 + 2).height;
  for (std::int64_t x = x0; x < x0 + 6; ++x)
    for (std::int64_t z = z0; z < z0 + 5; ++z)
      for (std::int64_t y = rim - 10; y < rim; ++y) w.terrain().setCell(x, y, z, world::Mat::Dirt);
  const float covered = w.burial(cellarSt);
  const DVec3 cc = w.stationCenter(cellarSt);
  std::printf("  cellar: buried %.2f open, %.2f covered; %.1f C inside, air %.1f C, ground %.1f C\n", open, covered,
              w.storageTemperature(cellarSt), w.airTemperature(cc), w.groundTemperature(cc));
  CHECK(std::abs(open - 0.5f) < 1e-4f && std::abs(covered - 1) < 1e-4f && !w.underSky(cellarSt));
  CHECK(std::abs(w.storageTemperature(cellarSt) - w.groundTemperature(cc)) < 1e-3f);

  // The cellar keeps food longer than a crate out in the summer sun. Containers catch up after a long gap.
  pl.pos = w.stationCenter(*w.station(crate));
  pl.inv.add(berries, 10);
  CHECK(w.storeAll(crate, true).ok);
  pl.pos = cc;
  pl.inv.add(berries, 10);
  CHECK(w.storeAll(cellar, true).ok);
  pl.inv.add(meat, 5);
  CHECK(w.storeAll(cellar, true).ok);
  w.setTime(w.time() + 1.5 * w.daySeconds());
  w.catchUp(crate);
  w.catchUp(cellar);
  const ItemStack outside = w.contents(crate)->at(0), inside = w.contents(cellar)->at(0);
  std::printf("  berries after a day and a half: %.2f in the crate, %.2f in the cellar\n", outside.fresh, inside.fresh);
  CHECK(outside.item == berries && inside.item == berries);
  CHECK(inside.fresh > outside.fresh);
  CHECK(w.contents(cellar)->at(1).item == meat || w.contents(cellar)->at(1).item == rot);
  w.setTime(w.time() + 3 * w.daySeconds());
  w.catchUp(cellar);
  CHECK(w.contents(cellar)->at(1).item == rot && w.contents(cellar)->at(1).count == 5);

  // Saving keeps freshness, the containers, food poisoning and the setting.
  pl.inv.add(berries, 3, -1, 0.42f);
  w.catchUp(crate);
  pl.sick = 100;
  const std::string dir = "build/test_spoilage";
  std::filesystem::remove_all(dir);
  std::string errors;
  CHECK(w.save(dir, errors));
  WorldInfo info2;
  CHECK(SurvivalWorld::readInfo(dir, info2, nullptr, errors));
  CHECK(info2.spoilage == Spoilage::Normal);
  SurvivalWorld w2(g_rules, g_features, info2);
  CHECK(w2.load(dir, errors));
  if (!errors.empty()) std::printf("load: %s\n", errors.c_str());
  CHECK(std::abs(w2.player().sick - 100) < 1e-3f);
  CHECK(w2.player().inv.count(berries) == 3 && std::abs(w2.player().inv.slots[0].fresh - 0.42f) < 1e-4f);
  CHECK(w2.contents(crate) && w2.contents(cellar));
  for (std::uint32_t id : {crate, cellar})
    for (std::size_t i = 0; i < w.contents(id)->size(); ++i) {
      const ItemStack &x = w.contents(id)->at(i), &y = w2.contents(id)->at(i);
      CHECK(x.item == y.item && x.count == y.count && std::abs(x.fresh - y.fresh) < 1e-4f);
    }
  CHECK(w2.contents(cellar)->at(1).item == rot && std::abs(w2.station(cellar)->updated - w.station(cellar)->updated) < 1e-6);
  // A world from before 0.13.0 (no setting saved) gets its difficulty's default.
  {
    std::string text;
    std::FILE* fp = std::fopen((dir + "/world.json").c_str(), "rb");
    char buf[4096];
    std::size_t n;
    while (fp && (n = std::fread(buf, 1, sizeof buf, fp)) > 0) text.append(buf, n);
    if (fp) std::fclose(fp);
    const std::size_t at = text.find("\"spoilage\"");
    CHECK(at != std::string::npos);
    text.erase(at, text.find(',', at) - at + 1);
    const std::size_t d = text.find("\"normal\"");
    if (d != std::string::npos) text.replace(d, 8, "\"relaxed\"");
    fp = std::fopen((dir + "/world.json").c_str(), "wb");
    std::fwrite(text.data(), 1, text.size(), fp);
    std::fclose(fp);
    WorldInfo old;
    CHECK(SurvivalWorld::readInfo(dir, old, nullptr, errors));
    CHECK(old.difficulty == Difficulty::Relaxed && old.spoilage == Spoilage::Slow);
  }
  // Off: nothing spoils.
  WorldInfo offInfo;
  offInfo.spoilage = Spoilage::Off;
  SurvivalWorld off(g_rules, g_features, offInfo);
  off.startNew();
  off.player().inv.clear();
  off.player().inv.add(meat, 2);
  runFor(off, 30);
  CHECK(off.player().inv.slots[0].fresh == 1);
}

// Frozen water, ice and snow, iceboxes, drying racks and salt (0.14).
static void testIceAndPreserving() {
  // ---- Melting arithmetic.
  const ItemIndex ice = item("pb:ice"), snow = item("pb:snow"), meat = item("pb:raw_meat");
  const ItemDef& iceD = g_rules.item(ice);
  CHECK(iceD.melts() && iceD.melt == 10 && !iceD.perishable() && iceD.wastes() && g_rules.item(snow).melts());
  Keeping warm{10, 1, 1};
  CHECK(std::abs(meltLoss(iceD, warm, 1, 1) - 1.0f) < 1e-5f);         // a lone piece lasts a day at 10 C
  CHECK(std::abs(meltLoss(iceD, warm, 1, 8) - 0.5f) < 1e-5f);         // eight together last twice as long
  CHECK(meltLoss(iceD, Keeping{-3, 1, 1}, 5, 1) == 0);                // frozen: no melting
  CHECK(meltLoss(iceD, Keeping{20, 0, 1}, 1, 1) == 0);                // spoilage off: nor melting
  {
    std::vector<ItemStack> pack(3);
    pack[0] = {ice, 1, -1, 1};
    int melted = 0;
    spoilStacks(pack, g_rules, Keeping{20, 1, 1}, 0.6, &melted);
    CHECK(pack[0].empty() && melted == 1);
  }
  {
    // An icebox at 30 C: the meat keeps at 2 C while the ice lasts; the ice melts six times slower than in the open.
    std::vector<ItemStack> box(4), crate(4);
    box[0] = {meat, 2, -1, 1};
    box[1] = {ice, 4, -1, 1};
    crate[0] = {meat, 2, -1, 1};
    const Keeping k{30, 1, 1, 6};
    spoilStacks(box, g_rules, k, 0.5);
    spoilStacks(crate, g_rules, Keeping{30, 1, 1}, 0.5);
    const float iceLeft = 1 - 0.5f * 30 / (10 * 6 * std::cbrt(4.0f));
    std::printf("  icebox at 30 C for half a day: meat %.3f (crate %.3f), ice %.3f\n", box[0].fresh, crate[0].fresh, box[1].fresh);
    CHECK(std::abs(box[0].fresh - (1 - spoilRate(kIceboxC) / 1.5f * 0.5f)) < 1e-4f);
    CHECK(std::abs(crate[0].fresh - (1 - spoilRate(30) / 1.5f * 0.5f)) < 1e-4f);
    CHECK(std::abs(box[1].fresh - iceLeft) < 1e-4f);
    Keeping iced = k;
    iced.iced = true;
    CHECK(iced.foodC() == kIceboxC && k.foodC() == 30);
    CHECK(freshLabel(iceD, 1, Keeping{20, 1, 1}).find("Melting: gone in 0.5 days") != std::string::npos);
    CHECK(freshLabel(iceD, 1, Keeping{-4, 1, 1}).find("Frozen solid") != std::string::npos);
  }
  CHECK(g_rules.station(g_rules.findStation("pb:icebox")).insulation == 6);
  CHECK(g_rules.station(g_rules.findStation("pb:drying_rack")).sun);
  CHECK(proc("pound_pemmican") < g_rules.processes().size() && proc("melt_snow") < g_rules.processes().size() && proc("boil_salt") < g_rules.processes().size());

  // ---- Frozen water.
  WorldInfo info;
  info.gen.seed = 4;
  info.gen.generatorVersion = 2;  // a finite world: its spawn is always somewhere mild, for the warm half below
  SurvivalWorld w(g_rules, g_features, info);
  w.startNew();
  Player& pl = w.player();
  const double ds = w.daySeconds();
  w.setTime(15.5 * ds);
  const double summer = w.snowYear();
  w.setTime(39.5 * ds);  // midwinter noon
  const double winter = w.snowYear();
  CHECK(w.terrain().iceYear() == winter);
  // Water that freezes in winter and not in summer, with frozen water all round it.
  const std::int64_t half = std::int64_t(info.gen.sizeKm * 500 / world::kCellM);
  std::int64_t px = 0, pz = 0;
  bool found = false;
  for (std::int64_t z = -half; z < half && !found; z += 37)
    for (std::int64_t x = -half; x < half && !found; x += 41) {
      const world::Column c = w.terrain().column(x, z);
      if (c.height > -3 || !world::frozenOver(c, winter) || world::frozenOver(c, summer)) continue;
      bool all = true;
      for (std::int64_t dx = -4; dx <= 4 && all; ++dx)
        for (std::int64_t dz = -4; dz <= 4 && all; ++dz) {
          const world::Column n = w.terrain().column(x + dx, z + dz);
          all = n.height <= -2 && world::frozenOver(n, winter);
        }
      if (all) px = x, pz = z, found = true;
    }
  CHECK(found);
  if (!found) return;
  const world::Terrain& t = w.terrain();
  CHECK(t.cell(px, world::kIceY, pz) == world::Mat::Ice && t.frozenOver(px, pz));
  CHECK(t.surfaceY(px, pz) == 0 && !t.water(px, world::kIceY, pz) && t.water(px, world::kIceY - 1, pz));
  CHECK(!t.openWater(px, world::kIceY - 1, pz));
  // Standing on the ice, you can't drink through it.
  pl.pos = {(px + 0.5) * world::kCellM, 0, (pz + 0.5) * world::kCellM};
  pl.needs.thirst = 50;
  Result r = w.drinkWater();
  CHECK(!r.ok && r.message.find("frozen") != std::string::npos);
  // It needs a pick or an axe.
  const CellPos hole{px + 1, world::kIceY, pz};
  r = w.canDig(hole);
  CHECK(!r.ok && r.message.find("pick or an axe") != std::string::npos);
  pl.inv.add(item("pb:stone_axe"), 1);
  r = w.dig(hole);
  CHECK(r.ok && pl.inv.count(ice) == 1);
  std::printf("  cut a hole in the ice at (%lld, %lld): %s\n", (long long)hole.x, (long long)hole.z, r.message.c_str());
  CHECK(t.cell(hole.x, hole.y, hole.z) == world::Mat::Air && t.openWater(hole.x, hole.y, hole.z));
  CHECK(t.surfaceY(hole.x, hole.z) == t.column(hole.x, hole.z).height);
  CHECK(w.drinkWater().ok && pl.needs.thirst > 50);
  pl.inv.add(item("pb:fired_pot"), 1);
  CHECK(w.fillPot(slotOf(w, item("pb:fired_pot"))).ok && pl.inv.count(item("pb:pot_of_water")) == 1);
  // The mesher draws the ice in winter, and not in summer.
  {
    const std::int64_t cx = floorDiv(px, world::kChunkCells), cz = floorDiv(pz, world::kChunkCells);
    const world::EditSnapshot snap = world::snapshotEdits(t, cx, cz);
    auto iceTops = [&](double yf) {
      world::ChunkMesh m;
      world::meshChunk(t, cx, cz, 0, snap, m, yf);
      const world::MatInfo& mi = world::matInfo(world::Mat::Ice);
      int n = 0;
      for (std::size_t v = 0; v * 3 < m.mesh.pos.size(); ++v)
        if (m.mesh.pos[v * 3 + 1] == 0 && m.mesh.nrm[v * 3 + 1] > 0.5f && m.mesh.col[v * 4] == mi.r &&
            m.mesh.col[v * 4 + 1] == mi.g && m.mesh.col[v * 4 + 2] == mi.b)
          ++n;
      CHECK(m.climate.water);
      CHECK(!m.climate.sameSnow(winter, summer));
      return n;
    };
    const int winterTops = iceTops(winter), summerTops = iceTops(summer);
    std::printf("  ice top vertices in the pond's chunk: %d in winter, %d in summer\n", winterTops, summerTops);
    CHECK(winterTops > 0 && summerTops == 0);
  }
  // A save keeps the hole for the rest of the day; the next day it has frozen over.
  {
    const std::string dir = "build/test_ice";
    std::filesystem::remove_all(dir);
    std::string errors;
    CHECK(w.save(dir, errors));
    WorldInfo info2;
    CHECK(SurvivalWorld::readInfo(dir, info2, nullptr, errors));
    SurvivalWorld w2(g_rules, g_features, info2);
    CHECK(w2.load(dir, errors));
    CHECK(w2.terrain().cell(hole.x, hole.y, hole.z) == world::Mat::Air);
  }
  w.setTime(40.5 * ds);
  CHECK(t.cell(hole.x, hole.y, hole.z) == world::Mat::Ice && !t.openWater(hole.x, hole.y, hole.z));
  w.setTime(15.5 * ds + 48 * ds);  // next summer: open water
  CHECK(t.cell(px, world::kIceY, pz) == world::Mat::Air && t.water(px, world::kIceY, pz));
  CHECK(t.surfaceY(px, pz) == t.column(px, pz).height);

  // ---- Snow comes up with the ground in winter, and packs into ice.
  w.setTime(39.5 * ds);
  pl.inv.clear();
  pl.inv.add(item("pb:stone_pick"), 1);
  bool gotSnow = false;
  for (std::int64_t z = -half; z < half && !gotSnow; z += 53)
    for (std::int64_t x = -half; x < half && !gotSnow; x += 47) {
      const world::Column c = t.column(x, z);
      if (c.height < 2 || c.surface == world::Mat::Snow || c.surface == world::Mat::Ice || !world::snowy(x, z, c, winter))
        continue;
      if (t.surfaceY(x, z) != c.height) continue;
      pl.pos = {(x - 2.5) * world::kCellM, t.surfaceY(x - 3, z) * kPlateM, (z + 0.5) * world::kCellM};
      if (!w.canDig({x, c.height - 1, z}).ok) continue;
      r = w.dig({x, c.height - 1, z});
      gotSnow = r.ok && pl.inv.count(snow) == 1;
      if (gotSnow) std::printf("  dug a snowy %s: %s\n", world::matInfo(c.surface).name, r.message.c_str());
    }
  CHECK(gotSnow);
  pl.inv.add(snow, 3);
  const float airHere = w.airTemperature(pl.pos);
  CHECK(w.queue(0, proc("pack_ice"), 1).ok);
  runFor(w, 7);
  std::printf("  packed snow into ice at %.1f C\n", airHere);
  CHECK(pl.inv.count(ice) >= 1 && pl.inv.count(snow) == 0);

  // ---- Back at the warm spawn at midsummer noon: an icebox, a drying rack and a salt pan.
  w.startNew();
  w.setTime(15.45 * ds);
  pl.inv.clear();
  pl.needs = Needs{};
  pl.inv.add(item("pb:icebox"), 1);
  const std::uint32_t box = placeNearby(w, 0);
  pl.inv.add(item("pb:crate"), 1);
  const std::uint32_t crate = placeNearby(w, 0);
  CHECK(box != 0 && crate != 0);
  if (!box || !crate) return;
  pl.inv.add(meat, 2);
  CHECK(w.storeAll(crate, true).ok);
  pl.inv.add(meat, 2);
  pl.inv.add(ice, 6);
  CHECK(w.storeAll(box, true).ok);                     // food and ice
  CHECK(w.contents(box)->at(0).item == meat && w.contents(box)->at(1).item == ice);
  const Keeping bk = w.keeping(*w.station(box));
  std::printf("  icebox: %.1f C outside, food at %.1f C\n", bk.tempC, bk.foodC());
  CHECK(bk.iced && bk.foodC() == kIceboxC && bk.tempC > 20);
  w.setTime(15.45 * ds + 0.4 * ds);
  w.catchUp(box);
  w.catchUp(crate);
  const float boxMeat = w.contents(box)->at(0).fresh, crateMeat = w.contents(crate)->at(0).fresh;
  const float iceLeft = w.contents(box)->at(1).fresh;
  std::printf("  after 0.4 days: meat %.3f in the icebox, %.3f in the crate; ice %.3f left\n", boxMeat, crateMeat, iceLeft);
  CHECK(boxMeat > 0.9f && crateMeat < boxMeat - 0.2f && iceLeft < 1 && iceLeft > 0.3f);

  // The drying rack works by day under open sky, faster where it's hot.
  w.setTime(16.42 * ds);
  pl.inv.clear();
  pl.inv.add(item("pb:drying_rack"), 1);
  const std::uint32_t rack = placeNearby(w, 0);
  CHECK(rack != 0);
  if (!rack) return;
  pl.inv.add(item("pb:flint_knife"), 1);
  pl.inv.add(meat, 2, -1, 0.8f);
  CHECK(w.queue(rack, proc("dry_meat"), 1).ok);
  const Station& rs = *w.station(rack);
  const float speed = w.stationSpeed(rs);
  std::string why;
  CHECK(w.stationWorking(rs, &why));
  if (!why.empty()) std::printf("  drying rack: %s\n", why.c_str());
  std::printf("  drying rack at %.1f C: %.2fx speed\n", w.airTemperature(w.stationCenter(rs)), speed);
  CHECK(speed >= SurvivalWorld::kSunSpeedMin && speed <= SurvivalWorld::kSunSpeedMax);
  runFor(w, 240 / speed + 2);
  CHECK(w.takeOutput(rack).ok);
  const ItemIndex jerky = item("pb:jerky");
  CHECK(pl.inv.count(jerky) == 2);
  for (const ItemStack& st : pl.inv.slots)
    if (st.item == jerky) CHECK(std::abs(st.fresh - 0.8f) < 0.01f);  // it keeps the meat's freshness, and lasts
  w.setTime(17.0 * ds);  // midnight
  CHECK(!w.stationWorking(*w.station(rack), &why) && why == "Waiting for the sun");

  // Salt: a salt pan dries seawater; salted meat keeps for weeks and makes you thirsty.
  w.setTime(17.42 * ds);
  pl.inv.add(item("pb:salt_pan"), 1);
  const std::uint32_t pan = placeNearby(w, slotOf(w, item("pb:salt_pan")));
  CHECK(pan != 0);
  if (!pan) return;
  pl.inv.add(item("pb:pot_of_water"), 1);
  CHECK(w.queue(pan, proc("evaporate_salt"), 1).ok);
  runFor(w, 300 / w.stationSpeed(*w.station(pan)) + 2);
  CHECK(w.takeOutput(pan).ok);
  const ItemIndex salt = item("pb:salt"), salted = item("pb:salted_meat");
  CHECK(pl.inv.count(salt) == 2 && pl.inv.count(item("pb:fired_pot")) == 1);
  pl.inv.add(meat, 2);
  CHECK(w.queue(0, proc("salt_meat"), 1).ok);
  runFor(w, 5);
  CHECK(pl.inv.count(salted) == 2 && pl.inv.count(salt) == 1);
  CHECK(g_rules.item(salted).shelf == 60);
  pl.needs.hunger = 40;
  pl.needs.thirst = 50;
  r = w.consume(slotOf(w, salted));
  CHECK(r.ok && pl.needs.thirst < 41 && r.message.find("salty") != std::string::npos);
}

// A world from the continents generators (version 4, new worlds in 0.15.1; version 5, rivers and seaways, every new
// world from 0.16): you start on dry land, animals come out on dry ground, a hole dug near the far border stays dug,
// and the world reloads as the version it was made with.
static void testContinentWorld(int version) {
  CHECK(world::kGeneratorVersion == 5);
  WorldInfo info;
  info.name = "Continents";
  info.gen.seed = 9;
  info.gen.generatorVersion = version;
  SurvivalWorld w(g_rules, g_features, info, &g_species);
  w.startNew();
  CHECK(w.info().gen.generatorVersion == version);
  const Player& pl = w.player();
  const std::int64_t px = std::int64_t(std::floor(pl.pos.x / world::kCellM)), pz = std::int64_t(std::floor(pl.pos.z / world::kCellM));
  CHECK(w.terrain().surfaceY(px, pz) > 0 && !w.terrain().water(px, w.terrain().surfaceY(px, pz), pz));
  tickFine(w, 2.0f);
  CHECK(w.life()->creatures().size() > 3);
  for (const auto& c : w.life()->creatures()) {
    const std::int64_t x = std::int64_t(std::floor(c.pos.x / world::kCellM)), z = std::int64_t(std::floor(c.pos.z / world::kCellM));
    CHECK(!w.terrain().water(x, w.terrain().surfaceY(x, z), z));
  }
  // 40,000 km out.
  const std::int64_t fx = std::int64_t(4.0e7 / world::kCellM) + 5, fz = -std::int64_t(4.0e7 / world::kCellM) - 7;
  const std::int32_t top = w.terrain().surfaceY(fx, fz);
  w.terrain().setCell(fx, top - 1, fz, world::Mat::Air);
  CHECK(w.terrain().surfaceY(fx, fz) == top - 1);
  const std::string dir = "build/test_continents" + std::to_string(version);
  std::filesystem::remove_all(dir);
  std::string errors;
  CHECK(w.save(dir, errors));
  WorldInfo info2;
  double t2 = 0;
  CHECK(SurvivalWorld::readInfo(dir, info2, &t2, errors));
  CHECK(info2.gen.generatorVersion == version && info2.gen.seed == 9);
  SurvivalWorld w2(g_rules, g_features, info2, &g_species);
  CHECK(w2.load(dir, errors));
  if (!errors.empty()) std::printf("load: %s\n", errors.c_str());
  CHECK(w2.terrain().surfaceY(fx, fz) == top - 1);
  CHECK(std::abs(w2.player().pos.x - pl.pos.x) < 1e-6 && std::abs(w2.player().pos.z - pl.pos.z) < 1e-6);
  std::printf("  continents (version %d): start in %s, %zu animals about; a hole 40,000 km out kept\n", version,
              world::biomeName(w.terrain().column(px, pz).biome), w.life()->creatures().size());
}

// Puts a wooden part straight into the world's constructions (no connection needed), for building a test boat.
static PartId putWorld(SurvivalWorld& w, const char* id, IVec3 pos, Orientation rot = {}) {
  PartInstance p;
  p.id = w.scene().allocateId();
  p.def = g_parts.findPart(id);
  p.pos = pos;
  p.rot = rot;
  p.material = g_parts.findMaterial("pb:wood");
  PlacementOptions opt;
  opt.requireConnection = false;
  std::string why;
  if (!w.scene().addPart(p, opt, &why)) {
    std::printf("  can't put %s: %s\n", id, why.c_str());
    return 0;
  }
  w.scene().takeEvents();
  return p.id;
}

static void testVesselsInWorld() {
  WorldInfo info;
  info.name = "Harbour";
  info.gen.seed = 6;  // starts near a shallow sea
  SurvivalWorld w(g_rules, g_features, info);
  w.startNew();
  const world::Terrain& t = w.terrain();
  // Open water at least 1.2 m deep for 12 m round a spot, the nearest to the start.
  auto deep = [&](std::int64_t x, std::int64_t z) { return t.column(x, z).height <= -10 && t.openWater(x, -1, z); };
  const std::int64_t sx = std::int64_t(std::floor(w.player().pos.x / world::kCellM)), sz = std::int64_t(std::floor(w.player().pos.z / world::kCellM));
  std::int64_t bx = 0, bz = 0;
  bool found = false;
  for (int r = 0; r < 400 && !found; ++r)
    for (std::int64_t i = -r; i <= r && !found; ++i)
      for (std::int64_t k = -r; k <= r && !found; ++k) {
        if (std::max(std::llabs(i), std::llabs(k)) != r) continue;
        const std::int64_t x = sx + i * 24, z = sz + k * 24;
        if (!deep(x, z)) continue;
        bool all = true;
        for (std::int64_t dx = -40; dx <= 40 && all; dx += 5)
          for (std::int64_t dz = -40; dz <= 40 && all; dz += 5) all = deep(x + dx, z + dz);
        if (all) bx = x, bz = z, found = true;
      }
  CHECK(found);
  if (!found) return;

  // A boat 6 studs by 8 on one big plate (so everything on it is joined), walls three bricks high, on the sea at the
  // spot: a rudder astern, an oar each side, an anchor on the port wall.
  const IVec3 B{bx * 10, 0, bz * 10};
  const int bw = 6, bl = 8, bricks = 3;
  const std::int64_t top = 4 + bricks * 12;
  int parts = putWorld(w, "pb:plate_6x8", B) != 0;
  for (int b = 0; b < bricks; ++b)
    for (int x = 0; x < bw; ++x)
      for (int z = 0; z < bl; ++z)
        if (x == 0 || z == 0 || x == bw - 1 || z == bl - 1) parts += putWorld(w, "pb:brick_1x1", {B.x + x * 10, 4 + b * 12, B.z + z * 10}) != 0;
  const PartId rudder = putWorld(w, "pb:rudder", {B.x + (bw / 2) * 10, top - 30, B.z - 20});
  parts += rudder != 0;
  parts += putWorld(w, "pb:oar", {B.x + (bw - 1) * 10 - 20, top - 27, B.z + (bl / 2) * 10}) != 0;
  parts += putWorld(w, "pb:oar", {B.x + 30, top - 27, B.z + (bl / 2) * 10 + 10}, Orientation::yaw(2)) != 0;
  parts += putWorld(w, "pb:anchor", {B.x + (bw - 1) * 10, top - 20, B.z + 30}) != 0;
  CHECK(int(w.scene().partCount()) == parts);
  // You, on its floor, with a workbench and a few bricks to build aboard.
  Player& pl = w.player();
  pl.pos = {(B.x + 45) * kTickM, 4 * kTickM, (B.z + 40) * kTickM};
  pl.inv.add(item("pb:workbench"), 1);
  const PartIndex brick = g_parts.findPart("pb:brick_1x1");
  const MaterialIndex wood = g_parts.findMaterial("pb:wood");
  pl.inv.addPart(brick, wood, 4);
  // A lone rudder isn't a boat.
  const PartId lone = putWorld(w, "pb:rudder", {B.x - 200, top - 30, B.z});
  CHECK(!w.canLaunch(lone).ok);
  w.scene().removePart(lone);
  w.scene().takeEvents();

  // Launch: every part goes aboard, none stay behind.
  const Result can = w.canLaunch(rudder);
  CHECK(can.ok);
  if (!can.ok) std::printf("  can't launch: %s\n", can.message.c_str());
  std::uint32_t vid = 0;
  const Result launched = w.launch(rudder, &vid);
  CHECK(launched.ok && vid != 0 && w.vessels().size() == 1);
  CHECK(w.scene().partCount() == 0);
  Vessel* v = w.vessel(vid);
  if (!v) return;
  CHECK(int(v->scene().partCount()) == parts);
  CHECK(v->stats().rudders == 1 && v->stats().oars == 2 && v->stats().anchors == 1);
  const IVec3 o{std::int64_t(std::lround(v->pos.x / kTickM)), std::int64_t(std::lround(v->pos.y / kTickM)), std::int64_t(std::lround(v->pos.z / kTickM))};
  auto local = [&](IVec3 world) { return IVec3{world.x - o.x, world.y - o.y, world.z - o.z}; };
  const DVec3 deck{(B.x - o.x + 45) * kTickM, (4 - o.y) * kTickM, (B.z - o.z + 40) * kTickM};  // beside the bench, on the floor
  Activity act;
  act.aboard = vid;
  // You ride along where you stand (the client does this as you walk about).
  auto ride = [&](float seconds, bool atHelm) {
    for (float s = 0; s < seconds; s += 0.05f) {
      DVec3 feet = v->toWorld(deck);
      if (atHelm) w.helmSpot(vid, feet);
      pl.pos = feet;
      w.tick(0.05f, act);
    }
  };
  ride(15, false);
  const double floor = v->toWorld({(B.x - o.x) * kTickM, -o.y * kTickM, (B.z - o.z) * kTickM}).y;
  std::printf("  launched %d parts, %.0f kg: floor %.2f m under the sea, flooded %.2f\n", parts, v->stats().massKg, -floor, v->flooded());
  CHECK(floor < 0.05 && floor > -0.8);
  CHECK(!v->capsized() && v->flooded() < 0.05f && !v->aground());

  // A workbench on its floor: it rides aboard and weighs the boat down.
  const double before = v->stats().massKg;
  const int bench = slotOf(w, item("pb:workbench"));
  const IVec3 bl0 = local({B.x + 10, 4, B.z + 10});
  const CellPos benchCell{bl0.x / 10, bl0.y / 4, bl0.z / 10};
  CHECK(!w.canPlaceStationOn(vid, bench, {benchCell.x, benchCell.y + 6, benchCell.z}, 1).ok);  // in the air
  CHECK(!w.canPlaceStationOn(vid, bench, benchCell, 0).ok);                                    // into the wall
  const Result placed = w.placeStationOn(vid, bench, benchCell, 1);
  CHECK(placed.ok);
  if (!placed.ok) std::printf("  can't place the workbench: %s\n", placed.message.c_str());
  CHECK(!w.stations().empty() && w.stations().back().vessel == vid);
  CHECK(v->stats().massKg > before + 50);
  const std::uint32_t benchId = w.stations().empty() ? 0 : w.stations().back().id;
  ride(5, false);
  if (const Station* st = w.station(benchId)) {
    const DVec3 c = w.stationCenter(*st);
    CHECK(std::hypot(c.x - v->middle().x, c.z - v->middle().z) < v->radius());
    // You can aim at it from on deck.
    std::uint32_t hitId = 0;
    double ht = 0;
    const DVec3 eye{pl.pos.x, pl.pos.y + 1.6, pl.pos.z};
    const DVec3 d{c.x - eye.x, c.y - eye.y, c.z - eye.z};
    const double dl = std::hypot(d.x, d.y, d.z);
    CHECK(w.raycastStation(eye, {d.x / dl, d.y / dl, d.z / dl}, 6, hitId, ht) && hitId == benchId);
  }

  // Building aboard: a brick on the port wall, and back off again.
  PartInstance extra;
  extra.def = brick;
  extra.material = wood;
  extra.pos = local({B.x, top, B.z + 50});
  const Result put = w.placePartOn(vid, extra);
  CHECK(put.ok);
  if (!put.ok) std::printf("  can't build aboard: %s\n", put.message.c_str());
  CHECK(int(v->scene().partCount()) == parts + 1 && pl.inv.partCount(brick, wood) == 3);
  extra.pos.y += 40;  // floating
  CHECK(!w.canPlacePartOn(vid, extra).ok);
  PartId added = 0;
  for (const PartInstance& p : v->scene().parts()) added = std::max(added, p.id);
  CHECK(w.dismantleFrom(vid, added).ok && pl.inv.partCount(brick, wood) == 4 && int(v->scene().partCount()) == parts);
  // What you stand on, seen from the world: the floor is under your feet.
  double under = 0;
  const DVec3 feet = v->toWorld(deck);
  CHECK(w.vesselSolid({feet.x - 0.08, feet.y - 0.1, feet.z - 0.08}, {feet.x + 0.08, feet.y + 0.05, feet.z + 0.08}, &under));
  CHECK(std::fabs(under - feet.y) < 0.1);
  CHECK(!w.vesselSolid({feet.x - 0.08, feet.y + 0.3, feet.z - 0.08}, {feet.x + 0.08, feet.y + 1.5, feet.z + 0.08}));

  // The helm: row out, then steer.
  CHECK(w.takeHelm(vid).ok && w.helm() == vid);
  const DVec3 start = v->middle(), fwd = v->forward();
  w.steer({0, 1, false});
  ride(8, true);
  const DVec3 end = v->middle();
  const double ahead = (end.x - start.x) * fwd.x + (end.z - start.z) * fwd.z;
  std::printf("  rowed %.1f m in 8 s (%.2f m/s now)\n", ahead, v->speed());
  CHECK(ahead > 5 && v->speed() > 1);
  const double heading = v->heading();
  w.steer({1, 1, false});
  ride(4, true);
  double turned = v->heading() - heading;
  while (turned > 3.14159265358979) turned -= 2 * 3.14159265358979;
  while (turned < -3.14159265358979) turned += 2 * 3.14159265358979;
  std::printf("  tiller to starboard for 4 s: turned %.2f rad\n", turned);
  CHECK(turned < -0.3);
  w.leaveHelm();
  CHECK(w.helm() == 0 && v->helm.row == 0 && v->helm.rudder == 0);

  // The anchor.
  const Result down = w.toggleAnchor(vid);
  CHECK(down.ok && v->anchored);
  if (!down.ok) std::printf("  anchor: %s\n", down.message.c_str());
  ride(10, false);
  DVec3 h;
  v->hawse(h);
  CHECK(std::hypot(h.x - v->anchorAt.x, h.z - v->anchorAt.z) < 6);

  // Saved and loaded: the boat where it was, with its parts, its anchor down and the workbench aboard.
  const std::string dir = "build/test_vessels";
  std::filesystem::remove_all(dir);
  std::string errors;
  CHECK(w.save(dir, errors));
  CHECK(std::filesystem::exists(dir + "/vessels/v" + std::to_string(vid) + ".pbb"));
  WorldInfo info2;
  CHECK(SurvivalWorld::readInfo(dir, info2, nullptr, errors));
  SurvivalWorld w2(g_rules, g_features, info2);
  CHECK(w2.load(dir, errors));
  if (!errors.empty()) std::printf("load: %s\n", errors.c_str());
  const Vessel* v2 = w2.vessel(vid);
  CHECK(v2 && w2.vessels().size() == 1);
  if (v2) {
    CHECK(v2->scene().partCount() == v->scene().partCount() && v2->anchored);
    CHECK(std::hypot(v2->pos.x - v->pos.x, v2->pos.y - v->pos.y, v2->pos.z - v->pos.z) < 1e-6);
    CHECK(std::fabs(v2->stats().massKg - v->stats().massKg) < 1e-6);
  }
  const Station* st2 = w2.station(benchId);
  CHECK(st2 && st2->vessel == vid);
  // A vessel taken apart to the last part is gone, its file with it at the next save.
  const Result picked = w.pickUpStation(benchId);
  CHECK(picked.ok);
  if (!picked.ok) std::printf("  can't pick up the bench: %s\n", picked.message.c_str());
  for (const PartInstance& p : std::vector<PartInstance>(v->scene().parts())) {
    pl.pos = v->ticksToWorld({double(p.pos.x), double(p.pos.y), double(p.pos.z)});
    w.dismantleFrom(vid, p.id);
  }
  CHECK(w.vessels().empty() && w.vessel(vid) == nullptr);
  errors.clear();
  CHECK(w.save(dir, errors));
  CHECK(!std::filesystem::exists(dir + "/vessels/v" + std::to_string(vid) + ".pbb"));
}

// A tool digs a patch up to 5x5 across the face: the cells the same tool digs, open on that side.
static void testFarming() {
  WorldInfo info;
  info.gen.seed = 4;
  info.gen.generatorVersion = 2;
  SurvivalWorld w(g_rules, g_features, info);
  w.startNew();
  Player& pl = w.player();
  world::Terrain& t = w.terrain();
  using world::Mat;
  for (ItemStack& s : pl.inv.slots) s = {};
  // Skill levels: the first comes quickly, the tenth takes long.
  CHECK(skillLevel(0) == 0 && skillLevel(19.9f) == 0 && skillLevel(20) == 1 && skillLevel(500) == 5 && skillLevel(2000) == 10 && skillLevel(1e6f) == 10);
  CHECK(skillNextLevelXp(0) == 20 && skillNextLevelXp(4) == 500);
  // A plot's crop has an id of its own, never a scattered feature's.
  CHECK(SurvivalWorld::isCropFeature(SurvivalWorld::cropFeatureId(SurvivalWorld::plotKey(10, 12))));
  CHECK(SurvivalWorld::isCropFeature(SurvivalWorld::cropFeatureId(SurvivalWorld::plotKey(-10, -12))));
  CHECK(SurvivalWorld::isCropFeature(SurvivalWorld::cropFeatureId(SurvivalWorld::plotKey(-1, 300000000))));
  CHECK(!SurvivalWorld::isCropFeature(SurvivalWorld::plotKey(10, 12)));
  CHECK(!SurvivalWorld::isCropFeature((std::uint64_t(std::uint32_t(-5)) << 32) | std::uint32_t(7)));
  CHECK(SurvivalWorld::plotKey(7, -3) == SurvivalWorld::plotKey(6, -4));

  // A level patch of dirt, raised clear of the ground, in high summer.
  const std::int64_t px = std::int64_t(std::floor(pl.pos.x / world::kCellM)), pz = std::int64_t(std::floor(pl.pos.z / world::kCellM));
  const std::int64_t cx = px + 6, cz = pz, top = std::int64_t(std::floor(pl.pos.y / kPlateM)) + 12;
  for (std::int64_t x = cx - 5; x <= cx + 5; ++x)
    for (std::int64_t z = cz - 5; z <= cz + 5; ++z)
      for (std::int64_t y = top - 4; y <= top + 3; ++y)
        t.setCell(x, y, z, std::abs(x - cx) <= 4 && std::abs(z - cz) <= 4 && y <= top && y >= top - 3 ? Mat::Dirt : Mat::Air);
  w.setTime(w.daySeconds() * (info.seasonDays * 1.5 + 0.4));
  pl.pos = {(cx - 3 + 0.5) * world::kCellM, (top + 1) * kPlateM, (cz + 0.5) * world::kCellM};
  const CellPos aim{cx, top, cz};
  const DVec3 mid{(cx + 1) * world::kCellM, (top + 1) * kPlateM, (cz + 1) * world::kCellM};
  const int today = int(std::floor(w.time() / w.daySeconds()));
  const float mean = w.dailyMeanAt(mid, today);
  std::printf("  farm: summer day mean %.1f C (low %.1f)\n", mean, w.dailyLowAt(mid, today));

  // Tilling needs a hoe; it turns the even-aligned 2 x 2 round the aimed cell.
  CHECK(!w.canTill(aim).ok && w.canTill(aim).message == "Needs a hoe");
  pl.inv.add(item("pb:wooden_hoe"), 1);
  float secs = 0;
  CHECK(w.canTill(aim, &secs).ok && secs > 1 && secs < 6);
  CHECK(!w.canTill({cx, top - 1, cz}).ok);  // not the top of the ground
  CHECK(w.till(aim).ok);
  const Plot* plot = w.plotAt(aim);
  CHECK(plot != nullptr);
  if (!plot) return;
  const CellPos corner = plot->cell;
  CHECK(corner.y == top && corner.x % 2 == 0 && corner.z % 2 == 0 && corner.x <= cx && corner.x + 1 >= cx);
  for (int dx = 0; dx < 2; ++dx)
    for (int dz = 0; dz < 2; ++dz) CHECK(t.cell(corner.x + dx, top, corner.z + dz) == Mat::Tilled);
  CHECK(plot->bare() && std::abs(plot->fertility - 60) < 0.01f && !plot->nearWater);
  CHECK(w.plotAt({corner.x + 1, top + 1, corner.z + 1}) == plot);  // the layer above counts too
  CHECK(!w.canTill(aim).ok && w.canTill(aim).message == "Already tilled");
  CHECK(w.skillXp(Skill::Farming) == 3);
  CHECK(w.plotText(*plot).find("Tilled earth") == 0);

  // Sowing: a seed, on tilled earth, when it's warm enough.
  const ItemIndex wheat = item("pb:wheat");
  pl.inv.add(wheat, 3);
  const int seedSlot = slotOf(w, wheat);
  CHECK(!w.canSow({cx + 3, top, cz + 3}, seedSlot).ok);  // not tilled
  CHECK(!w.canSow(aim, pl.inv.bestTool("hoe")).ok);      // a hoe isn't a seed
  CHECK(w.canSow(aim, seedSlot).ok);
  CHECK(w.sow(aim, seedSlot).ok);
  CHECK(pl.inv.count(wheat) == 2);
  CHECK(!plot->bare() && g_rules.crop(plot->crop).id == "wheat");
  CHECK(!w.canSow(aim, seedSlot).ok);  // taken
  // The crop stands as a feature of the plot: found by id, listed with the chunk, not yet reapable.
  const std::uint64_t cropId = SurvivalWorld::cropFeatureId(SurvivalWorld::plotKey(cx, cz));
  world::Feature cf;
  CHECK(w.findFeature(cropId, cf) && cf.id == cropId && g_features.def(cf.def).crop && g_features.def(cf.def).id == "crop_wheat_0");
  CHECK(std::abs(cf.x - mid.x) < 1e-6 && std::abs(cf.z - mid.z) < 1e-6);
  {
    std::vector<world::Feature> fs;
    w.standingFeatures(floorDiv(cx, world::kChunkCells), floorDiv(cz, world::kChunkCells), fs);
    CHECK(std::count_if(fs.begin(), fs.end(), [&](const world::Feature& f) { return f.id == cropId; }) == 1);
  }
  const Result unripe = w.canHarvest(cropId);
  CHECK(!unripe.ok && unripe.message.find("days to go") != std::string::npos);

  // Dry earth grows nothing; a pot of water wets it for two days (wheat).
  runFor(w, float(w.daySeconds()) + 1);
  pl.needs = Needs{};
  CHECK(plot->growth == 0 && plot->dryDays == 1);
  const ItemIndex pot = item("pb:pot_of_water"), emptyPot = item("pb:fired_pot");
  pl.inv.add(pot, 1);
  CHECK(!w.canWater(aim, seedSlot).ok);
  CHECK(w.canWater(aim, slotOf(w, pot)).ok);
  CHECK(w.water(aim, slotOf(w, pot)).ok);
  CHECK(plot->water == 2 && plot->dryDays == 0 && t.cell(corner.x, top, corner.z) == Mat::TilledWet);
  CHECK(pl.inv.count(pot) == 0 && pl.inv.count(emptyPot) == 1);
  CHECK(w.plotText(*plot).find("watered") != std::string::npos);

  // Watered every day, it ripens in its twelve days (when the days are warm enough).
  const int days = g_rules.crop(plot->crop).days;
  int warm = 0;
  for (int d = 0; d < days + 4 && !plot->ripe(); ++d) {
    pl.inv.add(pot, 1);
    w.water(aim, slotOf(w, pot));
    const int di = int(std::floor(w.time() / w.daySeconds()));
    if (w.dailyMeanAt(mid, di) >= 5) ++warm;
    runFor(w, float(w.daySeconds()) + 1);
    pl.needs = Needs{};
  }
  std::printf("  farm: wheat ripe after %d warm days: growth %.2f, %s\n", warm, plot->growth, w.plotText(*plot).c_str());
  CHECK(plot->ripe());
  CHECK(warm <= days + 1);
  CHECK(w.findFeature(cropId, cf) && g_features.def(cf.def).id == "crop_wheat_3");
  CHECK(w.canHarvest(cropId).ok);
  const int before = pl.inv.count(wheat), straw = pl.inv.count(item("pb:straw"));
  const float fert = plot->fertility;
  CHECK(w.harvest(cropId).ok);
  // Grain comes in as sheaves (to thresh for grain and straw) and a little loose grain to sow.
  CHECK(pl.inv.count(wheat) >= before + 1 && pl.inv.count(wheat) <= before + 2);
  CHECK(pl.inv.count(item("pb:wheat_sheaf")) >= 2 && pl.inv.count(item("pb:wheat_sheaf")) <= 3);
  CHECK(pl.inv.count(item("pb:straw")) == straw);
  CHECK(plot->bare() && plot->fertility < fert && plot->fertility > fert - 26);
  CHECK(!w.findFeature(cropId, cf));
  CHECK(w.skillXp(Skill::Farming) >= 9);

  // Left dry, a crop dies in three days; a dead crop is cleared by hand and the plot can be sown again.
  for (ItemStack& s : pl.inv.slots)
    if (!s.empty() && s.item == pot) s = {};
  CHECK(w.sow(aim, slotOf(w, wheat)).ok);
  for (int d = 0; d < 4; ++d) {
    runFor(w, float(w.daySeconds()) + 1);
    pl.needs = Needs{};
  }
  CHECK(plot->dead);
  CHECK(w.findFeature(cropId, cf) && cf.leaves == world::LeafStage::Bare);
  const Result clear = w.canHarvest(cropId);
  CHECK(clear.ok && clear.message.find("Clear the dead") == 0);
  const int had = pl.inv.count(wheat);
  CHECK(w.harvest(cropId).ok && pl.inv.count(wheat) == had && plot->bare());

  // Saving keeps plots and skills.
  CHECK(w.sow(aim, slotOf(w, wheat)).ok);
  const std::string dir = "build/test_farm";
  std::filesystem::remove_all(dir);
  std::string errors;
  CHECK(w.save(dir, errors));
  WorldInfo info2;
  double t2 = 0;
  CHECK(SurvivalWorld::readInfo(dir, info2, &t2, errors));
  SurvivalWorld w2(g_rules, g_features, info2);
  CHECK(w2.load(dir, errors));
  if (!errors.empty()) std::printf("farm load: %s\n", errors.c_str());
  CHECK(w2.plots().size() == 1);
  const Plot* p2 = w2.plotAt(aim);
  CHECK(p2 && !p2->bare() && g_rules.crop(p2->crop).id == "wheat" && std::abs(p2->fertility - plot->fertility) < 0.01f && p2->day == plot->day);
  CHECK(std::abs(w2.skillXp(Skill::Farming) - w.skillXp(Skill::Farming)) < 0.01f);
  CHECK(w2.terrain().cell(corner.x, top, corner.z) == Mat::Tilled);

  // Digging a plot out ends it; what's left of its earth is dirt again.
  pl.inv.add(item("pb:wooden_shovel"), 1);
  CHECK(w.dig({corner.x, top, corner.z}, Dir::PosY, true).ok);
  CHECK(w.plotAt(aim) == nullptr && w.plots().empty());
  CHECK(t.cell(corner.x, top, corner.z) == Mat::Air && t.cell(corner.x + 1, top, corner.z + 1) == Mat::Dirt);
  CHECK(w.skillXp(Skill::Mining) > 0);
}

// From field to table (0.19.1): a sickle reaps the grain on the plots beside the one aimed at; compost feeds a plot;
// sheaves are threshed with a flail, grain ground at a quern, flour baked in a lit bread oven, cabbage fermented in a
// crock; straw composts and bundles into hay; salt flats give salt by hand.
static void testFieldToTable() {
  WorldInfo info;
  info.gen.seed = 4;
  info.gen.generatorVersion = 2;
  SurvivalWorld w(g_rules, g_features, info, &g_species);
  w.startNew();
  Player& pl = w.player();
  world::Terrain& t = w.terrain();
  using world::Mat;
  for (ItemStack& s : pl.inv.slots) s = {};
  // A level patch of dirt in high summer, big enough for a 3 x 3 of plots.
  const std::int64_t px = std::int64_t(std::floor(pl.pos.x / world::kCellM)), pz = std::int64_t(std::floor(pl.pos.z / world::kCellM));
  const std::int64_t cx = px + 7, cz = pz, top = std::int64_t(std::floor(pl.pos.y / kPlateM)) + 12;
  for (std::int64_t x = cx - 7; x <= cx + 7; ++x)
    for (std::int64_t z = cz - 7; z <= cz + 7; ++z)
      for (std::int64_t y = top - 4; y <= top + 3; ++y)
        t.setCell(x, y, z, std::abs(x - cx) <= 6 && std::abs(z - cz) <= 6 && y <= top && y >= top - 3 ? Mat::Dirt : Mat::Air);
  w.setTime(w.daySeconds() * (info.seasonDays * 1.5 + 0.4));
  const std::int64_t x0 = floorDiv(cx, 2) * 2 - 2, z0 = floorDiv(cz, 2) * 2 - 2;  // the 3 x 3 of plots' corner
  pl.pos = {(x0 - 1.5) * world::kCellM, (top + 1) * kPlateM, (z0 + 3) * world::kCellM};
  const ItemIndex wheat = item("pb:wheat"), sheaf = item("pb:wheat_sheaf"), pot = item("pb:pot_of_water");
  pl.inv.add(item("pb:wooden_hoe"), 1);
  pl.inv.add(wheat, 9);
  int tilled = 0, sown = 0;
  for (int i = 0; i < 3; ++i)
    for (int k = 0; k < 3; ++k) {
      const CellPos c{x0 + 2 * i, top, z0 + 2 * k};
      pl.pos = {(c.x - 1.5) * world::kCellM, (top + 1) * kPlateM, (c.z + 1) * world::kCellM};
      tilled += w.till(c).ok;
      sown += w.sow(c, slotOf(w, wheat)).ok;
    }
  CHECK(tilled == 9 && sown == 9);
  pl.pos = {(x0 + 3) * world::kCellM, (top + 1) * kPlateM, (z0 + 3) * world::kCellM};  // in the middle, in reach of all
  const auto plotAt = [&](int i, int k) { return w.plotAt({x0 + 2 * i, top, z0 + 2 * k}); };
  // Water them all every day until every one is ripe.
  int days = 0;
  auto allRipe = [&] {
    for (int i = 0; i < 3; ++i)
      for (int k = 0; k < 3; ++k)
        if (!plotAt(i, k)->ripe()) return false;
    return true;
  };
  for (; days < 20 && !allRipe(); ++days) {
    for (int i = 0; i < 3; ++i)
      for (int k = 0; k < 3; ++k) {
        pl.inv.add(pot, 1);
        w.water({x0 + 2 * i, top, z0 + 2 * k}, slotOf(w, pot));
      }
    for (ItemStack& s : pl.inv.slots)
      if (!s.empty() && (s.item == item("pb:fired_pot") || s.item == pot)) s = {};
    runFor(w, float(w.daySeconds()) + 1);
    pl.needs = Needs{};
  }
  std::printf("  field: nine plots of wheat ripe after %d days\n", days);
  CHECK(allRipe());
  // With a knife the middle plot alone is reaped; with a sickle, all nine, each wearing the sickle a use.
  const std::uint64_t midId = SurvivalWorld::cropFeatureId(SurvivalWorld::plotKey(x0 + 2, z0 + 2));
  pl.inv.add(item("pb:flint_knife"), 1);
  Result can = w.canHarvest(midId);
  CHECK(can.ok && can.message.find("Reap the wheat (") == 0);
  pl.inv.add(item("pb:flint_sickle"), 1);
  const int sickle = slotOf(w, item("pb:flint_sickle"));
  const float uses = pl.inv.slots[std::size_t(sickle)].durability;
  float secs = 0;
  can = w.canHarvest(midId, &secs);
  CHECK(can.ok && can.message.find("Reap the wheat and 8 more") == 0 && secs < 2);
  Result r = w.harvest(midId);
  CHECK(r.ok && r.message.find("(9 plots)") != std::string::npos);
  int bare = 0;
  for (int i = 0; i < 3; ++i)
    for (int k = 0; k < 3; ++k) bare += plotAt(i, k)->bare();
  CHECK(bare == 9);
  CHECK(pl.inv.count(sheaf) >= 18 && pl.inv.count(sheaf) <= 27);
  CHECK(pl.inv.count(wheat) >= 9 && pl.inv.count(wheat) <= 18);
  CHECK(pl.inv.slots[std::size_t(sickle)].durability <= uses - 8);
  CHECK(w.skillXp(Skill::Farming) >= 9 * 3 + 9 + 9 * 5);

  // Compost feeds a worn plot, up to the cap; only compost, only on a plot.
  const Plot* mid = plotAt(1, 1);
  const float fert = mid->fertility;
  CHECK(fert < 60);
  const ItemIndex compost = item("pb:compost");
  CHECK(!w.canFertilize({x0 + 2, top, z0 + 2}, sickle).ok);
  pl.inv.add(compost, 3);
  const CellPos midCell{x0 + 2, top, z0 + 2};
  CHECK(!w.canFertilize({cx + 6, top, cz + 6}, slotOf(w, compost)).ok);
  CHECK(w.fertilize(midCell, slotOf(w, compost)).ok);
  CHECK(std::abs(mid->fertility - (fert + SurvivalWorld::kCompostFertility)) < 0.01f && pl.inv.count(compost) == 2);
  CHECK(w.fertilize(midCell, slotOf(w, compost)).ok && w.fertilize(midCell, slotOf(w, compost)).ok);
  CHECK(mid->fertility == 100 && pl.inv.count(compost) == 0);
  pl.inv.add(compost, 1);
  r = w.canFertilize(midCell, slotOf(w, compost));
  CHECK(!r.ok && r.message == "The earth is as rich as it gets");

  // Threshing: a flail on a threshing floor parts a sheaf into grain and straw.
  pl.inv.add(item("pb:threshing_floor"), 1);
  const std::uint32_t floor = placeNearby(w, slotOf(w, item("pb:threshing_floor")));
  CHECK(floor != 0);
  if (!floor) return;
  const int sheaves = pl.inv.count(sheaf), grain = pl.inv.count(wheat);
  r = w.queue(floor, proc("thresh_wheat"), 2);
  CHECK(!r.ok && r.message.find("flail") != std::string::npos);
  pl.inv.add(item("pb:flail"), 1);
  const int flail = slotOf(w, item("pb:flail"));
  const float flailUses = pl.inv.slots[std::size_t(flail)].durability;
  CHECK(w.queue(floor, proc("thresh_wheat"), 2).ok);
  runFor(w, 2 * 4 / w.stationSpeed(*w.station(floor)) + 2);
  CHECK(w.takeOutput(floor).ok);
  CHECK(pl.inv.count(sheaf) == sheaves - 2 && pl.inv.count(wheat) == grain + 4 && pl.inv.count(item("pb:straw")) == 2);
  CHECK(pl.inv.slots[std::size_t(flail)].durability < flailUses);

  // Grinding at a quern, then baking in a lit bread oven.
  pl.inv.add(item("pb:quern"), 1);
  const std::uint32_t quern = placeNearby(w, slotOf(w, item("pb:quern")));
  CHECK(quern != 0);
  if (!quern) return;
  CHECK(w.queue(quern, proc("grind_wheat"), 2).ok);
  runFor(w, 2 * 8 / w.stationSpeed(*w.station(quern)) + 2);
  CHECK(w.takeOutput(quern).ok);
  const ItemIndex flour = item("pb:wheat_flour");
  CHECK(pl.inv.count(flour) == 4 && pl.inv.count(wheat) == grain + 4 - 6);
  pl.inv.add(item("pb:bread_oven"), 1);
  const std::uint32_t oven = placeNearby(w, slotOf(w, item("pb:bread_oven")));
  CHECK(oven != 0);
  if (!oven) return;
  pl.inv.add(pot, 1);
  std::string why;
  CHECK(!w.stationWorking(*w.station(oven), &why) && why == "Needs fuel");  // an oven bakes only while it's lit
  pl.inv.add(item("pb:log"), 2);
  CHECK(w.addFuel(oven, slotOf(w, item("pb:log")), 2).ok && w.setLit(oven, true).ok);
  CHECK(w.stationWorking(*w.station(oven), &why));
  CHECK(w.queue(oven, proc("bake_bread"), 1).ok);
  runFor(w, 20 / w.stationSpeed(*w.station(oven)) + 2);
  CHECK(w.takeOutput(oven).ok);
  const ItemIndex bread = item("pb:bread");
  CHECK(pl.inv.count(bread) == 2 && pl.inv.count(flour) == 1 && pl.inv.count(item("pb:fired_pot")) == 1);
  CHECK(g_rules.item(bread).isFood && g_rules.item(bread).food.hunger > g_rules.item(item("pb:flatbread")).food.hunger);
  pl.needs.hunger = 50;
  CHECK(w.consume(slotOf(w, bread)).ok && pl.needs.hunger > 70);

  // Sauerkraut in a crock (a knife to shred the cabbage), straw composted at a heap, hay for the animals.
  pl.inv.add(item("pb:crock"), 1);
  const std::uint32_t crock = placeNearby(w, slotOf(w, item("pb:crock")));
  CHECK(crock != 0);
  if (!crock) return;
  pl.inv.add(item("pb:cabbage"), 2);
  pl.inv.add(item("pb:salt"), 1);
  CHECK(w.queue(crock, proc("ferment_sauerkraut"), 1).ok);
  runFor(w, 240 / w.stationSpeed(*w.station(crock)) + 2);
  CHECK(w.takeOutput(crock).ok);
  const ItemIndex kraut = item("pb:sauerkraut");
  CHECK(pl.inv.count(kraut) == 3 && g_rules.item(kraut).shelf >= 60 && g_rules.item(kraut).food.nourishes());
  pl.inv.add(item("pb:compost_heap"), 1);
  const std::uint32_t heap = placeNearby(w, slotOf(w, item("pb:compost_heap")));
  CHECK(heap != 0);
  if (!heap) return;
  pl.inv.add(item("pb:straw"), 5);
  pl.inv.add(item("pb:leaves"), 1);
  CHECK(w.queue(heap, proc("compost_straw"), 1).ok);
  runFor(w, 90 / w.stationSpeed(*w.station(heap)) + 2);
  CHECK(w.takeOutput(heap).ok);
  CHECK(pl.inv.count(compost) == 3 && pl.inv.count(item("pb:straw")) == 4);
  pl.inv.add(item("pb:cordage"), 1);
  CHECK(w.queue(0, proc("bundle_hay"), 1).ok);
  runFor(w, 5);
  CHECK(pl.inv.count(item("pb:hay")) == 2 && pl.inv.count(item("pb:straw")) == 0);
  bool grazer = false;
  for (const auto& d : g_species.defs()) grazer = grazer || d.eats("pb:hay");
  CHECK(grazer);

  // Salt flats: a mineral feature of dry country, gathered by hand for salt.
  const int sf = g_features.find("salt_flat");
  CHECK(sf >= 0);
  if (sf >= 0) {
    const world::FeatureDef& d = g_features.def(sf);
    CHECK(d.mineral && d.tool == "hand" && d.drops.size() == 1 && d.drops[0].item == "pb:salt" && d.regrowDays > 0);
    CHECK(std::any_of(d.density.begin(), d.density.end(), [](float v) { return v > 0; }));
  }
}

static void testAreaDig() {
  WorldInfo info;
  info.gen.seed = 4;
  info.gen.generatorVersion = 2;
  SurvivalWorld w(g_rules, g_features, info);
  w.startNew();
  Player& pl = w.player();
  world::Terrain& t = w.terrain();
  using world::Mat;
  for (ItemStack& s : pl.inv.slots) s = {};
  // A block of dirt 9x9 studs and 4 plates thick, raised clear of the ground and whatever grows on it.
  const std::int64_t px = std::int64_t(std::floor(pl.pos.x / world::kCellM)), pz = std::int64_t(std::floor(pl.pos.z / world::kCellM));
  const std::int64_t cx = px + 6, cz = pz, top = std::int64_t(std::floor(pl.pos.y / kPlateM)) + 12;
  const auto reset = [&] {
    for (std::int64_t x = cx - 6; x <= cx + 6; ++x)
      for (std::int64_t z = cz - 6; z <= cz + 6; ++z)
        for (std::int64_t y = top - 6; y <= top + 3; ++y)
          t.setCell(x, y, z, std::abs(x - cx) <= 4 && std::abs(z - cz) <= 4 && y <= top && y >= top - 3 ? Mat::Dirt : Mat::Air);
  };
  const auto count = [&](CellPos c, Dir face, bool one = false) { return int(w.digCells(c, face, one).size()); };
  reset();
  const CellPos mid{cx, top, cz};

  // By hand, one cell.
  CHECK(count(mid, Dir::PosY) == 1);
  float hand = 0;
  CHECK(w.canDig(mid, Dir::PosY, false, &hand).ok && hand > 0);

  // A shovel: the full 5x5 on top, centred on the aimed cell, which comes first.
  pl.inv.add(item("pb:wooden_shovel"), 1);
  const int shovel = pl.inv.bestTool("shovel");
  CHECK(shovel >= 0);
  std::vector<CellPos> cells = w.digCells(mid, Dir::PosY);
  CHECK(cells.size() == 25 && cells.front() == mid);
  bool square = true;
  for (const CellPos& c : cells) square = square && c.y == top && std::abs(c.x - cx) <= 2 && std::abs(c.z - cz) <= 2;
  CHECK(square);
  // Sneaking, just the one; the old calls dig one too.
  CHECK(count(mid, Dir::PosY, true) == 1);
  // Five single digs' time for twenty-five cells.
  float one = 0, area = 0;
  std::vector<CellPos> shown;
  CHECK(w.canDig(mid, Dir::PosY, true, &one).ok);
  const Result can = w.canDig(mid, Dir::PosY, false, &area, &shown);
  CHECK(can.ok && shown.size() == 25 && can.message.find("25 studs") != std::string::npos);
  CHECK(std::abs(area - 5 * one) < 1e-3f && one < hand);
  // A single dig at the corner, then the patch: five times the tiredness and the wear.
  const ItemIndex dirt = g_rules.digItem(Mat::Dirt);
  pl.needs.stamina = 100;
  float dur = pl.inv.slots[std::size_t(shovel)].durability;
  CHECK(w.dig({cx + 4, top, cz + 4}, Dir::PosY, true).ok);
  const float wearOne = dur - pl.inv.slots[std::size_t(shovel)].durability;
  CHECK(wearOne > 0 && std::abs(pl.needs.stamina - 97) < 1e-3f && pl.inv.count(dirt) == 1);
  pl.needs.stamina = 100;
  dur = pl.inv.slots[std::size_t(shovel)].durability;
  Result r = w.dig(mid, Dir::PosY);
  std::printf("  dug a patch: %s\n", r.message.c_str());
  CHECK(r.ok && r.message.find("+ 25 ") != std::string::npos);
  CHECK(pl.inv.count(dirt) == 26);
  CHECK(std::abs(pl.needs.stamina - 85) < 1e-3f);
  CHECK(std::abs((dur - pl.inv.slots[std::size_t(shovel)].durability) - 5 * wearOne) < 1e-3f);
  bool gone = true;
  for (const CellPos& c : cells) gone = gone && t.cell(c.x, c.y, c.z) == Mat::Air;
  CHECK(gone && t.cell(cx + 3, top, cz) == Mat::Dirt);
  // The layer below: only where it's open on top.
  CHECK(count({cx - 2, top - 1, cz - 2}, Dir::PosY) == 9);

  // At the corner of the block the patch is cut short.
  reset();
  CHECK(count({cx + 4, top, cz + 4}, Dir::PosY) == 9);
  // A cell with something on top of it is buried: left alone.
  t.setCell(cx + 2, top + 1, cz, Mat::Dirt);
  CHECK(count(mid, Dir::PosY) == 24);

  // Mixed ground: each tool takes only its own work, and only what it can break.
  reset();
  t.setCell(cx, top, cz, Mat::Stone);
  t.setCell(cx - 1, top, cz, Mat::Stone);
  t.setCell(cx + 1, top, cz, Mat::Basalt);
  CHECK(count({cx, top, cz + 1}, Dir::PosY) == 22);  // the shovel leaves the rock
  pl.inv.add(item("pb:stone_pick"), 1);
  CHECK(count(mid, Dir::PosY) == 2);  // the stone, not the basalt or the earth
  const int pick = pl.inv.bestTool("pick");
  pl.inv.slots[std::size_t(pick)] = {};
  pl.inv.add(item("pb:copper_pick"), 1);
  CHECK(count(mid, Dir::PosY) == 3);
  r = w.dig(mid, Dir::PosY);
  CHECK(r.ok && t.cell(cx + 1, top, cz) == Mat::Air && t.cell(cx, top, cz + 1) == Mat::Dirt);

  // Into the side of the block: five across and as many plates as there are, here four.
  reset();
  cells = w.digCells({cx + 4, top - 1, cz}, Dir::PosX);
  CHECK(cells.size() == 20);
  bool wall = true;
  for (const CellPos& c : cells) wall = wall && c.x == cx + 4 && c.y >= top - 3 && c.y <= top && std::abs(c.z - cz) <= 2;
  CHECK(wall);
  CHECK(w.dig({cx + 4, top - 1, cz}, Dir::PosX).ok && t.cell(cx + 4, top, cz + 2) == Mat::Air && t.cell(cx + 3, top, cz) == Mat::Dirt);
}

// Orchards (0.20): perennials grow to grown, then set fruit in season, year after year; picking leaves the plant.
static void testOrchards() {
  WorldInfo info;
  info.gen.seed = 4;
  info.gen.generatorVersion = 2;
  SurvivalWorld w(g_rules, g_features, info, &g_species);
  w.startNew();
  Player& pl = w.player();
  world::Terrain& t = w.terrain();
  using world::Mat;
  for (ItemStack& s : pl.inv.slots) s = {};
  // The data: nine perennials, each with a planter that is an item, fruit seasons, and the fruit as its first yield.
  int perennials = 0;
  for (const CropDef& c : g_rules.crops()) {
    if (!c.perennial) continue;
    ++perennials;
    CHECK(c.fruitSeasons != 0 && c.seed != kNoItem && !c.yields.empty() && g_rules.item(c.yields.front().item).food.hunger > 0);
    CHECK(g_features.find(c.stages[0]) >= 0 && g_features.find(c.stages[3]) >= 0);
  }
  CHECK(perennials == 9);
  const CropIndex grape = g_rules.findCrop("grapes"), apple = g_rules.findCrop("apple"), peach = g_rules.findCrop("peach");
  CHECK(grape != kNoCrop && apple != kNoCrop && peach != kNoCrop);
  CHECK(g_rules.crop(apple).chill && !g_rules.crop(grape).chill && g_rules.crop(peach).lateFrost);
  // Wild fruit trees drop their fruit in season and a sapling.
  const int appleTree = g_features.find("apple_tree");
  CHECK(appleTree >= 0);
  if (appleTree >= 0) {
    const world::FeatureDef& d = g_features.def(appleTree);
    bool fruit = false, sapling = false;
    for (const auto& dr : d.drops) {
      if (dr.item == "pb:apples") fruit = dr.seasons != 0 && dr.seasons != world::kAllSeasons;
      if (dr.item == "pb:apple_sapling") sapling = true;
    }
    CHECK(fruit && sapling && d.tool == "hand" && d.regrowDays > 0);
  }

  // A level patch of dirt, raised clear of the ground, at the start of summer.
  const std::int64_t px = std::int64_t(std::floor(pl.pos.x / world::kCellM)), pz = std::int64_t(std::floor(pl.pos.z / world::kCellM));
  const std::int64_t cx = px + 7, cz = pz, top = std::int64_t(std::floor(pl.pos.y / kPlateM)) + 12;
  for (std::int64_t x = cx - 7; x <= cx + 7; ++x)
    for (std::int64_t z = cz - 7; z <= cz + 7; ++z)
      for (std::int64_t y = top - 4; y <= top + 3; ++y)
        t.setCell(x, y, z, std::abs(x - cx) <= 6 && std::abs(z - cz) <= 6 && y <= top && y >= top - 3 ? Mat::Dirt : Mat::Air);
  w.setTime(w.daySeconds() * (info.seasonDays * 1.0 + 0.4));
  CHECK(w.calendar().season == Season::Summer && w.calendar().dayOfSeason == 1);
  const std::int64_t x0 = floorDiv(cx, 2) * 2 - 2, z0 = floorDiv(cz, 2) * 2 - 2;
  const CellPos vineCell{x0, top, z0}, berryCell{x0 + 2, top, z0}, thirstyCell{x0 + 4, top, z0}, peachCell{x0, top, z0 + 2};
  pl.pos = {(x0 + 3) * world::kCellM, (top + 1) * kPlateM, (z0 + 2) * world::kCellM};  // in reach of all four
  const ItemIndex cutting = item("pb:grape_cutting"), sapling = item("pb:peach_sapling"), pot = item("pb:pot_of_water"),
                  grapes = item("pb:grapes");
  pl.inv.add(item("pb:wooden_hoe"), 1);
  for (const CellPos& c : {vineCell, berryCell, thirstyCell, peachCell}) CHECK(w.till(c).ok);
  // Planting: like sowing, with its own words.
  pl.inv.add(cutting, 3);
  Result r = w.canSow(vineCell, slotOf(w, cutting));
  CHECK(r.ok && r.message == "Plant a grape vine");
  r = w.sow(vineCell, slotOf(w, cutting));
  CHECK(r.ok && r.message.find("Planted a grape vine: 18 days to grow, then it bears in autumn") == 0);
  CHECK(w.sow(berryCell, slotOf(w, cutting)).ok);   // a second vine, to lose its fruit
  CHECK(w.sow(thirstyCell, slotOf(w, cutting)).ok);  // a third, never watered
  pl.inv.add(sapling, 1);
  r = w.sow(peachCell, slotOf(w, sapling));
  CHECK(r.ok && r.message.find("Planted a peach tree: 18 days to grow, then it bears in summer") == 0);
  const Plot* vine = w.plotAt(vineCell);
  const Plot* berries = w.plotAt(berryCell);
  const Plot* thirsty = w.plotAt(thirstyCell);
  const Plot* peachTree = w.plotAt(peachCell);
  CHECK(vine && berries && thirsty && peachTree);
  if (!vine || !berries || !thirsty || !peachTree) return;
  CHECK(vine->perennial && !vine->fruit && vine->chilled && vine->fruitedDay < 0 && !vine->ripe() && !vine->grown());
  CHECK(w.cropStage(*vine) == 0 && w.plotText(*vine).find("Grape vine, young, day 1 of 18") == 0);
  const std::uint64_t vineId = SurvivalWorld::cropFeatureId(SurvivalWorld::plotKey(vineCell.x, vineCell.z));
  r = w.canHarvest(vineId);
  CHECK(!r.ok && r.message.find("before it can bear") != std::string::npos);
  // A plot's crop feature wears the perennial's stage models.
  {
    world::Feature f;
    CHECK(w.findFeature(vineId, f) && f.def == g_features.find("crop_grape_0") && f.leaves == world::LeafStage::Green);
  }

  // Water three of them every day: the vines and the tree are grown after 18 warm days; the unwatered vine is dead.
  const DVec3 mid{(x0 + 1) * world::kCellM, (top + 1) * kPlateM, (z0 + 1) * world::kCellM};
  int days = 0;
  auto waterAll = [&] {
    for (const CellPos& c : {vineCell, berryCell, peachCell}) {
      pl.inv.add(pot, 1);
      w.water(c, slotOf(w, pot));
    }
    for (ItemStack& s : pl.inv.slots)
      if (!s.empty() && (s.item == item("pb:fired_pot") || s.item == pot)) s = {};
  };
  auto nextDay = [&] {
    runFor(w, float(w.daySeconds()) + 1);
    pl.needs = Needs{};
    ++days;
  };
  for (; days < 30 && !vine->grown(); ) {
    waterAll();
    nextDay();
  }
  std::printf("  orchard: grape vine grown after %d days (%s); %s\n", days, w.plotText(*vine).c_str(), w.plotText(*berries).c_str());
  CHECK(vine->grown() && days >= 18 && days <= 24);
  CHECK(berries->grown() && w.cropStage(*berries) >= 2);
  CHECK(thirsty->dead && w.plotText(*thirsty).find("Grape vine, dead") == 0);  // a young plant dies of thirst
  CHECK(peachTree->grown() && !peachTree->fruit && w.cropStage(*peachTree) == 2);
  CHECK(w.plotText(*peachTree).find("Peach tree, grown, bears in summer") == 0);
  r = w.canHarvest(SurvivalWorld::cropFeatureId(SurvivalWorld::plotKey(peachCell.x, peachCell.z)));
  CHECK(!r.ok && r.message == "Peach tree: bears in summer");
  // Autumn now: the vine sets fruit on the first wet, warm day.
  CHECK(w.calendar().season == Season::Autumn);
  for (int i = 0; i < 4 && !vine->fruit; ++i) {
    waterAll();
    nextDay();
  }
  CHECK(vine->fruit && vine->ripe() && w.cropStage(*vine) == 3 && vine->fruitedDay >= 0);
  CHECK(w.plotText(*vine).find("Grape vine, in fruit") == 0);
  {
    world::Feature f;
    CHECK(w.findFeature(vineId, f) && f.def == g_features.find("crop_grape_3"));
  }
  // In fruit: picked by hand (no blade helps), the plant stays; a hoe won't grub it up while the fruit hangs.
  r = w.canTill(vineCell);
  CHECK(!r.ok && r.message == "Pick the fruit first");
  float secs = 0;
  r = w.canHarvest(vineId, &secs);
  CHECK(r.ok && r.message.find("Pick the grapes (") == 0 && secs >= 2);
  const float xp = w.skillXp(Skill::Farming);
  r = w.harvest(vineId);
  CHECK(r.ok && r.message.find("Grapes") != std::string::npos);
  const int got = pl.inv.count(grapes);
  CHECK(got >= 4 && got <= 8 + 3);
  CHECK(!vine->bare() && vine->grown() && !vine->fruit && vine->perennial && w.cropStage(*vine) == 2);
  CHECK(w.skillXp(Skill::Farming) >= xp + 5);
  CHECK(w.plotText(*vine).find("Grape vine, grown, picked this season") == 0);
  // It won't bear again this season; a dry grown vine doesn't die, it just sets no fruit.
  for (int i = 0; i < 5; ++i) nextDay();
  CHECK(!vine->dead && !vine->fruit && vine->dryDays == SurvivalWorld::kDryDaysToDie && vine->water <= 0);
  CHECK(w.plotText(*vine).find(", dry,") != std::string::npos && w.plotText(*vine).find("of 3 days") == std::string::npos);

  // Saved and loaded, a perennial keeps its state.
  {
    const std::string dir = "build/test_orchard";
    std::filesystem::remove_all(dir);
    std::string errors;
    CHECK(w.save(dir, errors));
    WorldInfo info2;
    double t2 = 0;
    CHECK(SurvivalWorld::readInfo(dir, info2, &t2, errors));
    SurvivalWorld w2(g_rules, g_features, info2, &g_species);
    CHECK(w2.load(dir, errors));
    if (!errors.empty()) std::printf("orchard load: %s\n", errors.c_str());
    const Plot* v2 = w2.plotAt(vineCell);
    CHECK(v2 && v2->perennial && v2->crop == grape && v2->grown() && !v2->fruit && v2->fruitedDay == vine->fruitedDay &&
          v2->chilled == vine->chilled && v2->blightDay == vine->blightDay);
    const Plot* b2 = w2.plotAt(peachCell);
    CHECK(b2 && b2->perennial && b2->crop == peach && b2->grown() && !b2->fruit);
  }

  // The chill and the late frost, set as a winter would: an apple needs a freezing night between crops, a peach's blossom
  // is lost to a frost just before summer.
  {
    Plot& mp = const_cast<Plot&>(*peachTree);
    const int today = int(std::floor(w.time() / w.daySeconds()));
    mp.blightDay = today;
    CHECK(w.plotText(*peachTree).find("Peach tree, grown, a late frost took the blossom") == 0);
    r = w.canHarvest(SurvivalWorld::cropFeatureId(SurvivalWorld::plotKey(peachCell.x, peachCell.z)));
    CHECK(!r.ok && r.message == "Peach tree: a late frost took the blossom");
    mp.blightDay = -1;
    CHECK(w.plotText(*peachTree).find("Peach tree, grown, bears in summer") == 0);
    // An apple tree, grown and unchilled, in autumn: it waits for the cold.
    const CellPos appleCell{x0 + 2, top, z0 + 2};
    pl.inv.add(item("pb:apple_sapling"), 1);
    if (w.till(appleCell).ok && w.sow(appleCell, slotOf(w, item("pb:apple_sapling"))).ok) {
      Plot& ap = const_cast<Plot&>(*w.plotAt(appleCell));
      ap.growth = 1;
      ap.chilled = false;
      CHECK(w.plotText(ap).find("Apple tree, grown, needs a freezing night before it bears again") == 0);
      ap.chilled = true;
      CHECK(w.plotText(ap).find("Apple tree, grown, ") == 0 && w.plotText(ap).find("freezing") == std::string::npos);
    } else {
      std::printf("  orchard: could not plant the apple (%s)\n", w.canSow(appleCell, slotOf(w, item("pb:apple_sapling"))).message.c_str());
    }
  }

  // Grubbing up: a hoe clears a perennial that isn't in fruit, in twice the time of tilling.
  r = w.canTill(vineCell, &secs);
  CHECK(r.ok && r.message.find("Grub up the grape vine (") == 0 && secs > 4);
  r = w.till(vineCell);
  CHECK(r.ok && r.message.find("Grubbed up the grape vine") == 0);
  CHECK(w.plotAt(vineCell) && w.plotAt(vineCell)->bare() && !w.plotAt(vineCell)->perennial);
  // Unpicked fruit drops after kRotDays: the second vine, left alone, loses its grapes (if it set them this autumn).
  {
    Plot& bp = const_cast<Plot&>(*berries);
    if (!bp.fruit) {
      bp.fruit = true;
      bp.ripeDays = 0;
      bp.fruitedDay = int(std::floor(w.time() / w.daySeconds()));
    }
    CHECK(berries->ripe());
    for (int i = 0; i <= SurvivalWorld::kRotDays + 1; ++i) nextDay();
    CHECK(!berries->fruit && !berries->dead && berries->grown() && berries->ripeDays == 0);
  }
}

// Brewing (0.20.1): drinks from a crock and a barrel; drink goes to your head, warms you and slows your hands.
static void testBrewing() {
  WorldInfo info;
  info.gen.seed = 4;
  info.gen.generatorVersion = 2;
  SurvivalWorld w(g_rules, g_features, info, &g_species);
  w.startNew();
  Player& pl = w.player();
  for (ItemStack& s : pl.inv.slots) s = {};
  w.setTime(w.daySeconds() * (info.seasonDays * 1.5 + 0.4));
  // Every drink is a food with a strength that quenches some thirst, and nourishes something.
  int drinks = 0;
  for (const ItemDef& d : g_rules.items())
    if (d.isFood && d.food.strength > 0) {
      ++drinks;
      CHECK(d.food.thirst > 0 && d.food.nourishes() && d.shelf > 0);
    }
  CHECK(drinks == 7);
  // The crock ferments wine; the pot comes back.
  pl.inv.add(item("pb:crock"), 1);
  const std::uint32_t crock = placeNearby(w, slotOf(w, item("pb:crock")));
  CHECK(crock != 0);
  if (!crock) return;
  pl.inv.add(item("pb:grapes"), 6);
  pl.inv.add(item("pb:pot_of_water"), 1);
  CHECK(w.queue(crock, proc("ferment_wine"), 1).ok);
  runFor(w, 300 / w.stationSpeed(*w.station(crock)) + 2);
  CHECK(w.takeOutput(crock).ok);
  const ItemIndex wine = item("pb:wine");
  CHECK(pl.inv.count(wine) == 3 && pl.inv.count(item("pb:fired_pot")) == 1 && pl.inv.count(item("pb:grapes")) == 0);
  // A barrel (planks and cord at a workbench) ages it.
  const ProcessDef& bb = g_rules.process(proc("build_barrel"));
  CHECK(bb.station == g_rules.findStation("pb:workbench") && bb.outputs.size() == 1 && bb.outputs[0].item == item("pb:barrel"));
  pl.inv.add(item("pb:barrel"), 1);
  const std::uint32_t barrel = placeNearby(w, slotOf(w, item("pb:barrel")));
  CHECK(barrel != 0);
  if (!barrel) return;
  pl.inv.add(wine, 1);
  CHECK(w.queue(barrel, proc("age_wine"), 1).ok);
  runFor(w, 600 / w.stationSpeed(*w.station(barrel)) + 2);
  CHECK(w.takeOutput(barrel).ok);
  const ItemIndex aged = item("pb:aged_wine");
  CHECK(pl.inv.count(aged) == 4 && pl.inv.count(wine) == 0 && g_rules.item(aged).shelf > g_rules.item(wine).shelf);
  CHECK(g_rules.findProcess("barrel_wine") < g_rules.processes().size() && g_rules.findProcess("brew_ale") < g_rules.processes().size() &&
        g_rules.findProcess("ferment_cider") < g_rules.processes().size() && g_rules.findProcess("brew_kvass") < g_rules.processes().size());
  // Drinking: warmer, tipsy, then drunk, then sick with it; it wears off.
  pl.needs = Needs{};
  pl.needs.thirst = 50;
  CHECK(pl.tipsy == 0);
  Exposure e;
  e.airC = 10;
  const float feltSober = feltTemperature(e);
  e.tipsy = 100;
  CHECK(feltTemperature(e) > feltSober + 3);
  CHECK(tipsyWork(0) == 1 && tipsyWork(100) < 0.8f && tipsyWork(50) > tipsyWork(100));
  pl.inv.add(item("pb:wooden_hoe"), 1);
  Result r = w.consume(slotOf(w, aged));
  CHECK(r.ok && r.message.find("Drank aged wine") == 0 && r.message.find("tipsy") != std::string::npos);
  CHECK(pl.tipsy > kTipsyLow && pl.tipsy < kDrunk && pl.needs.thirst > 50);
  const float t1 = pl.tipsy;
  r = w.consume(slotOf(w, aged));  // two jugs: 56, still short of drunk
  CHECK(r.ok && pl.tipsy > t1 && pl.tipsy < kDrunk && pl.sick == 0);
  r = w.consume(slotOf(w, aged));  // three: drunk
  CHECK(r.ok && r.message.find("drunk") != std::string::npos && pl.tipsy >= kDrunk && pl.sick == 0);
  r = w.consume(slotOf(w, aged));  // four: past the top, and sick with it
  CHECK(r.ok && r.message.find("one too many") != std::string::npos && pl.sick > 0 && pl.tipsy == kDrunk);
  CHECK(pl.inv.count(aged) == 0);
  (void)t1;
  // Saved and loaded, you're still drunk.
  {
    const std::string dir = "build/test_brew";
    std::filesystem::remove_all(dir);
    std::string errors;
    CHECK(w.save(dir, errors));
    WorldInfo info2;
    double t2 = 0;
    CHECK(SurvivalWorld::readInfo(dir, info2, &t2, errors));
    SurvivalWorld w2(g_rules, g_features, info2, &g_species);
    CHECK(w2.load(dir, errors));
    CHECK(std::abs(w2.player().tipsy - pl.tipsy) < 0.01f);
  }
  // It wears off: well under half in a couple of minutes, gone in eight.
  pl.sick = 0;
  runFor(w, 120);
  CHECK(pl.tipsy < kDrunk && pl.tipsy > 0);
  runFor(w, kTipsyFadeSeconds);
  CHECK(pl.tipsy == 0);
}

// Birds (0.21): what they leave, what they lay, the nests, and a tame hen's eggs collected from her.
static void testBirds() {
  CHECK(g_species.size() == 26);
  for (const char* id : {"pb:feather", "pb:down", "pb:poultry", "pb:roast_poultry", "pb:egg", "pb:fried_egg"})
    CHECK(g_rules.findItem(id) != kNoItem);
  CHECK(g_rules.item(item("pb:roast_poultry")).food.hunger > g_rules.item(item("pb:poultry")).food.hunger);
  CHECK(g_rules.item(item("pb:fried_egg")).food.hunger > g_rules.item(item("pb:egg")).food.hunger);
  CHECK(g_rules.item(item("pb:poultry")).food.health < 0 && g_rules.item(item("pb:roast_poultry")).food.health > 0);
  for (const char* id : {"roast_poultry", "fry_eggs", "fletch_flint_arrows_feathers", "fletch_bone_arrows_feathers"})
    CHECK(g_rules.findProcess(id) < g_rules.processes().size());
  CHECK(g_rules.process(proc("fletch_flint_arrows_feathers")).outputs[0].count > g_rules.process(proc("fletch_flint_arrows")).outputs[0].count);
  // Nests, with eggs in the laying seasons.
  for (const char* id : {"nest", "nest_waterfowl"}) {
    const world::FeatureDef* d = nullptr;
    for (const world::FeatureDef& f : g_features.defs())
      if (f.id == id) d = &f;
    CHECK(d != nullptr);
    if (!d) continue;
    CHECK(d->models.size() == 2 && d->models[1].seasons != 0 && d->models[1].seasons != 15);
    bool eggs = false;
    for (const auto& dr : d->drops) eggs = eggs || (dr.item == "pb:egg" && dr.max >= 2);
    CHECK(eggs);
    CHECK(d->regrowDays > 0);
  }
  // Every bird is a species with a model and what it leaves is an item.
  int birds = 0;
  for (const life::SpeciesDef& d : g_species.defs()) {
    if (!d.flies()) continue;
    ++birds;
    CHECK(!d.model.empty());
    if (!d.lays.empty()) CHECK(g_rules.findItem(d.lays) != kNoItem);
    for (const std::string& f : d.tameFoods) CHECK(g_rules.findItem(f) != kNoItem);
  }
  CHECK(birds == 8);
  // A tame hen's eggs go into your pack from her card.
  WorldInfo info;
  info.gen.seed = 4;
  info.gen.generatorVersion = 2;
  SurvivalWorld w(g_rules, g_features, info, &g_species);
  w.startNew();
  clearAnimals(w);
  const std::uint32_t hen = placeAnimal(w, "pb:wild_chicken", 2);
  CHECK(!w.collectEggs(hen).ok);
  w.life()->makeTame(hen, w.time());
  CHECK(!w.collectEggs(hen).ok);
  w.life()->findMut(hen)->eggs = 3;
  const int before = w.player().inv.count(item("pb:egg"));
  const Result r = w.collectEggs(hen);
  CHECK(r.ok);
  CHECK(r.message.find("3 Eggs") != std::string::npos);
  CHECK(w.player().inv.count(item("pb:egg")) == before + 3);
  CHECK(!w.collectEggs(hen).ok);
  // The world's habitat: water lies at sea level, and a tree is a perch.
  DVec3 perch;
  const bool found = w.habitat().findPerch(w.player().pos, 60, perch);
  if (found) CHECK(perch.y > w.player().pos.y + 1.5);
}

static void testLivestock() {
  for (const char* id : {"pb:beef", "pb:roast_beef", "pb:pork", "pb:roast_pork", "pb:mutton", "pb:roast_mutton", "pb:milk",
                         "pb:wool", "pb:bucket", "pb:iron_shears"})
    CHECK(g_rules.findItem(id) != kNoItem);
  for (const char* id : {"roast_beef", "roast_pork", "roast_mutton", "make_bucket", "forge_iron_shears"})
    CHECK(g_rules.findProcess(id) < g_rules.processes().size());
  CHECK(g_rules.item(item("pb:iron_shears")).tool.kind == "shears");
  CHECK(g_rules.item(item("pb:milk")).food.thirst > 0 && g_rules.item(item("pb:roast_beef")).food.hunger > g_rules.item(item("pb:beef")).food.hunger);
  // Every livestock species is tameable with real items and leaves real items.
  int kept = 0;
  for (const life::SpeciesDef& d : g_species.defs()) {
    if (d.milk.item.empty() && d.wool.item.empty()) continue;
    ++kept;
    CHECK(d.tameable() && !d.model.empty());
    if (!d.milk.item.empty()) CHECK(g_rules.findItem(d.milk.item) != kNoItem);
    if (!d.wool.item.empty()) CHECK(g_rules.findItem(d.wool.item) != kNoItem);
    for (const std::string& f : d.tameFoods) CHECK(g_rules.findItem(f) != kNoItem);
  }
  CHECK(kept == 4);  // cow, sheep, goat, llama (pigs are for meat)
  // Milk a cow with a bucket; shear a sheep with shears.
  WorldInfo info;
  info.gen.seed = 4;
  info.gen.generatorVersion = 2;
  SurvivalWorld w(g_rules, g_features, info, &g_species);
  w.startNew();
  clearAnimals(w);
  const std::uint32_t cow = placeAnimal(w, "pb:cow", 2);
  const std::uint32_t sheep = placeAnimal(w, "pb:sheep", 2.5);
  Player& p = w.player();
  const int hand = p.hotbar;
  p.inv.slots[std::size_t(hand)] = {item("pb:bucket"), 1};
  CHECK(!w.canMilk(cow).ok && !w.canMilk(cow).message.empty());  // wild: it tells you why
  w.life()->makeTame(cow, w.time());
  w.life()->makeTame(sheep, w.time());
  {
    life::Creature* c = w.life()->findMut(cow);
    c->young = false;
    c->female = false;
    CHECK(!w.canMilk(cow).ok && w.canMilk(cow).message.find("male") != std::string::npos);
    c->female = true;
  }
  CHECK(w.canMilk(cow).ok);
  const int milkBefore = w.player().inv.count(item("pb:milk"));
  Result r = w.milk(cow);
  CHECK(r.ok && r.message.find("Milk") != std::string::npos);
  CHECK(w.player().inv.count(item("pb:milk")) == milkBefore + 4);
  CHECK(!w.milk(cow).ok && w.canMilk(cow).message.find("milked") != std::string::npos);
  CHECK(!w.canShear(cow).ok && w.canShear(cow).message.empty());  // not holding shears, and a cow has no fleece
  p.inv.slots[std::size_t(hand)] = {item("pb:iron_shears"), 1, 400};
  const float sharp = p.inv.slots[std::size_t(hand)].durability;
  CHECK(!w.canShear(cow).ok && w.canShear(cow).message.empty());
  {
    life::Creature* c = w.life()->findMut(sheep);
    c->young = false;
  }
  CHECK(w.canShear(sheep).ok);
  r = w.shear(sheep);
  CHECK(r.ok && r.message.find("Wool") != std::string::npos);
  CHECK(w.player().inv.count(item("pb:wool")) == 3);
  CHECK(w.life()->find(sheep)->shorn);
  CHECK(p.inv.slots[std::size_t(hand)].durability < sharp);
  CHECK(!w.shear(sheep).ok && w.canShear(sheep).message.find("shorn") != std::string::npos);
  // Saved with the world.
  const std::string dir = "build/test_world_livestock";
  std::filesystem::remove_all(dir);
  std::string errors;
  CHECK(w.save(dir, errors));
  WorldInfo info2;
  double t2 = 0;
  CHECK(SurvivalWorld::readInfo(dir, info2, &t2, errors));
  SurvivalWorld w2(g_rules, g_features, info2, &g_species);
  CHECK(w2.load(dir, errors));
  if (!errors.empty()) std::printf("load: %s\n", errors.c_str());
  const life::Creature* s2 = w2.life()->find(sheep);
  CHECK(s2 && s2->tame && s2->shorn && s2->shornAt == w.life()->find(sheep)->shornAt);
  const life::Creature* c2 = w2.life()->find(cow);
  CHECK(c2 && c2->female && c2->milked == w.life()->find(cow)->milked);
}

int main() {
  std::string errors;
  if (!g_parts.loadPack("data", errors) || !g_features.load("data/world/features.json", errors) ||
      !g_rules.load("data/survival", g_parts, errors) || !g_species.load("data/life/species.json", errors)) {
    std::printf("can't load data: %s\n", errors.c_str());
    return 1;
  }
  // Every item a feature drops exists.
  for (const auto& d : g_features.defs())
    for (const auto& dr : d.drops) CHECK(g_rules.findItem(dr.item) != kNoItem);
  testRules();
  testInventory();
  testNeeds();
  testNutrition();
  testFeatureGround();
  testPlayThrough();
  testDemandingDeath();
  testWildlife();
  testTamingInWorld();
  testWeapons();
  testThrown();
  testGear();
  testSafeSpawn();
  testSkyAndCalendar();
  testSeasons();
  testSpoilage();
  testIceAndPreserving();
  testVesselsInWorld();
  testAreaDig();
  testFarming();
  testFieldToTable();
  testOrchards();
  testBrewing();
  testBirds();
  testLivestock();
  testContinentWorld(4);
  testContinentWorld(5);
  return testResult();
}
