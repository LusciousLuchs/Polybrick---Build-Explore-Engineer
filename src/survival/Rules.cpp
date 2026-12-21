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
  crops_.clear();
  bool ok = loadItems(dir + "/items.json", errors);
  ok = loadStations(dir + "/stations.json", errors) && ok;
  ok = loadProcesses(dir + "/processes.json", errors) && ok;
  ok = loadManufacturing(dir + "/manufacturing.json", errors) && ok;
  ok = loadCrops(dir + "/crops.json", errors) && ok;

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
  std::vector<std::pair<ItemIndex, std::string>> returns, rotsTo;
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
      d.tool.stagger = float(t.number("stagger", -1));
      d.tool.sweep = float(t.number("sweep", -1));
      d.tool.charge = float(t.number("charge", 0));
      d.tool.stamina = float(t.number("stamina", 0));
      d.tool.type = t.str("type");
      d.tool.ammo = t.str("ammo");
      d.tool.draw = float(t.number("draw", 0));
      d.tool.launch = float(t.number("launch", 0));
      d.tool.power = float(t.number("power", 0));
      life::DamageType dt;
      if (!d.tool.type.empty() && !life::damageTypeFromId(d.tool.type, dt)) {
        errors += path + ": item " + d.id + ": unknown damage type '" + d.tool.type + "'\n";
        ok = false;
      }
    }
    json::Value am = v.get("ammo");
    if (am.exists()) {
      d.isAmmo = true;
      d.ammo.kind = am.str("kind");
      d.ammo.damage = float(am.number("damage", 8));
      d.ammo.stagger = float(am.number("stagger", 0));
      d.ammo.recover = float(am.number("recover", 0.5));
      const std::string ty = am.str("type", "pierce");
      if (d.ammo.kind.empty() || !life::damageTypeFromId(ty, d.ammo.type)) {
        errors += path + ": item " + d.id + ": ammo needs a kind and a known damage type\n";
        ok = false;
      }
    }
    if (json::Value a = v.get("armor"); a.exists()) {
      d.isArmor = true;
      const std::string slot = a.str("slot", "body");
      if (slot == "head") d.armor.slot = WornSlot::Head;
      else if (slot == "body") d.armor.slot = WornSlot::Body;
      else {
        errors += path + ": item " + d.id + ": armour slot must be head or body\n";
        ok = false;
      }
      d.armor.cut = float(a.number("cut", 0));
      d.armor.blunt = float(a.number("blunt", 0));
      d.armor.pierce = float(a.number("pierce", 0));
      d.armor.weight = float(a.number("weight", 0));
      d.armor.warmth = float(a.number("warmth", 0));
      d.armor.durability = int(a.integer("durability", 200));
      for (float x : {d.armor.cut, d.armor.blunt, d.armor.pierce})
        if (x < 0 || x > 0.9f) {
          errors += path + ": item " + d.id + ": armour protection must be 0..0.9\n";
          ok = false;
          break;
        }
    }
    if (json::Value sh = v.get("shield"); sh.exists()) {
      d.isShield = true;
      d.shield.block = float(sh.number("block", 0.5));
      d.shield.arc = float(sh.number("arc", 60));
      d.shield.stamina = float(sh.number("stamina", 0.5));
      d.shield.weight = float(sh.number("weight", 2));
      d.shield.durability = int(sh.integer("durability", 200));
      if (d.shield.block <= 0 || d.shield.block > 1) {
        errors += path + ": item " + d.id + ": a shield blocks a share of 0..1\n";
        ok = false;
      }
    }
    d.stack = int(v.integer("stack", d.isTool || d.isArmor || d.isShield ? 1 : 50));
    if (d.stack < 1) d.stack = 1;
    json::Value f = v.get("food");
    if (f.exists()) {
      d.isFood = true;
      d.food.hunger = float(f.number("hunger", 0));
      d.food.thirst = float(f.number("thirst", 0));
      d.food.health = float(f.number("health", 0));
      d.food.strength = float(f.number("strength", 0));
      for (int n = 0; n < kNutrients; ++n) d.food.nutrients[std::size_t(n)] = float(f.number(nutrientId(Nutrient(n)), 0));
      for (const std::string& k : f.keys())
        if (Nutrient x; k != "hunger" && k != "thirst" && k != "health" && k != "strength" && !nutrientFromId(k, x))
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
    d.shelf = float(v.number("shelf", 0));
    d.dry = v.get("dry").asBool(false);
    d.cooked = v.get("cooked").asBool(false);
    if (d.shelf < 0) {
      errors += path + ": item " + d.id + ": shelf (days it keeps) can't be negative\n";
      ok = false;
      d.shelf = 0;
    }
    d.melt = float(v.number("melt", 0));
    if (d.melt < 0 || (d.melt > 0 && d.shelf > 0)) {
      errors += path + ": item " + d.id + ": melt (days a piece lasts at 1 C) must be positive, and not on food that spoils\n";
      ok = false;
      d.melt = 0;
    }
    if (d.shelf > 0) rotsTo.push_back({ItemIndex(items_.size()), v.str("rotsTo", "pb:rot")});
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
  // Rotten food turns into rot (or what the item says), which must not spoil itself.
  for (auto& [i, id] : rotsTo) {
    items_[i].rotsTo = findItem(id);
    if (items_[i].rotsTo == kNoItem || items_[i].rotsTo == i || items_[items_[i].rotsTo].shelf > 0) {
      errors += path + ": " + items_[i].id + " rots into " + id + ", which is not an item that keeps\n";
      ok = false;
      items_[i].rotsTo = kNoItem;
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
    if (json::Value c = v.get("container"); c.exists()) {
      d.slots = int(std::clamp<std::int64_t>(c.integer("slots", 9), 1, 54));
      d.dryKeep = float(std::max(1.0, c.number("dry", 1)));
      d.insulation = float(std::max(0.0, c.number("insulation", 0)));
    }
    d.sun = v.get("sun").asBool(false);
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
  // Parts with recipes of their own (boat parts: a sail is cloth and cordage, not so many planks).
  std::vector<bool> ownRecipe(parts_->parts().size(), false);
  for (json::Value v : doc.root().get("parts").items()) {
    const std::string id = v.str("part"), mat = v.str("material");
    ProcessDef d;
    Output o;
    o.part = parts_->findPart(id);
    o.material = parts_->findMaterial(mat);
    d.station = findStation(v.str("station"));
    auto fail = [&](const std::string& why) {
      errors += path + ": the recipe for " + id + ": " + why + "\n";
      ok = false;
    };
    if (o.part == kNoPart || o.material == kNone16 || d.station == kHand) {
      fail("names an unknown part, material or station");
      continue;
    }
    const PartDef& pd = parts_->part(o.part);
    if (std::find(pd.materials.begin(), pd.materials.end(), o.material) == pd.materials.end()) {
      fail("the part can't be made in " + mat);
      continue;
    }
    for (json::Value a : v.get("inputs").items()) {
      Amount am{findItem(a.str("item")), int(a.integer("count", 1))};
      if (am.item == kNoItem || am.count < 1) fail("unknown input " + a.str("item"));
      else d.inputs.push_back(am);
    }
    if (d.inputs.empty()) {
      fail("needs inputs");
      continue;
    }
    d.id = "make:" + pd.id + ":" + parts_->material(o.material).id;
    d.name = pd.name;
    d.tools = strings(v.get("tools"));
    d.seconds = float(std::max(0.1, v.number("seconds", 10)));
    d.isPart = true;
    d.outputs.push_back(o);
    ownRecipe[o.part] = true;
    partProcesses_[(std::uint64_t(o.part) << 16) | o.material] = ProcessIndex(processes_.size());
    processIds_[d.id] = ProcessIndex(processes_.size());
    processes_.push_back(std::move(d));
  }
  // One process per (part, material) the part allows and a rule covers.
  for (const ManufacturingRule& r : manufacturing_) {
    const MaterialDef& md = parts_->material(r.material);
    for (PartIndex pi = 0; pi < parts_->parts().size(); ++pi) {
      const PartDef& pd = parts_->part(pi);
      if (ownRecipe[pi]) continue;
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

float ArmorInfo::against(life::DamageType t) const {
  switch (t) {
    case life::DamageType::Blunt: return blunt;
    case life::DamageType::Cut: case life::DamageType::Claw: return cut;
    case life::DamageType::Pierce: case life::DamageType::Sting: return pierce;
    case life::DamageType::Bite: return 0.5f * (cut + pierce);
  }
  return 0;
}

bool Rules::loadCrops(const std::string& path, std::string& errors) {
  json::Document doc;
  if (!doc.loadFile(path, errors)) return false;
  if (!header(doc.root(), "polybrick.crops", path, errors)) return false;
  bool ok = true;
  for (json::Value v : doc.root().get("crops").items()) {
    CropDef d;
    d.id = v.str("id");
    d.name = v.str("name", d.id);
    d.kind = v.str("kind", "root");
    if (d.id.empty() || findCrop(d.id) != kNoCrop) {
      errors += path + ": a crop has a missing or repeated id \"" + d.id + "\"\n";
      ok = false;
      continue;
    }
    auto item = [&](const std::string& id, const char* what) {
      const ItemIndex it = findItem(id);
      if (it == kNoItem) {
        errors += path + ": crop " + d.id + ": " + what + " \"" + id + "\" is not an item\n";
        ok = false;
      }
      return it;
    };
    d.seed = item(v.str("seed"), "seed");
    d.days = std::max(1, int(v.integer("days", 10)));
    double range[2] = {5, 30};
    json::Value g = v.get("grows");
    if (g.isArray() && g.size() >= 2) {
      range[0] = g.at(0).asNumber(5);
      range[1] = g.at(1).asNumber(30);
    }
    d.tempMin = float(range[0]);
    d.tempMax = float(range[1]);
    const std::string frost = v.str("frost", "tender");
    if (frost == "tender") d.killBelow = 0;
    else if (frost == "hardy") d.killBelow = -8;
    else if (frost == "very_hardy") d.killBelow = -12;
    else if (frost == "overwinters") d.overwinters = true;
    else {
      errors += path + ": crop " + d.id + ": unknown frost \"" + frost + "\" (tender, hardy, very_hardy or overwinters)\n";
      ok = false;
    }
    const std::string water = v.str("water", "medium");
    d.wetDays = water == "low" ? 3.0f : water == "high" ? 1.5f : 2.0f;
    if (water != "low" && water != "medium" && water != "high") {
      errors += path + ": crop " + d.id + ": unknown water need \"" + water + "\" (low, medium or high)\n";
      ok = false;
    }
    for (json::Value y : v.get("yields").items()) {
      CropYield cy;
      cy.item = item(y.str("item"), "yield");
      cy.min = int(y.integer("min", 1));
      cy.max = int(y.integer("max", cy.min));
      if (cy.item != kNoItem) d.yields.push_back(cy);
    }
    if (d.yields.empty()) {
      errors += path + ": crop " + d.id + " yields nothing\n";
      ok = false;
    }
    d.fertilityTake = int(v.integer("fertilityTake", 20));
    d.fertilityGive = int(v.integer("fertilityGive", 0));
    json::Value st = v.get("stages");
    if (!st.isArray() || st.size() != 4) {
      errors += path + ": crop " + d.id + " needs four growth stages\n";
      ok = false;
    } else {
      for (std::size_t i = 0; i < 4; ++i) d.stages[i] = std::string(st.at(i).asString());
    }
    json::Value sow = v.get("sow");
    if (sow.isArray()) {
      d.sowSeasons = 0;
      static const char* const kNames[4] = {"spring", "summer", "autumn", "winter"};
      for (json::Value n : sow.items())
        for (int i = 0; i < 4; ++i)
          if (n.asString() == kNames[i]) d.sowSeasons |= std::uint8_t(1 << i);
    }
    d.sowNote = v.str("sowNote");
    d.wildNote = v.str("wildNote");
    d.perennial = v.get("perennial").asBool(false);
    json::Value fruit = v.get("fruit");
    if (fruit.isArray()) {
      static const char* const kNames[4] = {"spring", "summer", "autumn", "winter"};
      for (json::Value n : fruit.items())
        for (int i = 0; i < 4; ++i)
          if (n.asString() == kNames[i]) d.fruitSeasons |= std::uint8_t(1 << i);
    }
    if (d.perennial && d.fruitSeasons == 0) {
      errors += path + ": perennial crop " + d.id + " bears in no season (fruit: [\"autumn\", ...])\n";
      ok = false;
    }
    d.chill = v.get("chill").asBool(false);
    d.lateFrost = v.get("lateFrost").asBool(false);
    crops_.push_back(std::move(d));
  }
  return ok;
}

CropIndex Rules::findCrop(const std::string& id) const {
  for (std::size_t i = 0; i < crops_.size(); ++i)
    if (crops_[i].id == id) return CropIndex(i);
  return kNoCrop;
}

CropIndex Rules::cropForSeed(ItemIndex seed) const {
  if (seed == kNoItem) return kNoCrop;
  for (std::size_t i = 0; i < crops_.size(); ++i)
    if (crops_[i].seed == seed) return CropIndex(i);
  return kNoCrop;
}

WeaponStats Rules::weapon(ItemIndex item) const {
  WeaponStats w;  // bare hands
  if (item == kNoItem || item >= items_.size() || !items_[item].isTool) return w;
  const ToolInfo& t = items_[item].tool;
  struct Kind {
    const char* kind;
    float damage, reach, swing;
    life::DamageType type;
    float stagger, sweep, charge, stamina;
  };
  using DT = life::DamageType;
  // Base values at tier 0; each tier adds 30% damage.
  static const Kind kinds[] = {
      {"knife", 7, 2.6f, 0.45f, DT::Cut, 0, 0, 1, 2},          {"axe", 10, 3.0f, 0.75f, DT::Cut, 0, 0, 1, 3.5f},
      {"pick", 9, 3.0f, 0.8f, DT::Pierce, 0, 0, 1, 3.5f},      {"hammer", 9, 2.8f, 0.75f, DT::Blunt, 0.4f, 0, 1, 3.5f},
      {"shovel", 6, 3.0f, 0.7f, DT::Blunt, 0.2f, 0, 1, 3},     {"spear", 15, 3.6f, 0.7f, DT::Pierce, 0, 0, 1.6f, 3},
      {"hoe", 6, 3.0f, 0.7f, DT::Blunt, 0.2f, 0, 1, 3},       {"sickle", 8, 2.7f, 0.5f, DT::Cut, 0, 0.3f, 1, 2.5f},
      {"flail", 8, 3.0f, 0.85f, DT::Blunt, 0.5f, 0, 1, 4},     {"shears", 6, 2.5f, 0.45f, DT::Cut, 0, 0, 1, 2},
      {"club", 9, 2.8f, 0.8f, DT::Blunt, 0.6f, 0, 1, 4},       {"mace", 13, 2.8f, 0.85f, DT::Blunt, 0.9f, 0, 1, 5},
      {"sword", 12, 3.0f, 0.5f, DT::Cut, 0, 0.5f, 1, 3},       {"war_axe", 17, 3.2f, 0.95f, DT::Cut, 0.3f, 0.35f, 1, 6},
      {"bow", 3, 2.4f, 0.6f, DT::Blunt, 0, 0, 1, 2},           {"sling", 2, 2.4f, 0.55f, DT::Blunt, 0, 0, 1, 2},
      {"javelin", 9, 3.0f, 0.65f, DT::Pierce, 0, 0, 1.3f, 3},  {"atlatl", 3, 2.4f, 0.6f, DT::Blunt, 0, 0, 1, 2},
      {"slingshot", 2, 2.4f, 0.5f, DT::Blunt, 0, 0, 1, 2},
  };
  for (const Kind& k : kinds)
    if (t.kind == k.kind) {
      w.damage = k.damage * (1.0f + 0.3f * float(t.tier));
      w.reach = k.reach;
      w.swing = k.swing;
      w.type = k.type;
      w.stagger = k.stagger;
      w.sweep = k.sweep;
      w.charge = k.charge;
      w.stamina = k.stamina;
    }
  if (t.damage > 0) w.damage = t.damage;
  if (t.reach > 0) w.reach = t.reach;
  if (t.swing > 0) w.swing = t.swing;
  if (t.stagger >= 0) w.stagger = t.stagger;
  if (t.sweep >= 0) w.sweep = t.sweep;
  if (t.charge > 0) w.charge = t.charge;
  if (t.stamina > 0) w.stamina = t.stamina;
  if (!t.type.empty()) life::damageTypeFromId(t.type, w.type);
  if (!t.ammo.empty()) {
    w.ranged = true;
    w.ammo = t.ammo;
    w.draw = t.draw > 0 ? t.draw : 0.8f;
    w.launch = t.launch > 0 ? t.launch : 40.0f;
    w.power = t.power > 0 ? t.power : 1.0f;
  }
  return w;
}

}  // namespace pb::survival
