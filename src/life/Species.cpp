#include "life/Species.hpp"

#include <algorithm>

#include "core/util/Json.hpp"

namespace pb::life {

namespace {

template <class E, std::size_t N>
bool fromId(const char* const (&ids)[N], const std::string& id, E& out) {
  for (std::size_t i = 0; i < N; ++i)
    if (id == ids[i]) {
      out = E(i);
      return true;
    }
  return false;
}

const char* const kTemperaments[] = {"skittish", "wary", "defensive", "territorial", "predator", "hostile"};
const char* const kKinds[] = {"neutral", "enemy"};
const char* const kKindNames[] = {"Neutral", "Enemy"};
const char* const kSchedules[] = {"day", "night", "twilight", "always"};
const char* const kDiets[] = {"grazer", "browser", "omnivore", "carnivore"};
const char* const kDamage[] = {"blunt", "cut", "pierce", "bite", "claw", "sting"};
const char* const kStyles[] = {"bite", "swipe", "kick", "gore", "sting", "peck", "buffet"};
const char* const kTraits[] = {"herd",  "pack",  "sentinel", "freeze", "zigzag", "pounce", "charge",
                               "rear",  "trumpet", "stalk",  "burrow", "ambush", "venom",  "browse_tall",
                               "kick",  "root",  "forage_bushes", "curious", "roar", "guard_young", "hibernate",
                               "swim",  "perch", "steal", "hiss", "crow", "fan", "migrate", "honk", "dabble", "guard_nest",
                               "matriarch"};

void rgb(const json::Value& v, std::uint8_t out[3]) {
  if (!v.isArray() || v.size() != 3) return;
  for (int i = 0; i < 3; ++i) out[i] = std::uint8_t(std::clamp<std::int64_t>(v.at(std::size_t(i)).asInt(out[i]), 0, 255));
}

std::vector<std::string> strings(const json::Value& v) {
  std::vector<std::string> out;
  for (json::Value s : v.items()) out.emplace_back(s.asString());
  return out;
}

}  // namespace

const char* temperamentId(Temperament t) { return kTemperaments[int(t)]; }
bool temperamentFromId(const std::string& id, Temperament& out) { return fromId(kTemperaments, id, out); }
const char* kindId(Kind k) { return kKinds[int(k)]; }
const char* kindName(Kind k) { return kKindNames[int(k)]; }
bool kindFromId(const std::string& id, Kind& out) { return fromId(kKinds, id, out); }
Kind defaultKind(Temperament t) {
  return t == Temperament::Predator || t == Temperament::Hostile || t == Temperament::Territorial ? Kind::Enemy
                                                                                                   : Kind::Neutral;
}

bool SpeciesDef::eats(const std::string& item) const {
  return std::find(tameFoods.begin(), tameFoods.end(), item) != tameFoods.end();
}

const char* scheduleId(Schedule s) { return kSchedules[int(s)]; }
bool scheduleFromId(const std::string& id, Schedule& out) { return fromId(kSchedules, id, out); }
const char* dietId(Diet d) { return kDiets[int(d)]; }
bool dietFromId(const std::string& id, Diet& out) { return fromId(kDiets, id, out); }
const char* damageTypeId(DamageType t) { return kDamage[int(t)]; }
bool damageTypeFromId(const std::string& id, DamageType& out) { return fromId(kDamage, id, out); }
const char* attackStyleId(AttackStyle s) { return kStyles[int(s)]; }
bool attackStyleFromId(const std::string& id, AttackStyle& out) { return fromId(kStyles, id, out); }

bool traitFromId(const std::string& id, Trait& out) {
  for (std::size_t i = 0; i < std::size(kTraits); ++i)
    if (id == kTraits[i]) {
      out = Trait(1u << i);
      return true;
    }
  return false;
}

const char* traitId(Trait t) {
  for (std::size_t i = 0; i < std::size(kTraits); ++i)
    if (t == Trait(1u << i)) return kTraits[i];
  return "";
}

SpeciesIndex SpeciesLibrary::add(SpeciesDef d) {
  const SpeciesIndex i = SpeciesIndex(defs_.size());
  ids_[d.id] = i;
  defs_.push_back(std::move(d));
  return i;
}

SpeciesIndex SpeciesLibrary::find(const std::string& id) const {
  auto it = ids_.find(id);
  return it == ids_.end() ? kNoSpecies : it->second;
}

bool SpeciesLibrary::link(std::string& errors) {
  bool ok = true;
  for (SpeciesDef& d : defs_) {
    d.prey.clear();
    d.fears.clear();
    for (const std::string& id : d.preyIds) {
      const SpeciesIndex s = find(id);
      if (s == kNoSpecies) {
        errors += "species " + d.id + ": unknown prey " + id + "\n";
        ok = false;
      } else {
        d.prey.push_back(s);
      }
    }
    for (const std::string& id : d.fearsIds) {
      const SpeciesIndex s = find(id);
      if (s == kNoSpecies) {
        errors += "species " + d.id + ": unknown predator " + id + "\n";
        ok = false;
      } else {
        d.fears.push_back(s);
      }
    }
  }
  return ok;
}

bool SpeciesLibrary::load(const std::string& path, std::string& errors) {
  json::Document doc;
  if (!doc.loadFile(path, errors)) return false;
  const json::Value root = doc.root();
  if (root.str("format") != "polybrick.species") {
    errors += path + ": not a species file\n";
    return false;
  }
  defs_.clear();
  ids_.clear();
  bool ok = true;
  auto bad = [&](const SpeciesDef& d, const std::string& what) {
    errors += path + ": species " + d.id + ": " + what + "\n";
    ok = false;
  };
  for (json::Value v : root.get("species").items()) {
    SpeciesDef d;
    d.id = v.str("id");
    d.name = v.str("name", d.id);
    d.model = v.str("model");
    if (d.id.empty()) {
      errors += path + ": a species has no id\n";
      ok = false;
      continue;
    }
    if (find(d.id) != kNoSpecies) bad(d, "listed twice");
    const json::Value dens = v.get("density");
    for (const std::string& key : dens.keys()) {
      world::Biome b;
      if (!world::biomeFromId(key, b)) bad(d, "unknown biome '" + key + "'");
      else d.density[int(b)] = float(dens.number(key.c_str(), 0));
    }
    if (const json::Value g = v.get("group"); g.isArray() && g.size() == 2) {
      d.groupMin = int(std::max<std::int64_t>(1, g.at(0).asInt(1)));
      d.groupMax = int(std::max<std::int64_t>(d.groupMin, g.at(1).asInt(1)));
    }
    if (const json::Value s = v.get("size"); s.isArray() && s.size() == 3) {
      d.width = float(s.at(0).asNumber(d.width));
      d.height = float(s.at(1).asNumber(d.height));
      d.length = float(s.at(2).asNumber(d.length));
    }
    if (const json::Value s = v.get("scale"); s.isArray() && s.size() == 2) {
      d.scaleMin = float(s.at(0).asNumber(1));
      d.scaleMax = float(s.at(1).asNumber(1));
    }
    d.youngChance = float(v.number("young", 0));
    d.health = float(v.number("health", 20));
    const json::Value sp = v.get("speed");
    d.walk = float(sp.number("walk", d.walk));
    d.run = float(sp.number("run", d.run));
    d.turn = float(sp.number("turn", d.turn));
    d.fly = float(sp.number("fly", 0));
    d.cruise = float(v.number("cruise", d.cruise));
    d.stepHeight = float(v.number("step", d.stepHeight));
    const json::Value se = v.get("senses");
    d.sight = float(se.number("sight", d.sight));
    d.hearing = float(se.number("hearing", d.hearing));
    d.personalSpace = float(v.number("personalSpace", 0));
    if (!temperamentFromId(v.str("temperament", "skittish"), d.temperament)) bad(d, "unknown temperament");
    if (!scheduleFromId(v.str("schedule", "day"), d.schedule)) bad(d, "unknown schedule");
    if (!dietFromId(v.str("diet", "grazer"), d.diet)) bad(d, "unknown diet");
    for (const std::string& t : strings(v.get("traits"))) {
      Trait tr;
      if (!traitFromId(t, tr)) bad(d, "unknown trait '" + t + "'");
      else d.traits |= tr;
    }
    if (const json::Value a = v.get("attack"); a.isObject()) {
      d.attack.damage = float(a.number("damage", 0));
      d.attack.reach = float(a.number("reach", 1));
      d.attack.cooldown = float(a.number("cooldown", 1.5));
      d.attack.windup = float(a.number("windup", 0.35));
      d.attack.venom = float(a.number("venom", 0));
      if (!damageTypeFromId(a.str("type", "bite"), d.attack.type)) bad(d, "unknown attack type");
      // The style, when the file doesn't say: from the damage type and traits.
      const DamageType t = d.attack.type;
      d.attack.style = t == DamageType::Claw ? AttackStyle::Swipe
                       : t == DamageType::Sting ? AttackStyle::Sting
                       : t == DamageType::Pierce ? AttackStyle::Gore
                       : t == DamageType::Blunt && d.has(kKick) ? AttackStyle::Kick
                       : t == DamageType::Blunt && d.has(kHiss) ? AttackStyle::Buffet
                       : d.flies()                              ? AttackStyle::Peck
                                                                 : AttackStyle::Bite;
      if (a.get("style").isString() && !attackStyleFromId(a.str("style"), d.attack.style)) bad(d, "unknown attack style");
      d.attack.knock = float(a.number("knock", 0));
      d.attack.toss = float(a.number("toss", 0));
    }
    d.preyIds = strings(v.get("prey"));
    d.fearsIds = strings(v.get("fears"));
    d.hungerHours = float(v.number("hungerHours", 0));
    for (json::Value dr : v.get("drops").items()) {
      SpeciesDrop x;
      x.item = dr.str("item");
      x.min = int(dr.integer("min", 1));
      x.max = int(std::max<std::int64_t>(x.min, dr.integer("max", x.min)));
      d.drops.push_back(x);
    }
    d.butcherSeconds = float(v.number("butcherSeconds", 3));
    d.regrowDays = float(v.number("regrowDays", 2));
    d.bleeds = v.get("bleeds").asBool(true);
    rgb(v.get("blood"), d.blood);
    rgb(v.get("color"), d.color);
    d.warning = v.str("warning");
    d.kind = defaultKind(d.temperament);
    if (const std::string k = v.str("kind"); !k.empty() && !kindFromId(k, d.kind)) bad(d, "unknown kind '" + k + "' (enemy or neutral)");
    if (const json::Value t = v.get("tame"); t.isObject()) {
      d.tameFoods = strings(t.get("foods"));
      if (const json::Value f = t.get("feeds"); f.isArray() && f.size() == 2) {
        d.tameMin = int(std::max<std::int64_t>(1, f.at(0).asInt(1)));
        d.tameMax = int(std::max<std::int64_t>(d.tameMin, f.at(1).asInt(1)));
      } else {
        d.tameMin = d.tameMax = 3;
      }
      if (d.tameFoods.empty()) bad(d, "tame needs at least one food");
    }
    d.lays = v.str("lays");
    if (!d.lays.empty() && !d.tameable()) bad(d, "lays an egg but can't be tamed");
    d.growDays = float(v.number("growDays", 6));
    auto yield = [&](const char* key, SpeciesDef::Yield& y) {
      const json::Value j = v.get(key);
      if (!j.isObject()) return;
      y.item = j.str("item");
      y.count = int(std::max<std::int64_t>(1, j.integer("count", 1)));
      y.days = float(j.number("days", 1));
      if (y.item.empty()) bad(d, std::string(key) + " needs an item");
      if (y.days <= 0) bad(d, std::string(key) + " needs days above 0");
      if (!d.tameable()) bad(d, std::string("gives ") + key + " but can't be tamed");
    };
    yield("milk", d.milk);
    yield("wool", d.wool);
    if (d.growDays <= 0) bad(d, "growDays must be above 0");
    if (d.fly < 0 || d.cruise <= 0) bad(d, "bad flying speed or height");
    if (d.health <= 0) bad(d, "health must be above 0");
    if (d.run < d.walk) bad(d, "runs slower than it walks");
    add(std::move(d));
  }
  return link(errors) && ok;
}

}  // namespace pb::life
