// Tests for survival rules and world state (src/survival): a play-through from bare hands to bronze, plus needs and
// saves. Run from the repository root.
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>

#include "TestMain.hpp"
#include "editor/Placer.hpp"
#include "survival/SurvivalWorld.hpp"

using namespace pb;
using namespace pb::survival;
using world::CellPos;

static PartLibrary g_parts;
static world::FeatureLibrary g_features;
static Rules g_rules;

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
static std::uint32_t placeNearby(SurvivalWorld& w, int slot) {
  if (slot < 0) return 0;
  const std::int64_t px = std::int64_t(std::floor(w.player().pos.x / world::kCellM));
  const std::int64_t pz = std::int64_t(std::floor(w.player().pos.z / world::kCellM));
  for (int r = 3; r < 12; ++r)
    for (std::int64_t dx = -r; dx <= r; ++dx)
      for (std::int64_t dz = -r; dz <= r; ++dz) {
        if (std::max(std::llabs(dx), std::llabs(dz)) != r) continue;
        const std::int64_t x = px + dx, z = pz + dz;
        const CellPos c{x, w.terrain().surfaceY(x, z), z};
        if (w.canPlaceStation(slot, c, 0).ok) {
          const std::size_t before = w.stations().size();
          if (w.placeStation(slot, c, 0).ok && w.stations().size() == before + 1) return w.stations().back().id;
        }
      }
  return 0;
}

static int slotOf(SurvivalWorld& w, ItemIndex it) {
  for (int i = 0; i < Inventory::kSlots; ++i)
    if (w.player().inv.slots[std::size_t(i)].item == it) return i;
  return -1;
}

static void testRules() {
  CHECK(g_rules.items().size() > 30);
  CHECK(g_rules.stations().size() == 5);
  // Every catalog part can be made from wood and from stone.
  const MaterialIndex wood = g_parts.findMaterial("pb:wood"), stone = g_parts.findMaterial("pb:stone");
  for (PartIndex p = 0; p < g_parts.parts().size(); ++p) {
    CHECK(g_rules.partProcess(p, wood) < g_rules.processes().size());
    CHECK(g_rules.partProcess(p, stone) < g_rules.processes().size());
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
    const std::int64_t x = std::int64_t(std::floor(pl.pos.x / world::kCellM)) - 6;
    const std::int64_t z = std::int64_t(std::floor(pl.pos.z / world::kCellM));
    bool built = false;
    std::string why;
    for (std::int64_t dz = -6; dz <= 6 && !built; ++dz) {
      RayHit hit;
      hit.part = kGround;
      hit.face = Dir::PosY;
      const std::int64_t y = w.terrain().surfaceY(x, z + dz);
      hit.point = {double(x * 10 + 5), double(y * 4), double((z + dz) * 10 + 5)};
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
  // The casting station only works next to a lit furnace.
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

int main() {
  std::string errors;
  if (!g_parts.loadPack("data", errors) || !g_features.load("data/world/features.json", errors) ||
      !g_rules.load("data/survival", g_parts, errors)) {
    std::printf("can't load data: %s\n", errors.c_str());
    return 1;
  }
  // Every item a feature drops exists.
  for (const auto& d : g_features.defs())
    for (const auto& dr : d.drops) CHECK(g_rules.findItem(dr.item) != kNoItem);
  testRules();
  testInventory();
  testNeeds();
  testPlayThrough();
  testDemandingDeath();
  return testResult();
}
