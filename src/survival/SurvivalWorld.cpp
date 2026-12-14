#include "survival/SurvivalWorld.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "core/blueprint/Blueprint.hpp"
#include "core/util/Json.hpp"
#include "core/util/Utf8Path.hpp"
#include "world/Noise.hpp"

namespace pb::survival {

using world::CellPos;
using world::Feature;
using world::FeatureDef;
using world::Mat;

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr float kStartTimeOfDay = 0.30f;  // a new world starts at 7 in the morning
constexpr double kCellM = world::kCellM;

CellPos cellAt(DVec3 m) {
  return {std::int64_t(std::floor(m.x / kCellM)), std::int64_t(std::floor(m.y / kPlateM)),
          std::int64_t(std::floor(m.z / kCellM))};
}

DVec3 cellCenterM(CellPos c) { return {(c.x + 0.5) * kCellM, (c.y + 0.5) * kPlateM, (c.z + 0.5) * kCellM}; }

double dist(DVec3 a, DVec3 b) {
  const double dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
  return std::sqrt(dx * dx + dy * dy + dz * dz);
}

bool overlaps(const TickBox& a, const TickBox& b) {
  return a.min.x < b.max.x && b.min.x < a.max.x && a.min.y < b.max.y && b.min.y < a.max.y && a.min.z < b.max.z &&
         b.min.z < a.max.z;
}

TickBox cellTicks(CellPos c) {
  return {{c.x * kTicksPerStud, c.y * kTicksPerPlate, c.z * kTicksPerStud},
          {(c.x + 1) * kTicksPerStud, (c.y + 1) * kTicksPerPlate, (c.z + 1) * kTicksPerStud}};
}

// Slab test of a ray against a box; t is in the ray's units.
bool rayBox(DVec3 o, DVec3 d, DVec3 lo, DVec3 hi, double& tHit, int* axis = nullptr) {
  double t0 = 0, t1 = 1e300;
  int ax = -1;
  const double O[3] = {o.x, o.y, o.z}, D[3] = {d.x, d.y, d.z}, L[3] = {lo.x, lo.y, lo.z}, H[3] = {hi.x, hi.y, hi.z};
  for (int k = 0; k < 3; ++k) {
    if (std::abs(D[k]) < 1e-12) {
      if (O[k] < L[k] || O[k] > H[k]) return false;
      continue;
    }
    double a = (L[k] - O[k]) / D[k], b = (H[k] - O[k]) / D[k];
    if (a > b) std::swap(a, b);
    if (a > t0) {
      t0 = a;
      ax = k;
    }
    t1 = std::min(t1, b);
    if (t0 > t1) return false;
  }
  tHit = t0;
  if (axis) *axis = ax;
  return true;
}

std::string fmtSeconds(float s) {
  char buf[32];
  std::snprintf(buf, sizeof buf, "%.1f s", s);
  return buf;
}

std::string lowerName(std::string s) {
  for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

}  // namespace

// ---- Ground: terrain plus stations ------------------------------------------------------------------------------------

bool SurvivalWorld::WorldGround::intersects(const TickBox& box) const {
  return w_.terrain_.intersects(box) || w_.boxHitsStation(box);
}

bool SurvivalWorld::WorldGround::raycast(DVec3 o, DVec3 d, double maxT, double& t, Dir& face) const {
  bool hit = w_.terrain_.raycast(o, d, maxT, t, face);
  for (const Station& s : w_.stations_) {
    const TickBox b = w_.stationTicks(s);
    double ts;
    int ax;
    if (rayBox(o, d, {double(b.min.x), double(b.min.y), double(b.min.z)}, {double(b.max.x), double(b.max.y), double(b.max.z)},
               ts, &ax) &&
        ts <= maxT && (!hit || ts < t)) {
      hit = true;
      t = ts;
      const double D[3] = {d.x, d.y, d.z};
      face = ax == 0 ? (D[0] > 0 ? Dir::NegX : Dir::PosX)
                     : ax == 1 ? (D[1] > 0 ? Dir::NegY : Dir::PosY) : (D[2] > 0 ? Dir::NegZ : Dir::PosZ);
    }
  }
  return hit;
}

// ---- Setup ------------------------------------------------------------------------------------------------------------

SurvivalWorld::SurvivalWorld(const Rules& rules, const world::FeatureLibrary& features, WorldInfo info,
                             const life::SpeciesLibrary* species)
    : rules_(rules),
      features_(features),
      info_(std::move(info)),
      gen_(info_.gen, &features_),
      terrain_(gen_),
      ground_(*this),
      scene_(rules.parts()),
      habitat_(*this) {
  info_.dayMinutes = std::clamp(info_.dayMinutes, 4.0f, 240.0f);
  scene_.setGround(&ground_);
  player_.inv.setRules(&rules_);
  if (species && species->size() > 0) {
    life_ = std::make_unique<life::Ecosystem>(*species);
    life_->setSeed(info_.gen.seed);
  }
}

SurvivalWorld::~SurvivalWorld() = default;

void SurvivalWorld::startNew() {
  std::int64_t x, z;
  gen_.findSpawn(x, z);
  const std::int64_t y = terrain_.surfaceY(x, z);
  player_ = Player();
  player_.inv.setRules(&rules_);
  player_.pos = {(x + 0.5) * kCellM, y * kPlateM, (z + 0.5) * kCellM};
  player_.spawn = player_.pos;
  time_ = kStartTimeOfDay * daySeconds();
  if (life_) life_->clear();
}

const Station* SurvivalWorld::station(std::uint32_t id) const {
  for (const Station& s : stations_)
    if (s.id == id) return &s;
  return nullptr;
}

Station* SurvivalWorld::stationMut(std::uint32_t id) {
  for (Station& s : stations_)
    if (s.id == id) return &s;
  return nullptr;
}

bool SurvivalWorld::inReach(DVec3 posM) const {
  const DVec3 eye{player_.pos.x, player_.pos.y + 1.6, player_.pos.z};
  return dist(eye, posM) <= kReach + 1.0;
}

std::uint64_t SurvivalWorld::rollSeed(std::uint64_t a, std::uint64_t b) const {
  return pb::noise::mix64(info_.gen.seed ^ pb::noise::mix64(a ^ pb::noise::mix64(b)));
}

// ---- Time and climate -------------------------------------------------------------------------------------------------

float SurvivalWorld::timeOfDay() const {
  const double d = time_ / daySeconds();
  return float(d - std::floor(d));
}

int SurvivalWorld::day() const { return int(std::floor(time_ / daySeconds())) + 1; }

float SurvivalWorld::sunHeight() const { return float(std::sin(2 * kPi * (timeOfDay() - 0.25))); }

float SurvivalWorld::airTemperature(DVec3 p) const {
  const world::Column c = terrain_.column(std::int64_t(std::floor(p.x / kCellM)), std::int64_t(std::floor(p.z / kCellM)));
  // Yearly average at the surface, a day-night swing, and a little cooler higher up (6.5 C per km).
  const double above = std::max(0.0, p.y - std::max(0, c.height) * kPlateM);
  return c.temperature + 6.0f * sunHeight() - 1.0f - float(above * 0.0065);
}

float SurvivalWorld::fireWarmth(DVec3 p) const {
  float w = 0;
  for (const Station& s : stations_) {
    const StationDef& d = rules_.station(s.def);
    if (!s.lit || d.warmth <= 0) continue;
    const double r = dist(stationCenter(s), p);
    if (r < d.radius) w = std::max(w, float(d.warmth * (1.0 - r / d.radius * 0.5)));
  }
  return w;
}

void SurvivalWorld::advance(std::deque<Job>& q, Tray& out, float dt, bool working, bool toPack) {
  if (!working) return;
  float left = dt;
  while (!q.empty() && left > 0) {
    Job& j = q.front();
    const ProcessDef& p = rules_.process(j.process);
    const float need = p.seconds - j.progress;
    if (left < need) {
      j.progress += left;
      return;
    }
    left -= need;
    for (const Output& o : p.outputs) {
      if (o.part != kNoPart) {
        if (toPack) player_.inv.addPart(o.part, o.material, o.count);
        else out.parts[{o.part, o.material}] += o.count;
      } else {
        int over = toPack ? player_.inv.add(o.item, o.count) : o.count;
        if (over > 0) out.items[o.item] += over;
      }
    }
    j.progress = 0;
    if (--j.batches <= 0) q.pop_front();
  }
}

bool SurvivalWorld::stationWorking(const Station& s, std::string* why) const {
  const StationDef& d = rules_.station(s.def);
  if (d.fuel && !s.lit) {
    if (why) *why = s.fuel > 0 ? "Not lit" : "Needs fuel";
    return false;
  }
  if (d.needsNearby != kHand && !litNearby(d.needsNearby, stationCenter(s), d.radius)) {
    if (why) *why = "Needs a lit " + rules_.station(d.needsNearby).name + " within " + std::to_string(int(d.radius)) + " m";
    return false;
  }
  return true;
}

void SurvivalWorld::tick(float dt, const Activity& act) {
  if (dt <= 0) return;
  dt = std::min(dt, 1.0f);
  time_ += dt;

  for (Station& s : stations_) {
    const StationDef& d = rules_.station(s.def);
    if (d.fuel && s.lit) {
      s.fuel -= dt;
      if (s.fuel <= 0) {
        s.fuel = 0;
        s.lit = false;
      }
    }
  }
  for (Station& s : stations_) advance(s.queue, s.output, dt, stationWorking(s), false);
  if (!player_.dead) advance(player_.handQueue, player_.handOutput, dt, true, true);

  if (!player_.dead) {
    Exposure e;
    e.airC = airTemperature(player_.pos);
    e.fireC = fireWarmth(player_.pos);
    e.sprinting = act.sprinting;
    e.working = act.working || !player_.handQueue.empty();
    e.swimming = act.swimming;
    updateNeeds(player_.needs, info_.difficulty, e, dt);
    fadeFatigue(player_.fatigue, info_.difficulty, dt);
    if (!player_.needs.alive()) player_.dead = true;
  }

  // Wildlife.
  player_.swing = std::max(0.0f, player_.swing - dt);
  habitatRefresh_ += dt;
  if (habitatRefresh_ > 20) {  // harvested things grow back
    habitatRefresh_ = 0;
    habitat_.forget();
  }
  auto hurt = [&](float amount, const std::string& by) {
    if (player_.dead) return;
    player_.needs.health -= amount;
    if (player_.needs.health <= 0) {
      player_.needs.health = 0;
      player_.dead = true;
      player_.killedBy = by;
    }
  };
  if (life_) {
    life::Observer o;
    o.pos = player_.pos;
    o.present = !player_.dead;
    o.sprinting = act.sprinting;
    o.sneaking = act.sneaking;
    if (const ItemStack& hand = player_.inv.slots[std::size_t(player_.hotbar)]; !hand.empty()) o.held = rules_.item(hand.item).id;
    const DifficultyRules& dr = difficultyRules(info_.difficulty);
    life_->healthScale = dr.creatureHealth;
    life_->enemySpawnScale = dr.enemySpawns;
    life_->update(dt, habitat_, o, {time_, daySeconds(), timeOfDay()});
    for (life::HitEvent& h : life_->takeHits()) {
      if (h.victim == life::kPlayer) {
        if (player_.dead) continue;
        const float mult = difficultyRules(info_.difficulty).creatureDamage;
        h.damage *= mult;
        h.venom *= mult;
        player_.poison += h.venom;
        std::string by = "an animal";
        if (const life::Creature* c = life_->find(h.attacker)) by = life_->species().def(c->species).name;
        hurt(h.damage, by);
      }
      hits_.push_back(h);
    }
    for (life::Notice& n : life_->takeNotices()) notices_.push_back(std::move(n));
    // Nobody is collecting them (a test, or a server with no one watching): keep the newest.
    if (hits_.size() > 256) hits_.erase(hits_.begin(), hits_.end() - 128);
    if (notices_.size() > 32) notices_.erase(notices_.begin(), notices_.end() - 16);
  }
  if (player_.poison > 0 && !player_.dead) {
    const float p = std::min(player_.poison, 3.0f * dt);
    player_.poison -= p;
    hurt(p, "venom");
  }

  // Forget harvests that have grown back, now and then.
  if (std::fmod(time_, 30.0) < dt) {
    for (auto it = harvested_.begin(); it != harvested_.end();) {
      Feature f;
      if (findFeature(it->first, f) && featureAvailable(f)) it = harvested_.erase(it);
      else ++it;
    }
  }
}

void SurvivalWorld::respawn() {
  if (!difficultyRules(info_.difficulty).keepInventory) {
    player_.inv.clear();
    player_.handQueue.clear();
    player_.handOutput = {};
  }
  player_.needs = Needs{};
  player_.needs.hunger = 70;
  player_.needs.thirst = 70;
  player_.pos = player_.spawn;
  // The spawn point may have been dug out or built over: stand on whatever is there now.
  const std::int64_t x = std::int64_t(std::floor(player_.pos.x / kCellM)), z = std::int64_t(std::floor(player_.pos.z / kCellM));
  player_.pos.y = std::max(player_.pos.y, terrain_.surfaceY(x, z) * kPlateM);
  player_.dead = false;
  player_.poison = 0;
  player_.swing = 0;
  player_.killedBy.clear();
}

// ---- Features ---------------------------------------------------------------------------------------------------------

bool SurvivalWorld::featureAvailable(const Feature& f) const {
  auto it = harvested_.find(f.id);
  if (it == harvested_.end()) return true;
  const FeatureDef& d = features_.def(f.def);
  if (d.regrowDays <= 0) return false;
  return time_ >= it->second + d.regrowDays * daySeconds();
}

void SurvivalWorld::standingFeatures(std::int64_t cx, std::int64_t cz, std::vector<Feature>& out) const {
  const std::size_t start = out.size();
  gen_.features(cx, cz, out);
  // Drop harvested ones, and ones whose ground has been dug away.
  std::size_t w = start;
  for (std::size_t i = start; i < out.size(); ++i) {
    const Feature& f = out[i];
    if (!featureAvailable(f)) continue;
    const CellPos c = cellAt({f.x, f.y - 0.01, f.z});
    const world::Column col = terrain_.column(c.x, c.z);
    if (col.height > 0 && !terrain_.solid(c.x, c.y, c.z)) continue;
    out[w++] = f;
  }
  out.resize(w);
}

bool SurvivalWorld::findFeature(std::uint64_t id, Feature& out) const {
  const std::int64_t gx = std::int32_t(std::uint32_t(id >> 32)), gz = std::int32_t(std::uint32_t(id));
  constexpr std::int64_t G = 6;
  std::vector<Feature> fs;
  for (std::int64_t cx = floorDiv(gx * G, world::kChunkCells); cx <= floorDiv(gx * G + G - 1, world::kChunkCells); ++cx)
    for (std::int64_t cz = floorDiv(gz * G, world::kChunkCells); cz <= floorDiv(gz * G + G - 1, world::kChunkCells); ++cz) {
      fs.clear();
      gen_.features(cx, cz, fs);
      for (const Feature& f : fs)
        if (f.id == id) {
          out = f;
          return true;
        }
    }
  return false;
}

Result SurvivalWorld::canHarvest(std::uint64_t id, float* seconds) const {
  if (player_.dead) return Result::no("");
  Feature f;
  if (!findFeature(id, f) || !featureAvailable(f)) return Result::no("Nothing there");
  const FeatureDef& d = features_.def(f.def);
  if (!inReach({f.x, f.y + std::min(1.0, double(d.height) * 0.5), f.z})) return Result::no("Too far away");
  float s = d.seconds;
  if (d.tool != "hand") {
    const int slot = player_.inv.bestTool(d.tool);
    if (slot < 0) return Result::no("Needs " + std::string(d.tool == "axe" ? "an " : "a ") + d.tool);
    const ToolInfo& t = rules_.item(player_.inv.slots[std::size_t(slot)].item).tool;
    if (t.tier < d.tier) return Result::no("Needs a better " + d.tool);
    s /= t.speed;
  } else if (const int knife = player_.inv.bestTool("knife"); knife >= 0) {
    s /= rules_.item(player_.inv.slots[std::size_t(knife)].item).tool.speed * 1.25f;  // a blade helps cut plants
  }
  if (player_.needs.stamina < 5) s *= 1.5f;  // tired
  s /= dietState(player_.needs).work;        // short of protein
  if (seconds) *seconds = s;
  return Result::yes(d.name + " (" + fmtSeconds(s) + ")");
}

Result SurvivalWorld::harvest(std::uint64_t id) {
  Result r = canHarvest(id);
  if (!r.ok) return r;
  Feature f;
  findFeature(id, f);
  const FeatureDef& d = features_.def(f.def);
  if (d.tool != "hand") {
    const int slot = player_.inv.bestTool(d.tool);
    if (player_.inv.wear(slot, wearAmount())) r.message = "Your " + d.tool + " broke! ";
    else r.message.clear();
  } else {
    r.message.clear();
  }
  player_.needs.stamina = std::max(0.0f, player_.needs.stamina - 4.0f);
  // Drops: each between min and max, rolled from the world seed, the feature and how many harvests came before.
  std::string got;
  for (std::size_t i = 0; i < d.drops.size(); ++i) {
    const world::FeatureDrop& dr = d.drops[i];
    const ItemIndex item = rules_.findItem(dr.item);
    if (item == kNoItem) continue;
    const std::uint64_t h = rollSeed(id ^ (std::uint64_t(i) << 56), rolls_);
    int n = dr.min + int(pb::noise::unit(h) * double(dr.max - dr.min + 1));
    n = std::clamp(n, dr.min, dr.max);
    if (n <= 0) continue;
    const int over = player_.inv.add(item, n);
    if (over > 0) player_.handOutput.items[item] += over;
    if (!got.empty()) got += ", ";
    got += std::to_string(n) + " " + rules_.item(item).name;
  }
  ++rolls_;
  harvested_[id] = time_;
  habitat_.forgetChunk(world::chunkKey(floorDiv(std::int64_t(std::floor(f.x / kCellM)), world::kChunkCells),
                                       floorDiv(std::int64_t(std::floor(f.z / kCellM)), world::kChunkCells)));
  r.message += got.empty() ? "Nothing useful" : "+ " + got;
  return r;
}

// ---- Terrain ----------------------------------------------------------------------------------------------------------

bool SurvivalWorld::waterAt(DVec3 p) const {
  const CellPos c = cellAt(p);
  return terrain_.water(c.x, c.y, c.z);
}

bool SurvivalWorld::cellBlocked(CellPos c, bool checkPlayer, std::string* why) const {
  const TickBox box = cellTicks(c);
  // Something resting on top counts too: a part on its studs, or a station on it.
  const TickBox above{{box.min.x, box.max.y, box.min.z}, {box.max.x, box.max.y + 1, box.max.z}};
  for (const PartInstance& p : scene_.parts()) {
    const TickBox b = scene_.worldBounds(p);
    if (overlaps(b, box) || overlaps(b, above)) {
      if (why) *why = "A part is built there";
      return true;
    }
  }
  if (boxHitsStation(box) || boxHitsStation(above)) {
    if (why) *why = "A workstation stands there";
    return true;
  }
  // Standing features on this cell (or rooted on it).
  std::vector<Feature> fs;
  standingFeatures(floorDiv(c.x, world::kChunkCells), floorDiv(c.z, world::kChunkCells), fs);
  for (const Feature& f : fs) {
    const CellPos fc = cellAt({f.x, f.y - 0.01, f.z});
    if (fc.x == c.x && fc.z == c.z && (fc.y == c.y || (fc.y + 1 == c.y && features_.def(f.def).radius > 0))) {
      if (why) *why = features_.def(f.def).name + " is in the way";
      return true;
    }
  }
  if (checkPlayer) {
    const DVec3 lo{player_.pos.x - kPlayerWidth / 2, player_.pos.y, player_.pos.z - kPlayerWidth / 2};
    const DVec3 hi{player_.pos.x + kPlayerWidth / 2, player_.pos.y + kPlayerHeight, player_.pos.z + kPlayerWidth / 2};
    const DVec3 clo{c.x * kCellM, c.y * kPlateM, c.z * kCellM}, chi{(c.x + 1) * kCellM, (c.y + 1) * kPlateM, (c.z + 1) * kCellM};
    if (lo.x < chi.x && clo.x < hi.x && lo.y < chi.y && clo.y < hi.y && lo.z < chi.z && clo.z < hi.z) {
      if (why) *why = "You're standing there";
      return true;
    }
  }
  return false;
}

Result SurvivalWorld::canDig(CellPos c, float* seconds) const {
  if (player_.dead) return Result::no("");
  const Mat m = terrain_.cell(c.x, c.y, c.z);
  if (m == Mat::Air) return Result::no("Nothing to dig");
  if (!inReach(cellCenterM(c))) return Result::no("Too far away");
  if (c.y < -2000) return Result::no("Too deep");
  std::string why;
  // Only what's on top blocks digging; the player standing on it is fine.
  if (cellBlocked(c, false, &why) && why != "You're standing there") return Result::no(why);
  const world::MatInfo& mi = world::matInfo(m);
  float s = mi.hardness;
  if (std::string(mi.tool) == "pick") {
    const int slot = player_.inv.bestTool("pick");
    if (slot < 0) return Result::no(std::string(mi.name) + " needs a pick");
    const ToolInfo& t = rules_.item(player_.inv.slots[std::size_t(slot)].item).tool;
    const int tier = mi.hardness > 3.2f ? 1 : 0;
    if (t.tier < tier) return Result::no(std::string(mi.name) + " needs a copper pick or better");
    s = mi.hardness * 0.8f / t.speed;
  } else if (const int slot = player_.inv.bestTool("shovel"); slot >= 0) {
    s = mi.hardness * 0.4f / rules_.item(player_.inv.slots[std::size_t(slot)].item).tool.speed;
  }
  if (player_.needs.stamina < 5) s *= 1.5f;
  s /= dietState(player_.needs).work;
  if (seconds) *seconds = s;
  return Result::yes(std::string(mi.name) + " (" + fmtSeconds(s) + ")");
}

Result SurvivalWorld::dig(CellPos c) {
  Result r = canDig(c);
  if (!r.ok) return r;
  const Mat m = terrain_.cell(c.x, c.y, c.z);
  const world::MatInfo& mi = world::matInfo(m);
  r.message.clear();
  const char* toolKind = std::string(mi.tool) == "pick" ? "pick" : "shovel";
  if (const int slot = player_.inv.bestTool(toolKind); slot >= 0 && player_.inv.wear(slot, wearAmount()))
    r.message = std::string("Your ") + toolKind + " broke! ";
  terrain_.setCell(c.x, c.y, c.z, Mat::Air);
  habitat_.forgetChunk(world::chunkKey(floorDiv(c.x, world::kChunkCells), floorDiv(c.z, world::kChunkCells)));
  player_.needs.stamina = std::max(0.0f, player_.needs.stamina - 3.0f);
  if (const ItemIndex it = rules_.digItem(m); it != kNoItem) {
    if (player_.inv.add(it, 1) > 0) player_.handOutput.items[it] += 1;
    r.message += "+ 1 " + rules_.item(it).name;
  }
  return r;
}

Result SurvivalWorld::canPlaceTerrain(CellPos c, int slot) const {
  if (player_.dead) return Result::no("");
  if (slot < 0 || slot >= Inventory::kSlots) return Result::no("");
  const ItemStack& s = player_.inv.slots[std::size_t(slot)];
  if (s.empty() || !rules_.item(s.item).placesTerrain) return Result::no("That can't be placed as ground");
  if (terrain_.solid(c.x, c.y, c.z)) return Result::no("Something is already there");
  if (!inReach(cellCenterM(c))) return Result::no("Too far away");
  // It has to lean on something: ground on one of its six sides, or the sea floor below water.
  const bool supported = terrain_.solid(c.x - 1, c.y, c.z) || terrain_.solid(c.x + 1, c.y, c.z) ||
                         terrain_.solid(c.x, c.y - 1, c.z) || terrain_.solid(c.x, c.y + 1, c.z) ||
                         terrain_.solid(c.x, c.y, c.z - 1) || terrain_.solid(c.x, c.y, c.z + 1);
  if (!supported) return Result::no("It needs ground next to it");
  std::string why;
  if (cellBlocked(c, true, &why)) return Result::no(why);
  return Result::yes();
}

Result SurvivalWorld::placeTerrain(CellPos c, int slot) {
  Result r = canPlaceTerrain(c, slot);
  if (!r.ok) return r;
  ItemStack& s = player_.inv.slots[std::size_t(slot)];
  terrain_.setCell(c.x, c.y, c.z, rules_.item(s.item).terrain);
  if (--s.count <= 0) s = {};
  return r;
}

// ---- Stations ---------------------------------------------------------------------------------------------------------

void SurvivalWorld::stationBox(StationIndex def, CellPos cell, int rot, CellPos& lo, CellPos& hi) const {
  const StationDef& d = rules_.station(def);
  const bool turned = (rot & 1) != 0;
  const int fx = turned ? d.footprint[1] : d.footprint[0], fz = turned ? d.footprint[0] : d.footprint[1];
  lo = cell;
  hi = {cell.x + fx, cell.y + d.footprint[2], cell.z + fz};  // exclusive
}

TickBox SurvivalWorld::stationTicks(const Station& s) const {
  CellPos lo, hi;
  stationBox(s.def, s.cell, s.rot, lo, hi);
  return {{lo.x * kTicksPerStud, lo.y * kTicksPerPlate, lo.z * kTicksPerStud},
          {hi.x * kTicksPerStud, hi.y * kTicksPerPlate, hi.z * kTicksPerStud}};
}

DVec3 SurvivalWorld::stationCenter(const Station& s) const {
  const TickBox b = stationTicks(s);
  return {(b.min.x + b.max.x) * 0.5 * kTickM, (b.min.y + b.max.y) * 0.5 * kTickM, (b.min.z + b.max.z) * 0.5 * kTickM};
}

bool SurvivalWorld::boxHitsStation(const TickBox& t, std::uint32_t except) const {
  for (const Station& s : stations_)
    if (s.id != except && overlaps(stationTicks(s), t)) return true;
  return false;
}

bool SurvivalWorld::litNearby(StationIndex def, DVec3 p, float radius) const {
  for (const Station& s : stations_)
    if (s.def == def && s.lit && dist(stationCenter(s), p) <= radius) return true;
  return false;
}

Result SurvivalWorld::canPlaceStation(int slot, CellPos cell, int rot) const {
  if (player_.dead) return Result::no("");
  if (slot < 0 || slot >= Inventory::kSlots) return Result::no("");
  const ItemStack& s = player_.inv.slots[std::size_t(slot)];
  if (s.empty() || rules_.item(s.item).placesStation == kHand) return Result::no("That isn't a workstation");
  const StationIndex def = rules_.item(s.item).placesStation;
  CellPos lo, hi;
  stationBox(def, cell, rot, lo, hi);
  if (!inReach({(lo.x + hi.x) * 0.5 * kCellM, lo.y * kPlateM, (lo.z + hi.z) * 0.5 * kCellM})) return Result::no("Too far away");
  // The space must be clear; the ground under at least most of it must be solid.
  int under = 0, total = 0;
  for (std::int64_t x = lo.x; x < hi.x; ++x)
    for (std::int64_t z = lo.z; z < hi.z; ++z) {
      ++total;
      if (terrain_.solid(x, lo.y - 1, z)) ++under;
      for (std::int64_t y = lo.y; y < hi.y; ++y)
        if (terrain_.solid(x, y, z)) return Result::no("The ground is in the way");
      if (terrain_.water(x, lo.y, z)) return Result::no("Not in water");
    }
  if (under * 3 < total * 2) return Result::no("It needs flat ground under it");
  const TickBox t{{lo.x * kTicksPerStud, lo.y * kTicksPerPlate, lo.z * kTicksPerStud},
                  {hi.x * kTicksPerStud, hi.y * kTicksPerPlate, hi.z * kTicksPerStud}};
  if (boxHitsStation(t)) return Result::no("Another workstation is in the way");
  for (const PartInstance& p : scene_.parts())
    if (overlaps(scene_.worldBounds(p), t)) return Result::no("A part is in the way");
  // Trees and rocks in the footprint.
  std::vector<Feature> fs;
  for (std::int64_t cx = floorDiv(lo.x, world::kChunkCells); cx <= floorDiv(hi.x - 1, world::kChunkCells); ++cx)
    for (std::int64_t cz = floorDiv(lo.z, world::kChunkCells); cz <= floorDiv(hi.z - 1, world::kChunkCells); ++cz)
      standingFeatures(cx, cz, fs);
  for (const Feature& f : fs) {
    const FeatureDef& d = features_.def(f.def);
    const double r = d.radius * f.scale;
    if (f.x + r > lo.x * kCellM && f.x - r < hi.x * kCellM && f.z + r > lo.z * kCellM && f.z - r < hi.z * kCellM &&
        f.y < hi.y * kPlateM && f.y + d.height * f.scale > lo.y * kPlateM)
      return Result::no(d.name + " is in the way");
  }
  // Not inside the player.
  const DVec3 plo{player_.pos.x - kPlayerWidth / 2, player_.pos.y, player_.pos.z - kPlayerWidth / 2};
  const DVec3 phi{player_.pos.x + kPlayerWidth / 2, player_.pos.y + kPlayerHeight, player_.pos.z + kPlayerWidth / 2};
  if (plo.x < hi.x * kCellM && lo.x * kCellM < phi.x && plo.y < hi.y * kPlateM && lo.y * kPlateM < phi.y &&
      plo.z < hi.z * kCellM && lo.z * kCellM < phi.z)
    return Result::no("You're standing there");
  return Result::yes(rules_.station(def).name);
}

Result SurvivalWorld::placeStation(int slot, CellPos cell, int rot) {
  Result r = canPlaceStation(slot, cell, rot);
  if (!r.ok) return r;
  ItemStack& s = player_.inv.slots[std::size_t(slot)];
  Station st;
  st.id = nextStation_++;
  st.def = rules_.item(s.item).placesStation;
  st.cell = cell;
  st.rot = rot & 3;
  stations_.push_back(st);
  if (--s.count <= 0) s = {};
  return Result::yes("Placed " + rules_.station(st.def).name);
}

Result SurvivalWorld::pickUpStation(std::uint32_t id) {
  Station* s = stationMut(id);
  if (!s) return Result::no("Nothing there");
  if (!inReach(stationCenter(*s))) return Result::no("Too far away");
  if (!s->queue.empty()) return Result::no("It's still working; cancel its jobs first");
  if (!s->output.empty()) return Result::no("Take what it made first");
  // Parts resting on it would float.
  const TickBox t = stationTicks(*s);
  const TickBox above{{t.min.x, t.max.y, t.min.z}, {t.max.x, t.max.y + 1, t.max.z}};
  for (const PartInstance& p : scene_.parts())
    if (overlaps(scene_.worldBounds(p), above)) return Result::no("Something is built on it");
  const StationDef& d = rules_.station(s->def);
  if (player_.inv.room(d.item) < 1) return Result::no("Your pack is full");
  player_.inv.add(d.item, 1);
  // Unburnt fuel is lost: a fire can't be packed up.
  stations_.erase(stations_.begin() + (s - stations_.data()));
  return Result::yes("Picked up " + d.name);
}

Result SurvivalWorld::addFuel(std::uint32_t id, int slot, int count) {
  Station* s = stationMut(id);
  if (!s) return Result::no("Nothing there");
  if (!rules_.station(s->def).fuel) return Result::no("It doesn't burn fuel");
  if (slot < 0 || slot >= Inventory::kSlots) return Result::no("");
  ItemStack& st = player_.inv.slots[std::size_t(slot)];
  if (st.empty() || rules_.item(st.item).fuelSeconds <= 0) return Result::no("That doesn't burn");
  count = std::min(count, st.count);
  constexpr float kMaxFuel = 3600;
  const float each = rules_.item(st.item).fuelSeconds;
  count = std::min(count, int((kMaxFuel - s->fuel) / each));
  if (count <= 0) return Result::no("It's full of fuel");
  s->fuel += each * float(count);
  st.count -= count;
  if (st.count <= 0) st = {};
  return Result::yes("Added " + std::to_string(count) + " fuel");
}

Result SurvivalWorld::setLit(std::uint32_t id, bool lit) {
  Station* s = stationMut(id);
  if (!s) return Result::no("Nothing there");
  if (!rules_.station(s->def).fuel) return Result::no("It doesn't burn");
  if (lit && s->fuel <= 0) return Result::no("Add fuel first");
  if (lit && waterAt(stationCenter(*s))) return Result::no("It's under water");
  s->lit = lit;
  return Result::yes(lit ? "Lit" : "Put out");
}

Result SurvivalWorld::takeOutput(std::uint32_t id) {
  Tray* t = nullptr;
  if (id == 0) t = &player_.handOutput;
  else if (Station* s = stationMut(id)) t = &s->output;
  if (!t) return Result::no("Nothing there");
  if (t->empty()) return Result::no("Nothing to take");
  bool left = false;
  for (auto it = t->items.begin(); it != t->items.end();) {
    const int over = player_.inv.add(it->first, it->second);
    if (over > 0) {
      it->second = over;
      left = true;
      ++it;
    } else {
      it = t->items.erase(it);
    }
  }
  for (auto& [k, n] : t->parts) player_.inv.addPart(k.first, k.second, n);
  t->parts.clear();
  return left ? Result::yes("Your pack is full; some is left") : Result::yes("Taken");
}

bool SurvivalWorld::raycastStation(DVec3 o, DVec3 d, double maxM, std::uint32_t& id, double& t) const {
  bool hit = false;
  for (const Station& s : stations_) {
    const TickBox b = stationTicks(s);
    double ts;
    if (rayBox(o, d, {b.min.x * kTickM, b.min.y * kTickM, b.min.z * kTickM}, {b.max.x * kTickM, b.max.y * kTickM, b.max.z * kTickM}, ts) &&
        ts <= maxM && (!hit || ts < t)) {
      hit = true;
      t = ts;
      id = s.id;
    }
  }
  return hit;
}

// ---- Crafting ---------------------------------------------------------------------------------------------------------

const std::deque<Job>* SurvivalWorld::jobs(std::uint32_t owner) const {
  if (owner == 0) return &player_.handQueue;
  const Station* s = station(owner);
  return s ? &s->queue : nullptr;
}

Result SurvivalWorld::canQueue(std::uint32_t owner, ProcessIndex pi, int batches, int* maxBatches) const {
  if (maxBatches) *maxBatches = 0;
  if (player_.dead) return Result::no("");
  if (pi >= rules_.processes().size()) return Result::no("Unknown process");
  const ProcessDef& p = rules_.process(pi);
  if (owner == 0) {
    if (p.station != kHand) return Result::no("Needs a " + rules_.station(p.station).name);
  } else {
    const Station* s = station(owner);
    if (!s) return Result::no("Nothing there");
    if (s->def != p.station) return Result::no("Not made here");
    if (!inReach(stationCenter(*s))) return Result::no("Too far away");
  }
  const std::deque<Job>* q = jobs(owner);
  if (q && int(q->size()) >= kMaxQueue) return Result::no("The queue is full");
  // Tools: carried, and enough uses left for every batch.
  for (const std::string& kind : p.tools)
    if (player_.inv.bestTool(kind) < 0) return Result::no("Needs " + std::string(kind == "axe" ? "an " : "a ") + kind);
  int afford = 999;
  for (const Amount& a : p.inputs) afford = std::min(afford, player_.inv.count(a.item) / std::max(1, a.count));
  if (maxBatches) *maxBatches = afford;
  if (afford < batches || afford == 0) {
    for (const Amount& a : p.inputs)
      if (player_.inv.count(a.item) < a.count * std::max(1, batches))
        return Result::no("Needs " + std::to_string(a.count * std::max(1, batches)) + " " + rules_.item(a.item).name);
  }
  if (batches < 1) return Result::no("");
  return Result::yes();
}

Result SurvivalWorld::queue(std::uint32_t owner, ProcessIndex pi, int batches) {
  Result r = canQueue(owner, pi, batches);
  if (!r.ok) return r;
  const ProcessDef& p = rules_.process(pi);
  for (const Amount& a : p.inputs) player_.inv.remove(a.item, a.count * batches);
  std::string broke;
  for (const std::string& kind : p.tools) {
    const int slot = player_.inv.bestTool(kind);
    if (slot >= 0 && player_.inv.wear(slot, wearAmount() * float(batches))) broke = "Your " + kind + " broke! ";
  }
  Job j;
  j.process = pi;
  j.batches = batches;
  if (owner == 0) player_.handQueue.push_back(j);
  else stationMut(owner)->queue.push_back(j);
  return Result::yes(broke + "Queued " + p.name + (batches > 1 ? " x" + std::to_string(batches) : ""));
}

Result SurvivalWorld::cancel(std::uint32_t owner, std::size_t index) {
  std::deque<Job>* q = nullptr;
  if (owner == 0) q = &player_.handQueue;
  else if (Station* s = stationMut(owner)) q = &s->queue;
  if (!q || index >= q->size()) return Result::no("No such job");
  const Job j = (*q)[index];
  q->erase(q->begin() + std::ptrdiff_t(index));
  // Materials of the unfinished batches come back (tool wear doesn't).
  const ProcessDef& p = rules_.process(j.process);
  for (const Amount& a : p.inputs) {
    const int over = player_.inv.add(a.item, a.count * j.batches);
    if (over > 0) player_.handOutput.items[a.item] += over;
  }
  return Result::yes("Cancelled");
}

// ---- Eating and drinking ----------------------------------------------------------------------------------------------

float SurvivalWorld::variety(ItemIndex item) const {
  if (item == kNoItem) return 1;
  const auto it = player_.fatigue.find(rules_.item(item).id);
  return varietyFactor(it == player_.fatigue.end() ? 0.0f : it->second, info_.difficulty);
}

Result SurvivalWorld::consume(int slot) {
  if (player_.dead || slot < 0 || slot >= Inventory::kSlots) return Result::no("");
  ItemStack& s = player_.inv.slots[std::size_t(slot)];
  if (s.empty() || !rules_.item(s.item).isFood) return Result::no("You can't eat that");
  const ItemDef& d = rules_.item(s.item);
  Needs& n = player_.needs;
  // Full: only if it would add nothing you're short of.
  bool wanted = d.food.thirst > 0 && n.thirst < 99.5f;
  for (int i = 0; i < kNutrients; ++i) wanted |= d.food.nutrients[std::size_t(i)] > 0 && n.diet[std::size_t(i)] < 95;
  if (n.hunger >= 99.5f && d.food.hunger > 0 && !wanted) return Result::no("You're full");
  // The same food again and again fills you less: water still quenches, and bad food is still bad.
  const float v = d.food.nourishes() || d.food.hunger > 0 ? variety(s.item) : 1.0f;
  const DietState before = dietState(n);
  n.hunger = std::min(100.0f, n.hunger + d.food.hunger * v);
  n.thirst = std::min(100.0f, n.thirst + d.food.thirst);
  for (int i = 0; i < kNutrients; ++i)
    n.diet[std::size_t(i)] = std::min(100.0f, n.diet[std::size_t(i)] + d.food.nutrients[std::size_t(i)] * v);
  // Bad food makes you ill, but never kills you outright.
  n.health = d.food.health < 0 ? std::max(1.0f, n.health + d.food.health) : std::min(100.0f, n.health + d.food.health * v);
  if (d.food.nourishes() || d.food.hunger > 0) addMeal(player_.fatigue, d.id, d.food.hunger, info_.difficulty);
  const ItemIndex ret = d.returns;
  const std::string name = lowerName(d.name);
  const bool ill = d.food.health < 0;
  if (--s.count <= 0) s = {};
  if (ret != kNoItem && player_.inv.add(ret, 1) > 0) player_.handOutput.items[ret] += 1;
  std::string msg = (d.food.hunger > 0 || d.food.nourishes() ? "Ate " : "Drank ") + name;
  if (v <= 0.45f) msg += ". You're sick of " + name + ": it barely fills you. Eat something else for a while";
  else if (v < 0.99f) msg += " (" + std::to_string(int(std::lround(v * 100))) + "%: you've had a lot of it lately)";
  if (ill) msg += ". You feel queasy";
  const DietState after = dietState(n);
  if (after.wellFed && !before.wellFed) msg += ". You're well fed";
  return Result::yes(msg);
}

Result SurvivalWorld::drinkWater() {
  if (player_.dead) return Result::no("");
  // Water within reach: look in a small box around the player's feet and below.
  const CellPos c = cellAt(player_.pos);
  for (std::int64_t dy = 1; dy >= -6; --dy)
    for (std::int64_t dx = -3; dx <= 3; ++dx)
      for (std::int64_t dz = -3; dz <= 3; ++dz)
        if (terrain_.water(c.x + dx, c.y + dy, c.z + dz)) {
          Needs& n = player_.needs;
          if (n.thirst >= 99.5f) return Result::no("You're not thirsty");
          n.thirst = std::min(100.0f, n.thirst + 25.0f);
          // Unboiled water is a gamble on harder settings.
          if (info_.difficulty == Difficulty::Demanding && pb::noise::unit(rollSeed(0xD121C, rolls_++)) < 0.2) {
            n.health = std::max(1.0f, n.health - 10.0f);
            return Result::yes("You drank, but the water made you sick");
          }
          return Result::yes("You drank");
        }
  return Result::no("No water nearby");
}

Result SurvivalWorld::fillPot(int slot) {
  if (player_.dead || slot < 0 || slot >= Inventory::kSlots) return Result::no("");
  ItemStack& s = player_.inv.slots[std::size_t(slot)];
  const ItemIndex pot = rules_.findItem("pb:fired_pot"), full = rules_.findItem("pb:pot_of_water");
  if (s.empty() || s.item != pot || full == kNoItem) return Result::no("You need an empty fired pot");
  const CellPos c = cellAt(player_.pos);
  bool water = false;
  for (std::int64_t dy = 1; dy >= -6 && !water; --dy)
    for (std::int64_t dx = -3; dx <= 3 && !water; ++dx)
      for (std::int64_t dz = -3; dz <= 3 && !water; ++dz) water = terrain_.water(c.x + dx, c.y + dy, c.z + dz);
  if (!water) return Result::no("No water nearby");
  if (--s.count <= 0) s = {};
  if (player_.inv.add(full, 1) > 0) player_.handOutput.items[full] += 1;
  return Result::yes("Filled a pot");
}

// ---- Building ---------------------------------------------------------------------------------------------------------

Result SurvivalWorld::canPlacePart(const PartInstance& p) const {
  if (player_.dead) return Result::no("");
  if (p.def >= rules_.parts().parts().size()) return Result::no("Unknown part");
  if (player_.inv.partCount(p.def, p.material) < 1) return Result::no("You have none of those");
  PartInstance q = p;
  q.id = scene_.nextId();
  Placement pl;
  pl.def = q.def;
  pl.frame = q.frame;
  pl.pos = q.pos;
  pl.rot = q.rot;
  const PlacementResult res = scene_.evaluate(pl);
  if (!res.valid) return Result::no(res.reason.empty() ? "It doesn't fit there" : res.reason);
  const TickBox b = scene_.worldBounds(q);
  const DVec3 c{(b.min.x + b.max.x) * 0.5 * kTickM, (b.min.y + b.max.y) * 0.5 * kTickM, (b.min.z + b.max.z) * 0.5 * kTickM};
  if (!inReach(c)) return Result::no("Too far away");
  const DVec3 plo{player_.pos.x - kPlayerWidth / 2, player_.pos.y + 0.05, player_.pos.z - kPlayerWidth / 2};
  const DVec3 phi{player_.pos.x + kPlayerWidth / 2, player_.pos.y + kPlayerHeight, player_.pos.z + kPlayerWidth / 2};
  if (plo.x < b.max.x * kTickM && b.min.x * kTickM < phi.x && plo.y < b.max.y * kTickM && b.min.y * kTickM < phi.y &&
      plo.z < b.max.z * kTickM && b.min.z * kTickM < phi.z)
    return Result::no("You're standing there");
  return Result::yes();
}

Result SurvivalWorld::placePart(PartInstance p) {
  Result r = canPlacePart(p);
  if (!r.ok) return r;
  p.id = scene_.allocateId();
  std::string reason;
  if (!scene_.addPart(p, {}, &reason)) return Result::no(reason);
  player_.inv.removePart(p.def, p.material);
  scene_.takeEvents();
  return Result::yes();
}

Result SurvivalWorld::dismantle(PartId id) {
  if (player_.dead) return Result::no("");
  const PartInstance* p = scene_.find(id);
  if (!p) return Result::no("Nothing there");
  const TickBox b = scene_.worldBounds(*p);
  if (!inReach({(b.min.x + b.max.x) * 0.5 * kTickM, (b.min.y + b.max.y) * 0.5 * kTickM, (b.min.z + b.max.z) * 0.5 * kTickM}))
    return Result::no("Too far away");
  PartInstance removed;
  if (!scene_.removePart(id, &removed)) return Result::no("Nothing there");
  scene_.takeEvents();
  player_.inv.addPart(removed.def, removed.material);
  return Result::yes("+ 1 " + rules_.parts().part(removed.def).name);
}

// ---- Wildlife ---------------------------------------------------------------------------------------------------------

const std::vector<Feature>& SurvivalWorld::WorldHabitat::features(std::int64_t cx, std::int64_t cz) const {
  const std::uint64_t key = world::chunkKey(cx, cz);
  auto it = features_.find(key);
  if (it != features_.end()) return it->second;
  if (features_.size() > 512) features_.clear();
  std::vector<Feature> fs;
  w_.standingFeatures(cx, cz, fs);
  return features_[key] = std::move(fs);
}

double SurvivalWorld::WorldHabitat::groundY(double x, double z) const {
  return double(w_.terrain_.surfaceY(std::int64_t(std::floor(x / kCellM)), std::int64_t(std::floor(z / kCellM)))) * kPlateM;
}

bool SurvivalWorld::WorldHabitat::water(double x, double z) const {
  const std::int64_t cx = std::int64_t(std::floor(x / kCellM)), cz = std::int64_t(std::floor(z / kCellM));
  return w_.terrain_.water(cx, w_.terrain_.surfaceY(cx, cz), cz);
}

world::Biome SurvivalWorld::WorldHabitat::biome(double x, double z) const {
  return w_.terrain_.column(std::int64_t(std::floor(x / kCellM)), std::int64_t(std::floor(z / kCellM))).biome;
}

bool SurvivalWorld::WorldHabitat::blocked(DVec3 lo, DVec3 hi) const {
  const TickBox box{{std::int64_t(std::floor(lo.x / kTickM)), std::int64_t(std::floor(lo.y / kTickM)), std::int64_t(std::floor(lo.z / kTickM))},
                    {std::int64_t(std::ceil(hi.x / kTickM)), std::int64_t(std::ceil(hi.y / kTickM)), std::int64_t(std::ceil(hi.z / kTickM))}};
  if (w_.scene_.solidIn(box) || w_.boxHitsStation(box)) return true;
  // Tree trunks and boulders.
  const double chunkM = world::kChunkCells * kCellM;
  for (std::int64_t cx = std::int64_t(std::floor((lo.x - 1) / chunkM)); cx <= std::int64_t(std::floor((hi.x + 1) / chunkM)); ++cx)
    for (std::int64_t cz = std::int64_t(std::floor((lo.z - 1) / chunkM)); cz <= std::int64_t(std::floor((hi.z + 1) / chunkM)); ++cz)
      for (const Feature& f : features(cx, cz)) {
        const FeatureDef& d = w_.features_.def(f.def);
        if (d.radius <= 0) continue;
        const double r = d.radius * f.scale * (d.height < 2.0f ? 0.8 : 1.0);
        const double h = d.height < 2.0f ? d.height * f.scale : 3.0;
        if (f.x + r > lo.x && f.x - r < hi.x && f.z + r > lo.z && f.z - r < hi.z && f.y + h > lo.y && f.y < hi.y) return true;
      }
  return false;
}

bool SurvivalWorld::WorldHabitat::findFood(Food food, DVec3 near, double radius, DVec3& at) const {
  const double chunkM = world::kChunkCells * kCellM;
  double best = radius;
  bool found = false;
  for (std::int64_t cx = std::int64_t(std::floor((near.x - radius) / chunkM)); cx <= std::int64_t(std::floor((near.x + radius) / chunkM)); ++cx)
    for (std::int64_t cz = std::int64_t(std::floor((near.z - radius) / chunkM)); cz <= std::int64_t(std::floor((near.z + radius) / chunkM)); ++cz)
      for (const Feature& f : features(cx, cz)) {
        const FeatureDef& d = w_.features_.def(f.def);
        const bool ok = food == Food::Bush ? d.id == "berry_bush" : d.id.rfind("tree_", 0) == 0 && d.height * f.scale >= 3.5f;
        if (!ok) continue;
        const double dd = std::hypot(f.x - near.x, f.z - near.z);
        if (dd < best) {
          best = dd;
          at = {f.x, f.y, f.z};
          found = true;
        }
      }
  return found;
}

Result SurvivalWorld::canStrike(std::uint32_t id, DVec3 eye, DVec3 dir) const {
  if (player_.dead || !life_) return Result::no("");
  const life::Creature* c = life_->find(id);
  if (!c || !c->alive()) return Result::no("Nothing there");
  if (c->tame) return Result::no("That's " + c->name + ", your " + lowerName(life_->species().def(c->species).name));
  const ItemStack& hand = player_.inv.slots[std::size_t(player_.hotbar)];
  const WeaponStats w = rules_.weapon(hand.empty() ? kNoItem : hand.item);
  std::uint32_t got = 0;
  double t = 0;
  if (!life_->raycast(eye, dir, w.reach, false, got, t) || got != id) return Result::no("Too far away");
  if (player_.swing > 0) return Result::no("");
  return Result::yes(life_->species().def(c->species).name);
}

Result SurvivalWorld::strike(std::uint32_t id, DVec3 eye, DVec3 dir) {
  Result r = canStrike(id, eye, dir);
  if (!r.ok) return r;
  const life::Creature& c = *life_->find(id);
  const life::SpeciesDef& sd = life_->species().def(c.species);
  const int slot = player_.hotbar;
  const ItemStack& hand = player_.inv.slots[std::size_t(slot)];
  const WeaponStats w = rules_.weapon(hand.empty() ? kNoItem : hand.item);
  float dmg = w.damage;
  if (player_.needs.stamina < 5) dmg *= 0.6f;  // tired
  dmg *= dietState(player_.needs).strike;      // short of protein
  // A sleeping or resting animal doesn't see it coming.
  if (c.mode == life::Mode::Sleep || c.mode == life::Mode::Rest) dmg *= 2;
  std::uint32_t got = 0;
  double t = 0;
  life_->raycast(eye, dir, w.reach, false, got, t);
  const DVec3 point{eye.x + dir.x * t, eye.y + dir.y * t, eye.z + dir.z * t};
  life_->hit(id, dmg, w.type, point, dir, {time_, daySeconds(), timeOfDay()});
  player_.swing = w.swing;
  player_.needs.stamina = std::max(0.0f, player_.needs.stamina - 3.0f);
  r.message.clear();
  if (!hand.empty() && rules_.item(hand.item).isTool) {
    const std::string kind = rules_.item(hand.item).tool.kind;
    if (player_.inv.wear(slot, wearAmount())) r.message = "Your " + kind + " broke! ";
  }
  for (life::HitEvent& h : life_->takeHits()) {
    if (h.victim == id && h.killed) r.message += "You killed the " + lowerName(sd.name) + ".";
    hits_.push_back(h);
  }
  return r;
}

Result SurvivalWorld::canButcher(std::uint32_t id, float* seconds) const {
  if (player_.dead || !life_) return Result::no("");
  const life::Creature* c = life_->find(id);
  if (!c || c->alive()) return Result::no("");
  const life::SpeciesDef& sd = life_->species().def(c->species);
  if (!inReach(life_->center(*c))) return Result::no("Too far away");
  const int knife = player_.inv.bestTool("knife");
  if (knife < 0) return Result::no("Needs a knife to butcher");
  const float s = sd.butcherSeconds / rules_.item(player_.inv.slots[std::size_t(knife)].item).tool.speed;
  if (seconds) *seconds = s;
  return Result::yes("Dead " + lowerName(sd.name) + " (" + fmtSeconds(s) + ")");
}

Result SurvivalWorld::butcher(std::uint32_t id) {
  Result r = canButcher(id);
  if (!r.ok) return r;
  const life::Creature& c = *life_->find(id);
  const life::SpeciesDef& sd = life_->species().def(c.species);
  const int knife = player_.inv.bestTool("knife");
  r.message = player_.inv.wear(knife, wearAmount()) ? "Your knife broke! " : "";
  std::string got;
  for (std::size_t i = 0; i < sd.drops.size(); ++i) {
    const life::SpeciesDrop& dr = sd.drops[i];
    const ItemIndex item = rules_.findItem(dr.item);
    if (item == kNoItem) continue;
    const std::uint64_t h = rollSeed(std::uint64_t(id) ^ (std::uint64_t(i) << 56) ^ 0xB07C4E5ull, rolls_);
    int n = dr.min + int(pb::noise::unit(h) * double(dr.max - dr.min + 1));
    n = std::clamp(n, dr.min, dr.max);
    if (c.young) n = std::max(dr.min > 0 ? 1 : 0, n / 2);
    if (n <= 0) continue;
    const int over = player_.inv.add(item, n);
    if (over > 0) player_.handOutput.items[item] += over;
    if (!got.empty()) got += ", ";
    got += std::to_string(n) + " " + rules_.item(item).name;
  }
  ++rolls_;
  player_.needs.stamina = std::max(0.0f, player_.needs.stamina - 4.0f);
  life_->remove(id);
  r.message += got.empty() ? "Nothing useful" : "+ " + got;
  return r;
}

Result SurvivalWorld::canFeed(std::uint32_t id) const {
  if (player_.dead || !life_) return Result::no("");
  const life::Creature* c = life_->find(id);
  if (!c || !c->alive()) return Result::no("");
  const life::SpeciesDef& sd = life_->species().def(c->species);
  const ItemStack& hand = player_.inv.slots[std::size_t(player_.hotbar)];
  if (hand.empty() || !sd.tameable()) return Result::no("");
  const ItemDef& food = rules_.item(hand.item);
  const std::string who = c->tame ? c->name : "The " + lowerName(sd.name);
  if (!sd.eats(food.id)) return Result::no(who + " doesn't eat " + lowerName(food.name));
  const DVec3 m = life_->center(*c);
  if (std::hypot(m.x - player_.pos.x, m.z - player_.pos.z) > kFeedReach || std::abs(m.y - player_.pos.y) > 2.5)
    return Result::no(c->tame ? "Come closer to feed " + c->name : "Let it come closer to take the " + lowerName(food.name));
  if (c->tame && c->health >= c->maxHealth - 0.01f) return Result::no(c->name + " isn't hungry");
  return Result::yes(c->tame ? "Feed " + c->name : "Feed the " + lowerName(sd.name));
}

Result SurvivalWorld::feed(std::uint32_t id) {
  Result r = canFeed(id);
  if (!r.ok) return r;
  ItemStack& hand = player_.inv.slots[std::size_t(player_.hotbar)];
  const std::string foodId = rules_.item(hand.item).id, foodName = lowerName(rules_.item(hand.item).name);
  life::Observer o;
  o.pos = player_.pos;
  o.present = true;
  const life::FeedResult f = life_->feed(id, foodId, o, {time_, daySeconds(), timeOfDay()});
  const life::Creature* c = life_->find(id);
  const std::string species = c ? lowerName(life_->species().def(c->species).name) : "animal";
  switch (f.what) {
    case life::Feed::Fed:
      r = Result::yes("The " + species + " takes the " + foodName + " from your hand (" + std::to_string(f.fed) + " of " +
                      std::to_string(f.needed) + ")");
      break;
    case life::Feed::Tamed: r = Result::yes("The " + species + " is tame! You call it " + c->name + "."); break;
    case life::Feed::Healed: r = Result::yes(c->name + " eats the " + foodName + " and looks better"); break;
    case life::Feed::Full: return Result::no(c->name + " isn't hungry");
    case life::Feed::Scared: return Result::no("It's too frightened: come slowly, holding its food");
    case life::Feed::Angry: return Result::no("It's too angry to eat from your hand");
    case life::Feed::WrongFood: return Result::no("It doesn't eat " + foodName);
    default: return Result::no("It won't take food from you");
  }
  if (--hand.count <= 0) hand = {};
  return r;
}

bool SurvivalWorld::isPet(std::uint32_t id) const {
  const life::Creature* c = life_ ? life_->find(id) : nullptr;
  return c && c->tame && c->alive();
}

Result SurvivalWorld::setPetStay(std::uint32_t id, bool stay) {
  if (!isPet(id)) return Result::no("");
  life_->setStay(id, stay);
  const life::Creature& c = *life_->find(id);
  return Result::yes(c.name + (stay ? " stays here" : " follows you"));
}

Result SurvivalWorld::renamePet(std::uint32_t id, const std::string& name) {
  if (!isPet(id)) return Result::no("");
  life_->rename(id, name);
  return Result::yes();
}

Result SurvivalWorld::releasePet(std::uint32_t id) {
  if (!isPet(id)) return Result::no("");
  const std::string name = life_->find(id)->name;
  life_->release(id);
  return Result::yes(name + " is free and wild again");
}

Result SurvivalWorld::callPets() {
  if (player_.dead || !life_) return Result::no("");
  if (life_->tameCount() == 0) return Result::no("You haven't tamed any animals yet");
  const int n = life_->callTame(player_.pos, 80);
  if (n == 0) return Result::no("None of your animals is near enough to hear you");
  return Result::yes(n == 1 ? "You call your animal" : "You call your " + std::to_string(n) + " animals");
}

std::vector<life::HitEvent> SurvivalWorld::takeHits() {
  std::vector<life::HitEvent> out;
  out.swap(hits_);
  return out;
}

std::vector<life::Notice> SurvivalWorld::takeNotices() {
  std::vector<life::Notice> out;
  out.swap(notices_);
  return out;
}

}  // namespace pb::survival
