#include "survival/Rules.hpp"

#include <algorithm>
#include <cmath>

#include "core/util/Json.hpp"

namespace pb::survival {

namespace {

constexpr StationIndex kUnresolvedStation = 0xFFFE;

bool header(const json::Value& root, const char* format, const std::string& path, std::string& errors) {
  if (root.str("format") != format) {
    errors += path + ": expected \"format\": \"" + format + "\"\n";
    return false;
  }
  if (root.integer("version", 0) != 1) {
    errors += path + ": unsupported version (this build reads version 1)\n";
    return false;
  }
  return true;
}

void rgb(const json::Value& v, std::uint8_t& r, std::uint8_t& g, std::uint8_t& b) {
  std::int64_t c[3] = {r, g, b};
  if (v.ints(c, 3)) {
    r = std::uint8_t(std::clamp<std::int64_t>(c[0], 0, 255));
    g = std::uint8_t(std::clamp<std::int64_t>(c[1], 0, 255));
    b = std::uint8_t(std::clamp<std::int64_t>(c[2], 0, 255));
  }
}

std::vector<std::string> strings(const json::Value& arr) {
  std::vector<std::string> out;
  for (json::Value v : arr.items()) out.emplace_back(v.asString());
  return out;
}

}  // namespace

ItemIndex Rules::findItem(const std::string& id) const {
  auto it = itemIds_.find(id);
  return it == itemIds_.end() ? kNoItem : it->second;
}

StationIndex Rules::findStation(const std::string& id) const {
  for (std::size_t i = 0; i < stations_.size(); ++i)
    if (stations_[i].id == id) return StationIndex(i);
  return kHand;
}

ProcessIndex Rules::findProcess(const std::string& id) const {
  auto it = processIds_.find(id);
  return it == processIds_.end() ? ProcessIndex(processes_.size()) : it->second;
}

ProcessIndex Rules::partProcess(PartIndex part, MaterialIndex material) const {
  auto it = partProcesses_.find((std::uint64_t(part) << 16) | material);
  return it == partProcesses_.end() ? ProcessIndex(processes_.size()) : it->second;
}

int Rules::partCells(const PartDef& d) {
  const TickBox& b = d.bounds;
  const std::int64_t sx = std::max<std::int64_t>(1, (b.max.x - b.min.x + kTicksPerStud - 1) / kTicksPerStud);
  const std::int64_t sz = std::max<std::int64_t>(1, (b.max.z - b.min.z + kTicksPerStud - 1) / kTicksPerStud);
  const std::int64_t sy = std::max<std::int64_t>(1, (b.max.y - b.min.y + kTicksPerPlate - 1) / kTicksPerPlate);
  return int(sx * sz * sy);
}

ItemIndex Rules::digItem(world::Mat m) const {
  const std::size_t i = std::size_t(m);
  return i < digItems_.size() ? digItems_[i] : kNoItem;
}

bool Rules::load(const std::string& dir, const PartLibrary& parts, std::string& errors) {
  parts_ = &parts;
  items_.clear();
  itemIds_.clear();
  stations_.clear();
  processes_.clear();
  processIds_.clear();
  manufacturing_.clear();
  partProcesses_.clear();
  bool ok = loadItems(dir + "/items.json", errors);
  ok = loadStations(dir + "/stations.json", errors) && ok;
  ok = loadProcesses(dir + "/processes.json", errors) && ok;
  ok = loadManufacturing(dir + "/manufacturing.json", errors) && ok;

  digItems_.assign(world::kMatCount, kNoItem);
  for (int m = 0; m < world::kMatCount; ++m) {
    const char* id = world::matInfo(world::Mat(m)).digItem;
    if (id && *id) {
      digItems_[m] = findItem(id);
      if (digItems_[m] == kNoItem) {
        errors += dir + "/items.json: terrain material " + world::matInfo(world::Mat(m)).id + " digs up " + id +
                  ", which is not an item\n";
        ok = false;
      }
    }
  }
  return ok;
}

bool Rules::loadItems(const std::string& path, std::string& errors) {
  json::Document doc;
  if (!doc.loadFile(path, errors)) return false;
  if (!header(doc.root(), "polybrick.items", path, errors)) return false;
  bool ok = true;
  std::vector<std::pair<ItemIndex, std::string>> returns;
  for (json::Value v : doc.root().get("items").items()) {
    ItemDef d;
    d.id = v.str("id");
    d.name = v.str("name", d.id);
    d.description = v.str("description");
    if (d.id.empty() || itemIds_.count(d.id)) {
      errors += path + ": an item has a missing or repeated id \"" + d.id + "\"\n";
      ok = false;
      continue;
    }
    d.fuelSeconds = float(v.number("fuel", 0));
    json::Value t = v.get("tool");
    if (t.exists()) {
      d.isTool = true;
      d.tool.kind = t.str("kind");
      d.tool.tier = int(t.integer("tier", 0));
      d.tool.speed = float(t.number("speed", 1));
      d.tool.durability = int(t.integer("durability", 100));
      d.tool.damage = float(t.number("damage", 0));
      d.tool.reach = float(t.number("reach", 0));
      d.tool.swing = float(t.number("swing", 0));
    }
    d.stack = int(v.integer("stack", d.isTool ? 1 : 50));
    if (d.stack < 1) d.stack = 1;
    json::Value f = v.get("food");
    if (f.exists()) {
      d.isFood = true;
      d.food.hunger = float(f.number("hunger", 0));
      d.food.thirst = float(f.number("thirst", 0));
      d.food.health = float(f.number("health", 0));
      for (int n = 0; n < kNutrients; ++n) d.food.nutrients[std::size_t(n)] = float(f.number(nutrientId(Nutrient(n)), 0));
      for (const std::string& k : f.keys())
        if (Nutrient x; k != "hunger" && k != "thirst" && k != "health" && !nutrientFromId(k, x))
        {
          errors += path + ": item " + d.id + ": unknown food value '" + k + "'\n";
          ok = false;
        }
    }
    const std::string place = v.str("place");
    if (!place.empty()) {
      world::Mat m;
      if (world::matFromId(place, m)) {
        d.placesTerrain = true;
        d.terrain = m;
      } else {
        // A station: loadStations (which runs next) claims the item, and reports it if no station does.
        d.placesStation = kUnresolvedStation;
      }
    }
    rgb(v.get("color"), d.r, d.g, d.b);
    const std::string ret = v.str("returns");
    if (!ret.empty()) returns.push_back({ItemIndex(items_.size()), ret});
    itemIds_[d.id] = ItemIndex(items_.size());
    items_.push_back(std::move(d));
  }
  for (auto& [i, id] : returns) {
    items_[i].returns = findItem(id);
    if (items_[i].returns == kNoItem) {
      errors += path + ": " + items_[i].id + " returns unknown item " + id + "\n";
      ok = false;
    }
  }
  return ok;
}

bool Rules::loadStations(const std::string& path, std::string& errors) {
  json::Document doc;
  if (!doc.loadFile(path, errors)) return false;
  if (!header(doc.root(), "polybrick.stations", path, errors)) return false;
  bool ok = true;
  std::vector<std::pair<StationIndex, std::string>> nearby;
  for (json::Value v : doc.root().get("stations").items()) {
    StationDef d;
    d.id = v.str("id");
    d.name = v.str("name", d.id);
    if (d.id.empty() || findStation(d.id) != kHand) {
      errors += path + ": a station has a missing or repeated id \"" + d.id + "\"\n";
      ok = false;
      continue;
    }
    d.item = findItem(v.str("item"));
    if (d.item == kNoItem) {
      errors += path + ": station " + d.id + " names an unknown item\n";
      ok = false;
    }
    std::int64_t fp[3] = {3, 3, 3};
    v.get("footprint").ints(fp, 3);
    for (int k = 0; k < 3; ++k) d.footprint[k] = int(std::clamp<std::int64_t>(fp[k], 1, 64));
    d.fuel = v.get("fuel").asBool(false);
    d.warmth = float(v.number("warmth", 0));
    d.radius = float(v.number("radius", 0));
    if (v.get("light").exists()) {
      d.hasLight = true;
      rgb(v.get("light"), d.light[0], d.light[1], d.light[2]);
    }
    for (json::Value m : v.get("models").items()) {
      StationModel sm{m.str("mesh")};
      rgb(m.get("color"), sm.r, sm.g, sm.b);
      d.models.push_back(sm);
    }
    for (json::Value m : v.get("modelsLit").items()) {
      StationModel sm{m.str("mesh")};
      rgb(m.get("color"), sm.r, sm.g, sm.b);
      d.modelsLit.push_back(sm);
    }
    const std::string nb = v.str("needsNearby");
    if (!nb.empty()) nearby.push_back({StationIndex(stations_.size()), nb});
    if (d.item != kNoItem) items_[d.item].placesStation = StationIndex(stations_.size());
    stations_.push_back(std::move(d));
  }
  for (auto& [i, id] : nearby) {
    stations_[i].needsNearby = findStation(id);
    if (stations_[i].needsNearby == kHand) {
      errors += path + ": station " + stations_[i].id + " needs unknown station " + id + "\n";
      ok = false;
    }
  }
  // Every item that says it places a station must have been claimed by one.
  for (const ItemDef& it : items_)
    if (it.placesStation == kUnresolvedStation) {
      errors += path + ": item " + it.id + " places a station that doesn't exist\n";
      ok = false;
    }
  return ok;
}

bool Rules::loadProcesses(const std::string& path, std::string& errors) {
  json::Document doc;
  if (!doc.loadFile(path, errors)) return false;
  if (!header(doc.root(), "polybrick.processes", path, errors)) return false;
  bool ok = true;
  for (json::Value v : doc.root().get("processes").items()) {
    ProcessDef d;
    d.id = v.str("id");
    d.name = v.str("name", d.id);
    auto fail = [&](const std::string& why) {
      errors += path + ": process " + d.id + ": " + why + "\n";
      ok = false;
    };
    if (d.id.empty() || processIds_.count(d.id)) {
      fail("missing or repeated id");
      continue;
    }
    const std::string st = v.str("station", "hand");
    d.station = st == "hand" ? kHand : findStation(st);
    if (st != "hand" && d.station == kHand) fail("unknown station " + st);
    d.seconds = float(std::max(0.1, v.number("seconds", 1)));
    d.tools = strings(v.get("tools"));
    for (json::Value a : v.get("inputs").items()) {
      Amount am{findItem(a.str("item")), int(a.integer("count", 1))};
      if (am.item == kNoItem) fail("unknown input " + a.str("item"));
      else d.inputs.push_back(am);
    }
    for (json::Value a : v.get("outputs").items()) {
      Output o;
      o.item = findItem(a.str("item"));
      o.count = int(a.integer("count", 1));
      if (o.item == kNoItem) fail("unknown output " + a.str("item"));
      else d.outputs.push_back(o);
    }
    if (d.outputs.empty()) fail("makes nothing");
    processIds_[d.id] = ProcessIndex(processes_.size());
    processes_.push_back(std::move(d));
  }
  return ok;
}

bool Rules::loadManufacturing(const std::string& path, std::string& errors) {
  json::Document doc;
  if (!doc.loadFile(path, errors)) return false;
  if (!header(doc.root(), "polybrick.manufacturing", path, errors)) return false;
  bool ok = true;
  for (json::Value v : doc.root().get("materials").items()) {
    ManufacturingRule r;
    const std::string mat = v.str("material");
    r.material = parts_->findMaterial(mat);
    r.station = findStation(v.str("station"));
    r.input = findItem(v.str("input"));
    if (r.material == kNone16 || r.station == kHand || r.input == kNoItem) {
      errors += path + ": the rule for " + mat + " names an unknown material, station or input\n";
      ok = false;
      continue;
    }
    r.cellsPerItem = float(std::max(0.1, v.number("cellsPerItem", 6)));
    r.tools = strings(v.get("tools"));
    r.baseSeconds = float(v.number("baseSeconds", 2));
    r.secondsPerCell = float(v.number("secondsPerCell", 0.25));
    manufacturing_.push_back(r);
  }
  // One process per (part, material) the part allows and a rule covers.
  for (const ManufacturingRule& r : manufacturing_) {
    const MaterialDef& md = parts_->material(r.material);
    for (PartIndex pi = 0; pi < parts_->parts().size(); ++pi) {
      const PartDef& pd = parts_->part(pi);
      if (std::find(pd.materials.begin(), pd.materials.end(), r.material) == pd.materials.end()) continue;
      const int cells = partCells(pd);
      ProcessDef d;
      d.id = "make:" + pd.id + ":" + md.id;
      d.name = pd.name + " (" + md.name + ")";
      d.station = r.station;
      d.inputs.push_back({r.input, std::max(1, int(std::ceil(cells / r.cellsPerItem - 1e-9)))});
      d.tools = r.tools;
      Output o;
      o.part = pi;
      o.material = r.material;
      o.count = 1;
      d.outputs.push_back(o);
      d.seconds = r.baseSeconds + r.secondsPerCell * float(cells);
      d.isPart = true;
      partProcesses_[(std::uint64_t(pi) << 16) | r.material] = ProcessIndex(processes_.size());
      processIds_[d.id] = ProcessIndex(processes_.size());
      processes_.push_back(std::move(d));
    }
  }
  return ok;
}

WeaponStats Rules::weapon(ItemIndex item) const {
  WeaponStats w;  // bare hands
  if (item == kNoItem || item >= items_.size() || !items_[item].isTool) return w;
  const ToolInfo& t = items_[item].tool;
  struct Kind {
    const char* kind;
    float damage, reach, swing;
    life::DamageType type;
  };
  static const Kind kinds[] = {
      {"knife", 7, 2.6f, 0.45f, life::DamageType::Cut},    {"axe", 10, 3.0f, 0.75f, life::DamageType::Cut},
      {"pick", 9, 3.0f, 0.8f, life::DamageType::Pierce},   {"hammer", 9, 2.8f, 0.75f, life::DamageType::Blunt},
      {"shovel", 6, 3.0f, 0.7f, life::DamageType::Blunt},  {"spear", 15, 3.6f, 0.7f, life::DamageType::Pierce},
  };
  for (const Kind& k : kinds)
    if (t.kind == k.kind) {
      w.damage = k.damage * (1.0f + 0.3f * float(t.tier));
      w.reach = k.reach;
      w.swing = k.swing;
      w.type = k.type;
    }
  if (t.damage > 0) w.damage = t.damage;
  if (t.reach > 0) w.reach = t.reach;
  if (t.swing > 0) w.swing = t.swing;
  return w;
}

}  // namespace pb::survival
