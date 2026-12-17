// Saving and loading survival worlds. A world is a folder:
//   world.json    settings, time, the player, workstations, harvested features, animals killed (by region)
//   terrain.json  dug and placed terrain cells
//   build.pbb     the player's constructions (a blueprint)
//   vessels/      each vessel's parts, v<id>.pbb (in its own lattice; world.json says where it is)
// Files are written to a temporary name and renamed, so a crash mid-save leaves the last good save.
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "core/blueprint/Blueprint.hpp"
#include "core/util/Json.hpp"
#include "core/util/Utf8Path.hpp"
#include "survival/SurvivalWorld.hpp"

namespace pb::survival {

namespace fs = std::filesystem;

namespace {

bool writeFile(const std::string& path, const std::string& text, std::string& errors) {
  const fs::path p = u8path(path), tmp = u8path(path + ".tmp");
  {
    std::ofstream f(tmp, std::ios::binary);
    if (!f) {
      errors += "can't write " + path + "\n";
      return false;
    }
    f << text;
    if (!f.flush()) {
      errors += "can't write " + path + " (disk full?)\n";
      return false;
    }
  }
  std::error_code ec;
  fs::rename(tmp, p, ec);
  if (ec) {
    fs::remove(p, ec);
    fs::rename(tmp, p, ec);
  }
  if (ec) {
    errors += "can't replace " + path + ": " + ec.message() + "\n";
    return false;
  }
  return true;
}

void writeVec(json::Writer& w, DVec3 v) {
  w.beginArray().value(v.x).value(v.y).value(v.z).endArray();
}

DVec3 readVec(const json::Value& v, DVec3 def = {}) {
  if (!v.isArray() || v.size() != 3) return def;
  return {v.at(0).asNumber(), v.at(1).asNumber(), v.at(2).asNumber()};
}

void writeJobs(json::Writer& w, const Rules& rules, const std::deque<Job>& q) {
  w.beginArray();
  for (const Job& j : q) {
    w.beginObject().key("process").value(rules.process(j.process).id).key("batches").value(j.batches)
        .key("progress").value(double(j.progress));
    if (j.fresh < 1) w.key("fresh").value(double(j.fresh));
    w.endObject();
  }
  w.endArray();
}

// A stack: [id, count, durability] and, for food that isn't perfectly fresh, its freshness.
void writeStack(json::Writer& w, const Rules& rules, const ItemStack& s) {
  if (s.empty()) {
    w.raw("null");
    return;
  }
  w.beginArray().value(rules.item(s.item).id).value(s.count).value(double(s.durability));
  if (s.fresh < 1) w.value(double(s.fresh));
  w.endArray();
}

// Stacks saved before 0.13.0 have no freshness: they load fresh.
bool readStack(const json::Value& v, const Rules& rules, ItemStack& out, std::string& warnings) {
  out = {};
  if (!v.isArray() || v.size() < 2) return false;
  const ItemIndex it = rules.findItem(std::string(v.at(0).asString()));
  if (it == kNoItem) {
    warnings += "unknown item " + std::string(v.at(0).asString()) + " was dropped\n";
    return false;
  }
  out = {it, int(v.at(1).asInt(1)), v.size() > 2 ? float(v.at(2).asNumber(0)) : 0.0f,
         v.size() > 3 ? std::clamp(float(v.at(3).asNumber(1)), 0.0f, 1.0f) : 1.0f};
  return true;
}

void readJobs(const json::Value& v, const Rules& rules, std::deque<Job>& q, std::string& warnings) {
  for (json::Value j : v.items()) {
    const ProcessIndex p = rules.findProcess(j.str("process"));
    if (p >= rules.processes().size()) {
      warnings += "a queued job for unknown process " + j.str("process") + " was dropped\n";
      continue;
    }
    q.push_back({p, int(std::max<std::int64_t>(1, j.integer("batches", 1))), float(j.number("progress", 0)),
                 std::clamp(float(j.number("fresh", 1)), 0.0f, 1.0f)});
  }
}

void writeTray(json::Writer& w, const Rules& rules, const Tray& t) {
  w.beginObject().key("items").beginArray();
  for (auto& [i, n] : t.items) {
    w.beginArray().value(rules.item(i).id).value(n);
    if (t.freshOf(i) < 1) w.value(double(t.freshOf(i)));
    w.endArray();
  }
  w.endArray().key("parts").beginArray();
  for (auto& [k, n] : t.parts)
    w.beginArray().value(rules.parts().part(k.first).id).value(rules.parts().material(k.second).id).value(n).endArray();
  w.endArray().endObject();
}

void readTray(const json::Value& v, const Rules& rules, Tray& t) {
  for (json::Value e : v.get("items").items()) {
    const ItemIndex i = rules.findItem(std::string(e.at(0).asString()));
    if (i != kNoItem) t.add(i, int(e.at(1).asInt()), e.size() > 2 ? float(e.at(2).asNumber(1)) : 1.0f);
  }
  for (json::Value e : v.get("parts").items()) {
    const PartIndex p = rules.parts().findPart(e.at(0).asString());
    const MaterialIndex m = rules.parts().findMaterial(e.at(1).asString());
    if (p != kNoPart && m != kNone16) t.parts[{p, m}] += int(e.at(2).asInt());
  }
}

void writeSettings(json::Writer& w, const world::WorldSettings& g) {
  w.beginObject()
      .key("seed").value(std::to_string(g.seed))
      .key("sizeKm").value(g.sizeKm)
      .key("resourceAbundance").value(double(g.resourceAbundance))
      .key("vegetation").value(double(g.vegetation))
      .key("mountains").value(double(g.mountains))
      .key("hills").value(double(g.hills))
      .key("landAmount").value(double(g.landAmount))
      .key("generatorVersion").value(g.generatorVersion)
      .endObject();
}

world::WorldSettings readSettings(const json::Value& v) {
  world::WorldSettings g;
  g.seed = std::strtoull(v.str("seed", "1").c_str(), nullptr, 10);
  g.sizeKm = int(v.integer("sizeKm", 4));
  g.resourceAbundance = float(v.number("resourceAbundance", 1));
  g.vegetation = float(v.number("vegetation", 1));
  g.mountains = float(v.number("mountains", 1));
  g.hills = float(v.number("hills", 1));
  g.landAmount = float(v.number("landAmount", 0.5));
  g.generatorVersion = int(v.integer("generatorVersion", 1));  // worlds from before it was saved
  return g;
}

}  // namespace

bool SurvivalWorld::save(const std::string& dir, std::string& errors) {
  std::error_code ec;
  fs::create_directories(u8path(dir), ec);
  if (ec) {
    errors += "can't create " + dir + ": " + ec.message() + "\n";
    return false;
  }

  json::Writer w;
  w.beginObject()
      .key("format").value("polybrick.world")
      .key("version").value(kWorldFormatVersion)
      .key("name").value(info_.name)
      .key("created").value(info_.created)
      .key("game").value(info_.game)
      .newline().key("generator");
  writeSettings(w, info_.gen);
  w.key("difficulty").value(difficultyId(info_.difficulty))
      .key("dayMinutes").value(double(info_.dayMinutes))
      .key("seasonDays").value(info_.seasonDays)
      .key("spoilage").value(spoilageId(info_.spoilage))
      .key("time").value(time_)
      .key("rolls").value(std::to_string(rolls_))
      .newline().key("player").beginObject();
  w.key("pos");
  writeVec(w, player_.pos);
  w.key("spawn");
  writeVec(w, player_.spawn);
  w.key("yaw").value(double(player_.yaw)).key("pitch").value(double(player_.pitch))
      .key("hotbar").value(player_.hotbar)
      .key("needs").beginObject()
      .key("health").value(double(player_.needs.health))
      .key("hunger").value(double(player_.needs.hunger))
      .key("thirst").value(double(player_.needs.thirst))
      .key("stamina").value(double(player_.needs.stamina))
      .key("warmth").value(double(player_.needs.warmth));
  w.key("diet").beginObject();
  for (int i = 0; i < kNutrients; ++i) w.key(nutrientId(Nutrient(i))).value(double(player_.needs.diet[std::size_t(i)]));
  w.endObject().endObject();
  w.key("fatigue").beginObject();
  for (auto& [food, f] : player_.fatigue) w.key(food).value(double(f));
  w.endObject();
  // Spent arrows, darts and javelins lying whole, to be picked up.
  w.key("spent").beginArray();
  for (const Projectile& pr : projectiles_)
    if (pr.landed && pr.keep)
      w.beginArray().value(rules_.item(pr.ammo).id).value(pr.pos.x).value(pr.pos.y).value(pr.pos.z)
          .value(pr.vel.x).value(pr.vel.y).value(pr.vel.z).value(double(pr.age)).endArray();
  w.endArray();
  // What you wear: shield, helmet, body armour.
  w.key("worn").beginArray();
  for (const ItemStack& s : player_.worn) {
    if (s.empty()) w.raw("null");
    else w.beginArray().value(rules_.item(s.item).id).value(double(s.durability)).endArray();
  }
  w.endArray()
      .key("dead").value(player_.dead);
  if (player_.sick > 0) w.key("sick").value(double(player_.sick)).key("retch").value(double(player_.retch));
  if (player_.tipsy > 0) w.key("tipsy").value(double(player_.tipsy));
  w.key("skills").beginObject();
  for (int i = 0; i < kSkills; ++i) w.key(skillId(Skill(i))).value(double(player_.skills[std::size_t(i)]));
  w.endObject();
  w.newline().key("slots").beginArray();
  for (const ItemStack& s : player_.inv.slots) writeStack(w, rules_, s);
  w.endArray().newline().key("parts").beginArray();
  for (auto& [k, n] : player_.inv.parts)
    w.beginArray().value(rules_.parts().part(k.first).id).value(rules_.parts().material(k.second).id).value(n).endArray();
  w.endArray().key("handQueue");
  writeJobs(w, rules_, player_.handQueue);
  w.key("handOutput");
  writeTray(w, rules_, player_.handOutput);
  w.endObject();

  w.newline().key("stations").beginArray();
  for (const Station& s : stations_) {
    w.newline().beginObject()
        .key("id").value(std::int64_t(s.id))
        .key("station").value(rules_.station(s.def).id);
    if (s.vessel) w.key("vessel").value(std::int64_t(s.vessel));
    w
        .key("cell").beginArray().value(s.cell.x).value(s.cell.y).value(s.cell.z).endArray()
        .key("rot").value(s.rot)
        .key("fuel").value(double(s.fuel))
        .key("lit").value(s.lit)
        .key("queue");
    writeJobs(w, rules_, s.queue);
    w.key("output");
    writeTray(w, rules_, s.output);
    if (!s.items.empty()) {
      w.key("updated").value(s.updated).key("items").beginArray();
      for (const ItemStack& it : s.items) writeStack(w, rules_, it);
      w.endArray();
    }
    w.endObject();
  }
  w.endArray().key("nextStation").value(std::int64_t(nextStation_));

  w.newline().key("vessels").beginArray();
  for (const auto& v : vessels_) {
    w.newline().beginObject().key("id").value(std::int64_t(v->id)).key("pos");
    writeVec(w, v->pos);
    w.key("rot").beginArray().value(v->rot.w).value(v->rot.x).value(v->rot.y).value(v->rot.z).endArray().key("vel");
    writeVec(w, v->vel);
    w.key("spin");
    writeVec(w, v->spin);
    w.key("sails").value(v->helm.sails).key("anchored").value(v->anchored);
    if (v->anchored) {
      w.key("anchorAt");
      writeVec(w, v->anchorAt);
    }
    if (!v->fill().empty()) {
      w.key("fill").beginArray();
      for (float f : v->fill()) w.value(std::round(double(f) * 1000) / 1000);
      w.endArray();
    }
    w.endObject();
  }
  w.endArray().key("nextVessel").value(std::int64_t(nextVessel_));

  w.newline().key("harvested").beginArray();
  for (auto& [id, t] : harvested_) w.beginArray().value(std::to_string(id)).value(t).endArray();
  w.endArray();
  // Tilled plots and what grows on them.
  w.newline().key("plots").beginArray();
  for (auto& [key, p] : plots_) {
    w.newline().beginObject().key("cell").beginArray().value(p.cell.x).value(p.cell.y).value(p.cell.z).endArray();
    if (!p.bare()) w.key("crop").value(rules_.crop(p.crop).id);
    w.key("growth").value(double(p.growth)).key("water").value(double(p.water)).key("dryDays").value(p.dryDays)
        .key("fertility").value(double(p.fertility)).key("ripeDays").value(p.ripeDays).key("dead").value(p.dead)
        .key("nearWater").value(p.nearWater).key("day").value(p.day);
    if (p.perennial)
      w.key("fruit").value(p.fruit).key("fruitedDay").value(p.fruitedDay).key("chilled").value(p.chilled).key("blightDay").value(p.blightDay);
    w.endObject();
  }
  w.endArray();
  if (life_) {
    w.newline().key("life");
    life_->write(w);
  }
  w.endObject();
  bool ok = writeFile(dir + "/world.json", w.text() + "\n", errors);

  // Terrain edits, as flat [x, y, z, material] runs against a table of material ids.
  json::Writer t;
  t.beginObject().key("format").value("polybrick.terrain").key("version").value(1).key("materials").beginArray();
  for (int m = 0; m < world::kMatCount; ++m) t.value(world::matInfo(world::Mat(m)).id);
  t.endArray().newline().key("cells").beginArray();
  // Ordered, so the same world saves to the same bytes.
  std::vector<std::pair<world::CellPos, world::Mat>> cells;
  for (auto& [ck, e] : terrain_.edits())
    for (auto& [k, m] : e) cells.push_back({world::cellFromKey(ck, k), m});
  std::sort(cells.begin(), cells.end(), [](auto& a, auto& b) {
    return std::tie(a.first.x, a.first.z, a.first.y) < std::tie(b.first.x, b.first.z, b.first.y);
  });
  int n = 0;
  for (auto& [c, m] : cells) {
    if (n++ % 8 == 0) t.newline();
    t.value(c.x).value(c.y).value(c.z).value(int(m));
  }
  t.endArray().endObject();
  ok = writeFile(dir + "/terrain.json", t.text() + "\n", errors) && ok;

  BlueprintMeta meta;
  meta.name = info_.name;
  meta.description = "Constructions in a survival world";
  meta.created = info_.created;
  Blueprint bp = blueprintFromScene(scene_, {}, meta);
  bp.game = info_.game.empty() ? bp.game : info_.game;
  ok = writeFile(dir + "/build.pbb", writeBlueprint(bp, rules_.parts()), errors) && ok;

  // Each vessel's parts, and none left over from vessels that are gone.
  const std::string vdir = dir + "/vessels";
  fs::create_directories(u8path(vdir), ec);
  std::vector<std::string> keep;
  for (const auto& v : vessels_) {
    BlueprintMeta vm;
    vm.name = info_.name + " vessel " + std::to_string(v->id);
    vm.description = "A vessel in a survival world";
    vm.created = info_.created;
    Blueprint vb = blueprintFromScene(v->scene(), {}, vm);
    vb.game = bp.game;
    keep.push_back("v" + std::to_string(v->id) + ".pbb");
    ok = writeFile(vdir + "/" + keep.back(), writeBlueprint(vb, rules_.parts()), errors) && ok;
  }
  for (const auto& e : fs::directory_iterator(u8path(vdir), ec)) {
    const std::string name = e.path().filename().string();
    if (name.size() > 5 && name[0] == 'v' && name.ends_with(".pbb") && std::find(keep.begin(), keep.end(), name) == keep.end())
      fs::remove(e.path(), ec);
  }
  return ok;
}

bool SurvivalWorld::readInfo(const std::string& dir, WorldInfo& out, double* time, std::string& errors) {
  json::Document doc;
  if (!doc.loadFile(dir + "/world.json", errors)) return false;
  const json::Value r = doc.root();
  if (r.str("format") != "polybrick.world") {
    errors += dir + "/world.json: not a PolyBrick world\n";
    return false;
  }
  if (r.integer("version", 0) > kWorldFormatVersion) {
    errors += dir + "/world.json: saved by a newer version of PolyBrick\n";
    return false;
  }
  out.name = r.str("name", "World");
  out.created = r.str("created");
  out.game = r.str("game");
  out.gen = readSettings(r.get("generator"));
  if (!difficultyFromId(r.str("difficulty", "normal"), out.difficulty)) out.difficulty = Difficulty::Normal;
  out.dayMinutes = float(r.number("dayMinutes", 24));
  out.seasonDays = clampSeasonDays(int(r.integer("seasonDays", kDefaultSeasonDays)));
  // Worlds from before 0.13.0 get the default for their difficulty.
  if (!spoilageFromId(r.str("spoilage"), out.spoilage)) out.spoilage = defaultSpoilage(out.difficulty);
  if (time) *time = r.number("time", 0);
  return true;
}

bool SurvivalWorld::load(const std::string& dir, std::string& errors) {
  json::Document doc;
  if (!doc.loadFile(dir + "/world.json", errors)) return false;
  const json::Value r = doc.root();
  if (r.str("format") != "polybrick.world" || r.integer("version", 0) > kWorldFormatVersion) {
    errors += dir + "/world.json: not a world this version can read\n";
    return false;
  }
  // The generator settings must be the ones this world was made with (the constructor took them from readInfo).
  time_ = r.number("time", 0);
  rolls_ = std::strtoull(r.str("rolls", "0").c_str(), nullptr, 10);

  const json::Value p = r.get("player");
  player_ = Player();
  player_.inv.setRules(&rules_);
  player_.pos = readVec(p.get("pos"));
  player_.spawn = readVec(p.get("spawn"), player_.pos);
  player_.yaw = float(p.number("yaw", 0));
  player_.pitch = float(p.number("pitch", 0));
  player_.hotbar = int(std::clamp<std::int64_t>(p.integer("hotbar", 0), 0, Inventory::kHotbar - 1));
  const json::Value nd = p.get("needs");
  player_.needs.health = float(nd.number("health", 100));
  player_.needs.hunger = float(nd.number("hunger", 100));
  player_.needs.thirst = float(nd.number("thirst", 100));
  player_.needs.stamina = float(nd.number("stamina", 100));
  player_.needs.warmth = float(nd.number("warmth", 100));
  // Worlds from before 0.8.0 have no diet: start it comfortably fed.
  const json::Value diet = nd.get("diet");
  for (int i = 0; i < kNutrients; ++i)
    player_.needs.diet[std::size_t(i)] = std::clamp(float(diet.number(nutrientId(Nutrient(i)), 70)), 0.0f, 100.0f);
  const json::Value fat = p.get("fatigue");
  for (const std::string& k : fat.keys()) player_.fatigue[k] = std::max(0.0f, float(fat.number(k.c_str(), 0)));
  player_.dead = p.get("dead").asBool(false);
  player_.sick = std::max(0.0f, float(p.number("sick", 0)));
  player_.retch = float(p.number("retch", 0));
  player_.tipsy = std::clamp(float(p.number("tipsy", 0)), 0.0f, 100.0f);
  player_.skills = {};
  const json::Value sk = p.get("skills");
  for (int i = 0; i < kSkills; ++i) player_.skills[std::size_t(i)] = std::max(0.0f, float(sk.number(skillId(Skill(i)), 0)));
  player_.worn = {};
  player_.blocking = false;
  {
    std::size_t k = 0;
    for (json::Value s : p.get("worn").items()) {
      if (k >= player_.worn.size()) break;
      if (s.isArray() && s.size() >= 2) {
        const ItemIndex it = rules_.findItem(std::string(s.at(0).asString()));
        // Only into the slot it belongs in (a renamed or changed item is dropped).
        if (it != kNoItem && rules_.item(it).wearable() && std::size_t(rules_.item(it).wornSlot()) == k)
          player_.worn[k] = {it, 1, float(s.at(1).asNumber())};
      }
      ++k;
    }
  }
  projectiles_.clear();
  for (json::Value a : p.get("spent").items()) {
    if (!a.isArray() || a.size() < 8) continue;
    Projectile pr;
    pr.ammo = rules_.findItem(std::string(a.at(0).asString()));
    if (pr.ammo == kNoItem) continue;
    pr.id = nextProjectile_++;
    pr.pos = {a.at(1).asNumber(), a.at(2).asNumber(), a.at(3).asNumber()};
    pr.vel = {a.at(4).asNumber(), a.at(5).asNumber(), a.at(6).asNumber()};
    pr.age = float(a.at(7).asNumber());
    pr.landed = pr.keep = true;
    projectiles_.push_back(pr);
  }
  std::string warnings;
  std::size_t i = 0;
  for (json::Value s : p.get("slots").items()) {
    if (i >= player_.inv.slots.size()) break;
    readStack(s, rules_, player_.inv.slots[i], warnings);
    ++i;
  }
  for (json::Value e : p.get("parts").items()) {
    const PartIndex pi = rules_.parts().findPart(e.at(0).asString());
    const MaterialIndex m = rules_.parts().findMaterial(e.at(1).asString());
    if (pi != kNoPart && m != kNone16) player_.inv.addPart(pi, m, int(e.at(2).asInt()));
  }
  readJobs(p.get("handQueue"), rules_, player_.handQueue, warnings);
  readTray(p.get("handOutput"), rules_, player_.handOutput);

  stations_.clear();
  for (json::Value s : r.get("stations").items()) {
    Station st;
    st.id = std::uint32_t(s.integer("id", 0));
    st.vessel = std::uint32_t(s.integer("vessel", 0));
    st.def = rules_.findStation(s.str("station"));
    if (st.def == kHand || st.id == 0) {
      warnings += "unknown workstation " + s.str("station") + " was dropped\n";
      continue;
    }
    const json::Value c = s.get("cell");
    st.cell = {c.at(0).asInt(), c.at(1).asInt(), c.at(2).asInt()};
    st.rot = int(s.integer("rot", 0)) & 3;
    st.fuel = float(s.number("fuel", 0));
    st.lit = s.get("lit").asBool(false) && st.fuel > 0;
    readJobs(s.get("queue"), rules_, st.queue, warnings);
    readTray(s.get("output"), rules_, st.output);
    // A container's slots (more than its data now has are tipped into what's left, or lost).
    st.items.resize(std::size_t(rules_.station(st.def).slots));
    st.updated = s.number("updated", time_);
    std::size_t k = 0;
    for (json::Value it : s.get("items").items()) {
      ItemStack stack;
      const bool ok = readStack(it, rules_, stack, warnings);
      if (k < st.items.size()) st.items[k] = stack;
      else if (ok && addToStacks(st.items, &rules_, stack.item, stack.count, stack.durability, stack.fresh) > 0)
        warnings += "a container had more than fits in it now; the rest was lost\n";
      ++k;
    }
    stations_.push_back(std::move(st));
  }
  nextStation_ = std::uint32_t(r.integer("nextStation", 1));
  for (const Station& s : stations_) nextStation_ = std::max(nextStation_, s.id + 1);

  harvested_.clear();
  for (json::Value h : r.get("harvested").items())
    harvested_[std::strtoull(std::string(h.at(0).asString()).c_str(), nullptr, 10)] = h.at(1).asNumber();
  plots_.clear();
  for (json::Value pv : r.get("plots").items()) {
    const json::Value c = pv.get("cell");
    if (!c.isArray() || c.size() < 3) continue;
    Plot pl;
    pl.cell = {c.at(0).asInt(), c.at(1).asInt(), c.at(2).asInt()};
    pl.cell.x = floorDiv(pl.cell.x, kPlotSpan) * kPlotSpan;
    pl.cell.z = floorDiv(pl.cell.z, kPlotSpan) * kPlotSpan;
    const std::string cropId = pv.str("crop", "");
    pl.crop = cropId.empty() ? kNoCrop : rules_.findCrop(cropId);
    if (!cropId.empty() && pl.crop == kNoCrop) warnings += "plot: unknown crop " + cropId + " dropped\n";
    pl.growth = std::clamp(float(pv.number("growth", 0)), 0.0f, 1.0f);
    pl.water = std::max(0.0f, float(pv.number("water", 0)));
    pl.dryDays = int(pv.integer("dryDays", 0));
    pl.fertility = std::clamp(float(pv.number("fertility", 60)), 0.0f, 100.0f);
    pl.ripeDays = int(pv.integer("ripeDays", 0));
    pl.dead = pv.get("dead").asBool(false);
    pl.nearWater = pv.get("nearWater").asBool(false);
    pl.day = int(pv.integer("day", 0));
    pl.perennial = pl.crop != kNoCrop && rules_.crop(pl.crop).perennial;
    if (pl.perennial) {
      pl.fruit = pv.get("fruit").asBool(false);
      pl.fruitedDay = int(pv.integer("fruitedDay", -1));
      pl.chilled = pv.get("chilled").asBool(true);
      pl.blightDay = int(pv.integer("blightDay", -1));
    }
    plots_[plotKey(pl.cell.x, pl.cell.z)] = pl;
  }
  if (life_) {
    life_->clear();
    life_->read(r.get("life"), warnings);
  }

  // Terrain (with the day's ice first, so the holes cut in it come back).
  terrain_.setIceYear(snowYear());
  terrain_.clearEdits();
  json::Document td;
  std::string terr;
  if (td.loadFile(dir + "/terrain.json", terr)) {
    const json::Value tr = td.root();
    std::vector<world::Mat> table;
    for (json::Value m : tr.get("materials").items()) {
      world::Mat mm = world::Mat::Stone;
      if (!world::matFromId(std::string(m.asString()), mm)) warnings += "unknown terrain material\n";
      table.push_back(mm);
    }
    const json::Value cells = tr.get("cells");
    for (std::size_t k = 0; k + 3 < cells.size(); k += 4) {
      const std::int64_t m = cells.at(k + 3).asInt();
      if (m < 0 || std::size_t(m) >= table.size()) continue;
      terrain_.setCell(cells.at(k).asInt(), cells.at(k + 1).asInt(), cells.at(k + 2).asInt(), table[std::size_t(m)]);
    }
  } else if (fs::exists(u8path(dir + "/terrain.json"))) {
    errors += terr;
    return false;
  }

  // Constructions: added in id order without the "must connect" rule, so every saved part comes back as it was.
  scene_.clear();
  if (fs::exists(u8path(dir + "/build.pbb"))) {
    Blueprint bp;
    if (!loadBlueprintFile(dir + "/build.pbb", rules_.parts(), bp, errors)) return false;
    std::sort(bp.parts.begin(), bp.parts.end(), [](auto& a, auto& b) { return a.id < b.id; });
    PlacementOptions opt;
    opt.requireConnection = false;
    PartId maxId = 0;
    for (const PartInstance& part : bp.parts) {
      std::string why;
      if (!scene_.addPart(part, opt, &why)) warnings += "a saved part could not be restored: " + why + "\n";
      maxId = std::max(maxId, part.id);
    }
    scene_.setNextId(std::max(scene_.nextId(), maxId + 1));
    if (!bp.missing.empty()) warnings += std::to_string(bp.missing.size()) + " parts from missing data packs were dropped\n";
    scene_.takeEvents();
  }

  // Vessels: their parts, then where they are and how they lie, then the stations aboard.
  vessels_.clear();
  helm_ = aboard_ = 0;
  nextVessel_ = std::uint32_t(r.integer("nextVessel", 1));
  for (json::Value e : r.get("vessels").items()) {
    auto v = std::make_unique<Vessel>(rules_.parts());
    v->id = std::uint32_t(e.integer("id", 0));
    if (v->id == 0) continue;
    nextVessel_ = std::max(nextVessel_, v->id + 1);
    Blueprint vb;
    std::string verr;
    if (!loadBlueprintFile(dir + "/vessels/v" + std::to_string(v->id) + ".pbb", rules_.parts(), vb, verr)) {
      warnings += "a vessel's parts could not be read: " + verr;
      continue;
    }
    std::sort(vb.parts.begin(), vb.parts.end(), [](auto& a, auto& b) { return a.id < b.id; });
    PlacementOptions opt;
    opt.requireConnection = false;
    PartId maxId = 0;
    for (const PartInstance& part : vb.parts) {
      std::string why;
      if (!v->scene().addPart(part, opt, &why)) warnings += "a vessel's part could not be restored: " + why + "\n";
      maxId = std::max(maxId, part.id);
    }
    v->scene().setNextId(std::max(v->scene().nextId(), maxId + 1));
    v->scene().takeEvents();
    v->pos = readVec(e.get("pos"));
    const json::Value q = e.get("rot");
    v->rot = quatNormalize({q.at(0).asNumber(1), q.at(1).asNumber(), q.at(2).asNumber(), q.at(3).asNumber()});
    v->vel = readVec(e.get("vel"));
    v->spin = readVec(e.get("spin"));
    v->helm.sails = e.get("sails").asBool(false);
    v->anchored = e.get("anchored").asBool(false);
    if (v->anchored) v->anchorAt = readVec(e.get("anchorAt"));
    std::vector<float> fill;
    for (json::Value f : e.get("fill").items()) fill.push_back(float(f.asNumber()));
    refreshVessel(*v);
    v->setFill(fill);
    vessels_.push_back(std::move(v));
  }
  // Stations aboard a vessel that's gone are dropped.
  std::erase_if(stations_, [&](const Station& s) {
    if (!s.vessel || vessel(s.vessel)) return false;
    warnings += "a workstation aboard a lost vessel was dropped\n";
    return true;
  });
  if (!warnings.empty()) errors += warnings;  // not fatal: the world loaded
  return true;
}

}  // namespace pb::survival
