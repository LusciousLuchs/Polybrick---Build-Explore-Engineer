#include "survival/SurvivalWorld.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "world/Climate.hpp"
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
    if (s.vessel) continue;  // afloat: not part of the ground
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
      waves_(gen_.settings().seed),
      vesselWorld_(*this),
      habitat_(*this) {
  info_.dayMinutes = std::clamp(info_.dayMinutes, 4.0f, 240.0f);
  info_.seasonDays = clampSeasonDays(info_.seasonDays);
  scene_.setGround(&ground_);
  player_.inv.setRules(&rules_);
  // Each crop's growth stages, as feature defs.
  for (const CropDef& c : rules_.crops()) {
    std::array<std::uint16_t, 4> st{};
    for (std::size_t i = 0; i < 4; ++i) {
      const int d = features_.find(c.stages[i]);
      st[i] = std::uint16_t(d < 0 ? 0 : d);
    }
    cropDefs_.push_back(st);
  }
  if (species && species->size() > 0) {
    life_ = std::make_unique<life::Ecosystem>(*species);
    life_->setSeed(info_.gen.seed);
  }
  terrain_.setIceYear(snowYear());
}

SurvivalWorld::~SurvivalWorld() = default;

void SurvivalWorld::startNew() {
  time_ = kStartTimeOfDay * daySeconds();
  terrain_.setIceYear(snowYear());
  std::int64_t x, z;
  gen_.findSpawn(x, z);
  const std::int64_t y = terrain_.surfaceY(x, z);
  player_ = Player();
  player_.inv.setRules(&rules_);
  player_.pos = {(x + 0.5) * kCellM, y * kPlateM, (z + 0.5) * kCellM};
  player_.spawn = player_.pos;
  if (life_) life_->clear();
  vessels_.clear();
  nextVessel_ = 1;
  helm_ = aboard_ = 0;
  plots_.clear();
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

SkyState SurvivalWorld::sky() const { return skyAt(time_, daySeconds(), info_.seasonDays); }

Calendar SurvivalWorld::calendar() const { return calendarAt(time_, daySeconds(), info_.seasonDays); }

float SurvivalWorld::sunHeight() const { return float(sky().sun.y); }

float SurvivalWorld::noonSunHeight() const { return float(survival::noonSunHeight(calendar().yearFraction)); }

life::Clock SurvivalWorld::clock() const {
  life::Clock c{time_, daySeconds(), timeOfDay()};
  c.sunHeight = sunHeight();
  c.sunNoon = noonSunHeight();
  c.season = std::uint8_t(calendar().season);
  return c;
}

void SurvivalWorld::seasonLook(Feature& f) const {
  if (features_.def(f.def).crop) return;  // a crop's look is its plot's doing (dead or green), whatever the season
  // The feature carries its own climate: no need to make the ground it stands on.
  world::Column col;
  col.biome = f.biome;
  col.temperature = f.temperature;
  const Calendar cal = calendar();
  const int season = int(cal.season);
  f.inSeason = world::tropical(col.biome) ? world::kAllSeasons : std::uint8_t(1 << season);
  const FeatureDef& d = features_.def(f.def);
  f.leaves = world::leafStage(d.foliage, col.biome, world::dailyMeanTemperature(col, cal.dayFraction), season);
}

float SurvivalWorld::airTemperature(DVec3 p) const { return airTemperatureAt(p, time_); }

float SurvivalWorld::airTemperatureAt(DVec3 p, double t) const {
  const world::Column c = terrain_.column(std::int64_t(std::floor(p.x / kCellM)), std::int64_t(std::floor(p.z / kCellM)));
  // Yearly average at the surface, a day-night swing (a little wider in summer and winter, when the sun stands higher
  // or nights are longer), and a little cooler higher up (6.5 C per km).
  const double above = std::max(0.0, p.y - std::max(0, c.height) * kPlateM);
  const float sunY = float(skyAt(t, daySeconds(), info_.seasonDays).sun.y);
  const float sun = std::clamp(sunY / float(std::cos(kLatitudeDeg * kPi / 180)), -1.3f, 1.3f);
  // The season: summer warmer and winter colder, by how wide the biome's seasons swing.
  const float season = world::seasonalOffset(c.biome, calendarAt(t, daySeconds(), info_.seasonDays).yearFraction);
  return c.temperature + season + 6.0f * sun - 1.0f - float(above * 0.0065);
}

float SurvivalWorld::groundTemperature(DVec3 p) const { return groundTemperatureAt(p, time_); }

float SurvivalWorld::groundTemperatureAt(DVec3 p, double t) const {
  const world::Column c = terrain_.column(std::int64_t(std::floor(p.x / kCellM)), std::int64_t(std::floor(p.z / kCellM)));
  // Earth evens out the day and most of the year: a quarter of the air's seasonal swing, half a season late.
  const double yf = calendarAt(t, daySeconds(), info_.seasonDays).yearFraction;
  return c.temperature + 0.25f * world::seasonalOffset(c.biome, yf - 0.125) - 1.0f;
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
  float left = dt * (1.0f + kCraftingSpeed * skillFraction(Skill::Crafting));  // practised hands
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
        const float f = rules_.item(o.item).perishable() ? j.fresh : 1.0f;
        int over = toPack ? player_.inv.add(o.item, o.count, -1, f) : o.count;
        if (over > 0) out.add(o.item, over, f);
      }
    }
    j.progress = 0;
    gainSkill(Skill::Crafting, 1.5f);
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
  if (d.sun) {
    if (sky().sun.y <= 0.05) {
      if (why) *why = "Waiting for the sun";
      return false;
    }
    if (!underSky(s)) {
      if (why) *why = "Needs open sky: it's under cover";
      return false;
    }
  }
  return true;
}

float SurvivalWorld::stationSpeed(const Station& s) const {
  const StationDef& d = rules_.station(s.def);
  if (!d.sun) return 1;
  // Warmth (the air, plus the sun on it) and dry air: 1 at 20 C in middling air, twice that in a desert.
  const DVec3 c = stationCenter(s);
  const float t = storageTemperatureAt(s, time_, 0, true);
  const float m = terrain_.column(std::int64_t(std::floor(c.x / kCellM)), std::int64_t(std::floor(c.z / kCellM))).moisture;
  const float warm = (t + 5.0f) / 30.0f, dry = 1.3f - 0.6f * m;
  return std::clamp(warm * dry, kSunSpeedMin, kSunSpeedMax) * (1.0f + kSurvivalSun * skillFraction(Skill::Survival));
}

void SurvivalWorld::tick(float dt, const Activity& act) {
  if (dt <= 0) return;
  dt = std::min(dt, 1.0f);
  time_ += dt;
  terrain_.setIceYear(snowYear());  // a new day's ice (closing yesterday's holes)
  aboard_ = act.aboard;
  updateVessels(dt);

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
  for (Station& s : stations_)
    if (!s.queue.empty()) advance(s.queue, s.output, dt * stationSpeed(s), stationWorking(s), false);
  if (!player_.dead) advance(player_.handQueue, player_.handOutput, dt, true, true);

  if (!player_.dead) {
    Exposure e;
    e.airC = airTemperature(player_.pos);
    e.fireC = fireWarmth(player_.pos);
    e.sprinting = act.sprinting;
    const Vessel* rowing = vessel(helm_);
    e.working = act.working || !player_.handQueue.empty() || (rowing && rowing->helm.row != 0 && rowing->stats().oars > 0);
    e.swimming = act.swimming;
    e.clothingC = wornWarmth();
    e.load = load();
    e.blocking = player_.blocking;
    e.sick = player_.sick > 0;
    e.tipsy = player_.tipsy;
    updateNeeds(player_.needs, info_.difficulty, e, dt);
    fadeFatigue(player_.fatigue, info_.difficulty, dt);
    if (!player_.needs.alive()) player_.dead = true;
  }

  // Wildlife.
  player_.swing = std::max(0.0f, player_.swing - dt);
  if (player_.draw >= 0 && !canDraw().ok) player_.draw = -1;  // put away, out of ammo, or dead
  updateProjectiles(dt);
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
    if (const ItemStack& hand = player_.inv.slots[std::size_t(player_.hotbar)]; !hand.empty()) {
      o.held = rules_.item(hand.item).id;
      o.heldFood = rules_.item(hand.item).isFood;
    }
    const DifficultyRules& dr = difficultyRules(info_.difficulty);
    life_->healthScale = dr.creatureHealth;
    life_->enemySpawnScale = dr.enemySpawns;
    life_->safeCentre = player_.spawn;
    life_->safeRadius = float(safeRadius);
    if (!freezeLife) life_->update(dt, habitat_, o, clock());
    for (life::HitEvent& h : life_->takeHits()) {
      if (h.victim == life::kPlayer) {
        if (player_.dead) continue;
        const float mult = difficultyRules(info_.difficulty).creatureDamage;
        h.damage *= mult;
        h.venom *= mult;
        const float before = h.damage;
        guard(h);
        // A raised shield takes most of the shove too; armour doesn't.
        if (h.blocked && before > 0) {
          const double k = 0.25 + 0.75 * double(std::clamp(h.damage / before, 0.0f, 1.0f));
          h.knock = {h.knock.x * k, h.knock.y * k, h.knock.z * k};
        }
        player_.poison += h.venom;
        std::string by = "an animal";
        if (const life::Creature* c = life_->find(h.attacker)) by = life_->species().def(c->species).name;
        hurt(h.damage, by);
      }
      hits_.push_back(h);
    }
    for (life::Notice& n : life_->takeNotices()) notices_.push_back(std::move(n));
    // A seagull made off with the food in your hand.
    for (std::uint32_t id : life_->takeThefts()) {
      ItemStack& hand = player_.inv.slots[std::size_t(player_.hotbar)];
      if (hand.empty() || player_.dead) continue;
      const std::string what = lowerName(rules_.item(hand.item).name);
      if (--hand.count <= 0) hand = {};
      std::string who = "A bird";
      if (const life::Creature* c = life_->find(id)) who = "The " + lowerName(life_->species().def(c->species).name);
      notices_.push_back({id, who + " snatches the " + what + " out of your hand!", true});
    }
    // Nobody is collecting them (a test, or a server with no one watching): keep the newest.
    if (hits_.size() > 256) hits_.erase(hits_.begin(), hits_.end() - 128);
    if (notices_.size() > 32) notices_.erase(notices_.begin(), notices_.end() - 16);
  }
  if (player_.poison > 0 && !player_.dead) {
    const float p = std::min(player_.poison, 3.0f * dt);
    player_.poison -= p;
    hurt(p, "venom");
  }
  // Drink wears off.
  if (player_.tipsy > 0 && !player_.dead) {
    const float before = player_.tipsy;
    player_.tipsy = std::max(0.0f, player_.tipsy - dt * 100.0f / kTipsyFadeSeconds);
    if (before >= kTipsyLow && player_.tipsy < kTipsyLow) notices_.push_back({0, "Your head clears", false});
  }
  // Food poisoning: now and then you lose some of what you've eaten, until it passes.
  if (player_.sick > 0 && !player_.dead) {
    player_.sick = std::max(0.0f, player_.sick - dt);
    player_.retch -= dt;
    if (player_.sick <= 0) {
      notices_.push_back({0, "You feel better: the food poisoning has passed", true});
    } else if (player_.retch <= 0) {
      player_.retch = kSickRetchSeconds * float(0.7 + 0.6 * pb::noise::unit(rollSeed(0x5E7C4, rolls_++)));
      Needs& n = player_.needs;
      n.hunger = std::max(0.0f, n.hunger - 10.0f);
      n.thirst = std::max(0.0f, n.thirst - 6.0f);
      for (float& g : n.diet) g = std::max(0.0f, g - 4.0f);
      notices_.push_back({0, "You're sick: you lost some of what you ate", true});
    }
  }
  spoil(dt);
  if (!plots_.empty()) updatePlots();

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
    player_.worn = {};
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
  player_.sick = 0;
  player_.retch = 0;
  player_.tipsy = 0;
  player_.swing = 0;
  player_.blocking = false;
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
  // Drop harvested ones, and ones whose ground has been dug away. Only an edit can take the ground from under a
  // feature on land (it stands on its column's top cell), so this never needs the chunk's columns: the game asks for
  // chunks far out that the terrain hasn't made, and making them here would stall the frame.
  std::size_t w = start;
  for (std::size_t i = start; i < out.size(); ++i) {
    const Feature& f = out[i];
    if (!featureAvailable(f)) continue;
    world::Mat m;
    if (f.y > 0) {
      const CellPos c = cellAt({f.x, f.y - 0.01, f.z});
      if (terrain_.editAt(c.x, c.y, c.z, m) && (m == world::Mat::Air || world::tilled(m))) continue;  // dug, or hoed
    }
    out[w] = f;
    seasonLook(out[w++]);
  }
  out.resize(w);
  // The crops standing on this chunk's plots.
  for (const auto& [key, p] : plots_) {
    if (p.bare()) continue;
    if (floorDiv(p.cell.x, world::kChunkCells) != cx || floorDiv(p.cell.z, world::kChunkCells) != cz) continue;
    Feature f;
    cropFeature(p, f);
    out.push_back(f);
  }
}

bool SurvivalWorld::findFeature(std::uint64_t id, Feature& out) const {
  if (isCropFeature(id)) {
    const Plot* p = plotOfFeature(id);
    if (!p) return false;
    cropFeature(*p, out);
    return true;
  }
  // The game asks about the same tree every frame while you aim at it; features never move, so remember the last few.
  for (std::size_t i = 0; i < foundCount_; ++i)
    if (foundFeatures_[i].id == id) {
      out = foundFeatures_[i];
      seasonLook(out);
      return true;
    }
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
          seasonLook(out);
          foundFeatures_[foundNext_] = f;
          foundNext_ = (foundNext_ + 1) % foundFeatures_.size();
          foundCount_ = std::max(foundCount_, foundNext_ == 0 ? foundFeatures_.size() : foundNext_);
          return true;
        }
    }
  return false;
}

Result SurvivalWorld::canHarvest(std::uint64_t id, float* seconds) const {
  if (player_.dead) return Result::no("");
  if (isCropFeature(id)) return canReap(id, seconds);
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
  s /= dietState(player_.needs).work * tipsyWork(player_.tipsy);  // short of protein, or drink
  if (seconds) *seconds = s;
  return Result::yes(d.name + " (" + fmtSeconds(s) + ")");
}

Result SurvivalWorld::harvest(std::uint64_t id) {
  if (isCropFeature(id)) return reap(id);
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
    if (!(dr.seasons & f.inSeason)) continue;  // out of season (berries in winter)
    if (f.leaves == world::LeafStage::Bare && d.foliage == world::Foliage::Deciduous && dr.item == "pb:leaves") continue;
    const std::uint64_t h = rollSeed(id ^ (std::uint64_t(i) << 56), rolls_);
    int n = dr.min + int(pb::noise::unit(h) * double(dr.max - dr.min + 1));
    n = std::clamp(n, dr.min, dr.max);
    if (n <= 0) continue;
    // A practised forager finds more: up to kSurvivalDrops as much, the odd one rolled.
    const float more = float(n) * kSurvivalDrops * skillFraction(Skill::Survival);
    n += int(more) + (pb::noise::unit(pb::noise::mix64(h)) < double(more - std::floor(more)) ? 1 : 0);
    const int over = player_.inv.add(item, n);
    if (over > 0) player_.handOutput.items[item] += over;
    if (!got.empty()) got += ", ";
    got += std::to_string(n) + " " + rules_.item(item).name;
  }
  ++rolls_;
  harvested_[id] = time_;
  habitat_.forgetChunk(world::chunkKey(floorDiv(std::int64_t(std::floor(f.x / kCellM)), world::kChunkCells),
                                       floorDiv(std::int64_t(std::floor(f.z / kCellM)), world::kChunkCells)));
  if (life_ && d.id.rfind("nest", 0) == 0) life_->disturb({f.x, f.y, f.z}, 16);  // the geese and swans about it come for you
  r.message += got.empty() ? "Nothing useful" : "+ " + got;
  if (const std::string up = gainSkill(Skill::Survival, got.empty() ? 0.5f : 2.0f); !up.empty()) r.message += ". " + up;
  return r;
}

// ---- Terrain ----------------------------------------------------------------------------------------------------------

bool SurvivalWorld::waterAt(DVec3 p) const {
  const CellPos c = cellAt(p);
  return terrain_.water(c.x, c.y, c.z);
}

bool SurvivalWorld::cellBlocked(CellPos c, bool checkPlayer, std::string* why) const {
  Blockers b;
  gatherBlockers(c, c, b);
  if (blockedBy(b, c, why)) return true;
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

void SurvivalWorld::gatherBlockers(CellPos lo, CellPos hi, Blockers& out) const {
  // The cells and the layer on top of them: something resting on a cell's studs counts too.
  const TickBox a = cellTicks(lo), b = cellTicks(hi);
  const TickBox box{a.min, {b.max.x, b.max.y + 1, b.max.z}};
  for (const PartInstance& p : scene_.parts())
    if (const TickBox pb = scene_.worldBounds(p); overlaps(pb, box)) out.parts.push_back(pb);
  for (std::int64_t cx = floorDiv(lo.x, world::kChunkCells); cx <= floorDiv(hi.x, world::kChunkCells); ++cx)
    for (std::int64_t cz = floorDiv(lo.z, world::kChunkCells); cz <= floorDiv(hi.z, world::kChunkCells); ++cz)
      standingFeatures(cx, cz, out.features);
}

bool SurvivalWorld::blockedBy(const Blockers& b, CellPos c, std::string* why) const {
  const TickBox box = cellTicks(c);
  const TickBox above{{box.min.x, box.max.y, box.min.z}, {box.max.x, box.max.y + 1, box.max.z}};
  for (const TickBox& pb : b.parts)
    if (overlaps(pb, box) || overlaps(pb, above)) {
      if (why) *why = "A part is built there";
      return true;
    }
  if (boxHitsStation(box) || boxHitsStation(above)) {
    if (why) *why = "A workstation stands there";
    return true;
  }
  // Standing features on this cell (or rooted on it).
  for (const Feature& f : b.features) {
    const CellPos fc = cellAt({f.x, f.y - 0.01, f.z});
    if (fc.x == c.x && fc.z == c.z && (fc.y == c.y || (fc.y + 1 == c.y && features_.def(f.def).radius > 0))) {
      if (why) *why = features_.def(f.def).name + " is in the way";
      return true;
    }
  }
  return false;
}

float SurvivalWorld::digSeconds(Mat m, std::string* why) const {
  const world::MatInfo& mi = world::matInfo(m);
  const int slot = digToolSlot(m);
  if (std::string(mi.tool) == "pick") {
    if (slot < 0) {
      if (why) *why = std::string(mi.name) + (m == Mat::Ice ? " needs a pick or an axe" : " needs a pick");
      return -1;
    }
    const ToolInfo& t = rules_.item(player_.inv.slots[std::size_t(slot)].item).tool;
    if (t.tier < (mi.hardness > 3.2f ? 1 : 0)) {
      if (why) *why = std::string(mi.name) + " needs a copper pick or better";
      return -1;
    }
    return mi.hardness * 0.8f / t.speed;
  }
  if (slot >= 0) return mi.hardness * 0.4f / rules_.item(player_.inv.slots[std::size_t(slot)].item).tool.speed;
  return mi.hardness;
}

namespace {
constexpr std::int64_t kDeepestDig = -2000;
}

std::vector<CellPos> SurvivalWorld::digCells(CellPos c, Dir face, bool one) const {
  std::vector<CellPos> out;
  const Mat aimed = terrain_.cell(c.x, c.y, c.z);
  if (aimed == Mat::Air) return out;
  out.push_back(c);
  const int slot = digToolSlot(aimed);
  if (one || slot < 0) return out;
  // The patch lies across the face: two axes in its plane, and the normal pointing out of it.
  const IVec3 n = dirVector(face);
  const IVec3 u = n.x != 0 ? IVec3{0, 1, 0} : IVec3{1, 0, 0};
  const IVec3 v = n.z != 0 ? IVec3{0, 1, 0} : IVec3{0, 0, 1};
  const int h = kDigSpan / 2;
  std::vector<CellPos> more;
  CellPos lo = c, hi = c;
  for (int a = -h; a <= h; ++a)
    for (int b = -h; b <= h; ++b) {
      if (a == 0 && b == 0) continue;
      const CellPos p{c.x + a * u.x + b * v.x, c.y + a * u.y + b * v.y, c.z + a * u.z + b * v.z};
      if (p.y < kDeepestDig) continue;
      const Mat m = terrain_.cell(p.x, p.y, p.z);
      // Solid, open on the side you dig from, and the same tool's work (a shovel leaves the rock in a bank of earth).
      if (m == Mat::Air || terrain_.cell(p.x + n.x, p.y + n.y, p.z + n.z) != Mat::Air) continue;
      if (digToolSlot(m) != slot || digSeconds(m) < 0) continue;
      more.push_back(p);
      lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
      hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
    }
  if (more.empty()) return out;
  // Nothing built, placed or growing on it.
  Blockers blockers;
  gatherBlockers(lo, hi, blockers);
  for (const CellPos& p : more)
    if (!blockedBy(blockers, p, nullptr)) out.push_back(p);
  return out;
}

Result SurvivalWorld::canDig(CellPos c, Dir face, bool one, float* seconds, std::vector<CellPos>* cells) const {
  if (cells) cells->clear();
  if (player_.dead) return Result::no("");
  const Mat m = terrain_.cell(c.x, c.y, c.z);
  if (m == Mat::Air) return Result::no("Nothing to dig");
  if (!inReach(cellCenterM(c))) return Result::no("Too far away");
  if (c.y < kDeepestDig) return Result::no("Too deep");
  std::string why;
  // Only what's on top blocks digging; the player standing on it is fine.
  if (cellBlocked(c, false, &why)) return Result::no(why);
  float s = digSeconds(m, &why);
  if (s < 0) return Result::no(why);
  std::vector<CellPos> area = digCells(c, face, one);
  if (area.size() > 1) {
    // Each cell's time, but a patch goes quicker than the cells one at a time: the square root of the count.
    float sum = 0;
    for (const CellPos& p : area) sum += digSeconds(terrain_.cell(p.x, p.y, p.z));
    s = sum / std::sqrt(float(area.size()));
  }
  s /= 1.0f + kMiningSpeed * skillFraction(Skill::Mining);  // a practised digger
  if (player_.needs.stamina < 5) s *= 1.5f;
  s /= dietState(player_.needs).work * tipsyWork(player_.tipsy);
  if (seconds) *seconds = s;
  std::string msg = world::matInfo(m).name;
  if (area.size() > 1) msg += ": " + std::to_string(area.size()) + " studs";
  if (cells) *cells = std::move(area);
  return Result::yes(msg + " (" + fmtSeconds(s) + ")");
}

Result SurvivalWorld::dig(CellPos c, Dir face, bool one) {
  std::vector<CellPos> area;
  Result r = canDig(c, face, one, nullptr, &area);
  if (!r.ok) return r;
  r.message.clear();
  const float scale = std::sqrt(float(area.size()));
  const int toolSlot = digToolSlot(terrain_.cell(c.x, c.y, c.z));
  const std::string toolKind = toolSlot >= 0 ? rules_.item(player_.inv.slots[std::size_t(toolSlot)].item).tool.kind : "";
  if (toolSlot >= 0 && player_.inv.wear(toolSlot, wearAmount() * scale)) r.message = "Your " + toolKind + " broke! ";
  // Snow lying on the top of the ground comes away with it. Look before anything is dug, so a column dug from the top
  // down gives its snow once.
  std::vector<char> snowTop(area.size(), 0);
  bool holeInIce = false;
  for (std::size_t i = 0; i < area.size(); ++i) {
    const CellPos& p = area[i];
    const Mat m = terrain_.cell(p.x, p.y, p.z);
    snowTop[i] = m != Mat::Snow && m != Mat::Ice && p.y + 1 > 0 && terrain_.surfaceY(p.x, p.z) == p.y + 1 &&
                 world::snowy(p.x, p.z, terrain_.column(p.x, p.z), snowYear());
    holeInIce = holeInIce || (p.y == world::kIceY && m == Mat::Ice && terrain_.frozenOver(p.x, p.z));
  }
  std::vector<std::pair<ItemIndex, int>> got;  // in the order they first came
  const auto gain = [&](ItemIndex it) {
    if (it == kNoItem) return;
    for (auto& [item, n] : got)
      if (item == it) {
        ++n;
        return;
      }
    got.push_back({it, 1});
  };
  const ItemIndex snow = rules_.findItem("pb:snow");
  std::vector<std::uint64_t> chunks;
  for (std::size_t i = 0; i < area.size(); ++i) {
    const CellPos& p = area[i];
    const Mat m = terrain_.cell(p.x, p.y, p.z);
    if (world::tilled(m))  // a plot dug out is a plot no more
      if (auto it = plots_.find(plotKey(p.x, p.z)); it != plots_.end() && it->second.cell.y == p.y) dropPlot(it->first);
    terrain_.setCell(p.x, p.y, p.z, Mat::Air);
    gain(rules_.digItem(m));
    if (snowTop[i]) gain(snow);
    const std::uint64_t k = world::chunkKey(floorDiv(p.x, world::kChunkCells), floorDiv(p.z, world::kChunkCells));
    if (std::find(chunks.begin(), chunks.end(), k) == chunks.end()) chunks.push_back(k);
  }
  for (const std::uint64_t k : chunks) habitat_.forgetChunk(k);
  player_.needs.stamina = std::max(0.0f, player_.needs.stamina - 3.0f * scale);
  for (std::size_t i = 0; i < got.size(); ++i) {
    const auto [it, n] = got[i];
    if (const int over = player_.inv.add(it, n); over > 0) player_.handOutput.items[it] += over;
    r.message += (i == 0 ? "+ " : ", ") + std::to_string(n) + " " + rules_.item(it).name;
  }
  if (holeInIce) r.message += ". A hole in the ice: water to drink and fill pots (it freezes over again tomorrow)";
  if (const std::string up = gainSkill(Skill::Mining, 0.5f * float(area.size())); !up.empty()) r.message += ". " + up;
  return r;
}

int SurvivalWorld::digToolSlot(Mat m) const {
  const world::MatInfo& mi = world::matInfo(m);
  if (std::string(mi.tool) != "pick") return player_.inv.bestTool("shovel");
  const int pick = player_.inv.bestTool("pick");
  if (pick >= 0 || m != Mat::Ice) return pick;
  return player_.inv.bestTool("axe");  // ice can be chopped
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
  if (const Plot* p = plotAt(c); p && c.y == p->cell.y + 1) dropPlot(plotKey(c.x, c.z));  // buried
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
  const DVec3 c{(b.min.x + b.max.x) * 0.5, (b.min.y + b.max.y) * 0.5, (b.min.z + b.max.z) * 0.5};
  if (s.vessel)
    if (const Vessel* v = vessel(s.vessel)) return v->ticksToWorld(c);
  return {c.x * kTickM, c.y * kTickM, c.z * kTickM};
}

bool SurvivalWorld::boxHitsStation(const TickBox& t, std::uint32_t except) const {
  for (const Station& s : stations_)
    if (!s.vessel && s.id != except && overlaps(stationTicks(s), t)) return true;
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
  st.items.resize(std::size_t(rules_.station(st.def).slots));
  st.updated = time_;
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
  for (const ItemStack& it : s->items)
    if (!it.empty()) return Result::no("Empty it first");
  // Parts resting on it would float.
  const TickBox t = stationTicks(*s);
  const TickBox above{{t.min.x, t.max.y, t.min.z}, {t.max.x, t.max.y + 1, t.max.z}};
  Vessel* v = s->vessel ? vessel(s->vessel) : nullptr;
  if (v) {
    if (v->scene().solidIn(above)) return Result::no("Something is built on it");
  } else {
    for (const PartInstance& p : scene_.parts())
      if (overlaps(scene_.worldBounds(p), above)) return Result::no("Something is built on it");
  }
  const StationDef& d = rules_.station(s->def);
  if (player_.inv.room(d.item) < 1) return Result::no("Your pack is full");
  player_.inv.add(d.item, 1);
  // Unburnt fuel is lost: a fire can't be packed up.
  stations_.erase(stations_.begin() + (s - stations_.data()));
  if (v) refreshVessel(*v);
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
  if (id != 0) catchUp(id);
  for (auto it = t->items.begin(); it != t->items.end();) {
    const int over = player_.inv.add(it->first, it->second, -1, t->freshOf(it->first));
    if (over > 0) {
      it->second = over;
      left = true;
      ++it;
    } else {
      t->fresh.erase(it->first);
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
    if (s.vessel) {
      // Aboard: the ray in the vessel's frame (turning keeps lengths, so the distance along it is the same).
      const Vessel* v = vessel(s.vessel);
      if (!v) continue;
      const DVec3 lo = v->toLocal(o), ld = v->dirToLocal(d);
      if (rayBox(lo, ld, {b.min.x * kTickM, b.min.y * kTickM, b.min.z * kTickM}, {b.max.x * kTickM, b.max.y * kTickM, b.max.z * kTickM}, ts) &&
          ts <= maxM && (!hit || ts < t)) {
        hit = true;
        t = ts;
        id = s.id;
      }
      continue;
    }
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
  // What comes out is as fresh as the food that went in (cooking spoiled meat gives spoiled cooked meat).
  float freshSum = 0;
  int freshCount = 0;
  for (const Amount& a : p.inputs) {
    float f = 1;
    player_.inv.remove(a.item, a.count * batches, &f);
    if (rules_.item(a.item).perishable()) {
      freshSum += f * float(a.count * batches);
      freshCount += a.count * batches;
    }
  }
  std::string broke;
  for (const std::string& kind : p.tools) {
    const int slot = player_.inv.bestTool(kind);
    if (slot >= 0 && player_.inv.wear(slot, wearAmount() * float(batches))) broke = "Your " + kind + " broke! ";
  }
  Job j;
  j.process = pi;
  j.batches = batches;
  if (freshCount > 0) j.fresh = freshSum / float(freshCount);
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
    const float f = rules_.item(a.item).perishable() ? j.fresh : 1.0f;
    const int over = player_.inv.add(a.item, a.count * j.batches, -1, f);
    if (over > 0) player_.handOutput.add(a.item, over, f);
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
  // Stale food is worth less, and spoiled food much less, and may make you ill (cooked, less likely).
  const FreshStage stage = d.perishable() ? freshStage(s.fresh) : FreshStage::Fresh;
  const float q = freshValue(stage);
  const DietState before = dietState(n);
  n.hunger = std::min(100.0f, n.hunger + d.food.hunger * v * q);
  n.thirst = std::clamp(n.thirst + d.food.thirst, 0.0f, 100.0f);  // salty food makes you thirsty
  for (int i = 0; i < kNutrients; ++i)
    n.diet[std::size_t(i)] = std::min(100.0f, n.diet[std::size_t(i)] + d.food.nutrients[std::size_t(i)] * v * q);
  // Bad food makes you ill, but never kills you outright.
  n.health = d.food.health < 0 ? std::max(1.0f, n.health + d.food.health) : std::min(100.0f, n.health + d.food.health * v * q);
  if (d.food.nourishes() || d.food.hunger > 0) addMeal(player_.fatigue, d.id, d.food.hunger, info_.difficulty);
  bool poisoned = false;
  if (stage == FreshStage::Spoiled && spoilageScale(info_.spoilage) > 0) {
    const float chance = kPoisonChance * (d.cooked ? 0.5f : 1.0f);
    if (pb::noise::unit(rollSeed(0xF00D5, rolls_++)) < chance) {
      poisoned = true;
      const float secs = kSickMinSeconds + float(pb::noise::unit(rollSeed(0x51C4, rolls_++))) * (kSickMaxSeconds - kSickMinSeconds);
      player_.sick = std::max(player_.sick, secs);
      player_.retch = std::min(player_.retch > 0 ? player_.retch : 20.0f, 20.0f);
    }
  }
  // Drink: it warms you and goes to your head; past the top you're sick with it.
  std::string drunk;
  if (d.food.strength > 0) {
    const float before = player_.tipsy;
    player_.tipsy = std::min(100.0f, player_.tipsy + d.food.strength * q);
    if (player_.tipsy >= 99.5f) {
      player_.tipsy = kDrunk;
      player_.sick = std::max(player_.sick, 60.0f);
      player_.retch = std::min(player_.retch > 0 ? player_.retch : 8.0f, 8.0f);
      drunk = ". That was one too many: you're sick with it";
    } else if (player_.tipsy >= kDrunk && before < kDrunk) {
      drunk = ". You're drunk: the ground sways and your hands are slow";
    } else if (player_.tipsy >= kTipsyLow && before < kTipsyLow) {
      drunk = ". It goes to your head: you're tipsy";
    } else {
      drunk = ". It warms you";
    }
  }
  const ItemIndex ret = d.returns;
  const std::string name = lowerName(d.name);
  const bool ill = d.food.health < 0;
  if (--s.count <= 0) s = {};
  if (ret != kNoItem && player_.inv.add(ret, 1) > 0) player_.handOutput.items[ret] += 1;
  std::string msg = (d.food.strength <= 0 && (d.food.hunger > 0 || d.food.nourishes() || d.melts()) ? "Ate " : "Drank ");
  if (stage == FreshStage::Stale) msg += "stale ";
  else if (stage == FreshStage::Spoiled) msg += "spoiled ";
  msg += name;
  if (stage != FreshStage::Fresh) msg += " (" + std::to_string(int(std::lround(q * 100))) + "% of its worth)";
  if (v <= 0.45f) msg += ". You're sick of " + name + ": it barely fills you. Eat something else for a while";
  else if (v < 0.99f) msg += " (" + std::to_string(int(std::lround(v * 100))) + "%: you've had a lot of it lately)";
  if (poisoned) msg += ". Your stomach turns: food poisoning";
  else if (ill) msg += ". You feel queasy";
  msg += drunk;
  if (d.food.thirst < 0) msg += ". It's salty: you're thirstier";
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
        if (terrain_.openWater(c.x + dx, c.y + dy, c.z + dz)) {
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
  return Result::no(frozenNearby() ? "The water is frozen: cut a hole in the ice" : "No water nearby");
}

bool SurvivalWorld::frozenNearby() const {
  const CellPos c = cellAt(player_.pos);
  for (std::int64_t dx = -3; dx <= 3; ++dx)
    for (std::int64_t dz = -3; dz <= 3; ++dz)
      if (terrain_.frozenOver(c.x + dx, c.z + dz) && terrain_.cell(c.x + dx, world::kIceY, c.z + dz) == world::Mat::Ice)
        return true;
  return false;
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
      for (std::int64_t dz = -3; dz <= 3 && !water; ++dz) water = terrain_.openWater(c.x + dx, c.y + dy, c.z + dz);
  if (!water) return Result::no(frozenNearby() ? "The water is frozen: cut a hole in the ice" : "No water nearby");
  if (--s.count <= 0) s = {};
  if (player_.inv.add(full, 1) > 0) player_.handOutput.items[full] += 1;
  return Result::yes("Filled a pot");
}

// ---- Food and storage -------------------------------------------------------------------------------------------------

void Tray::add(ItemIndex item, int count, float f) {
  if (item == kNoItem || count <= 0) return;
  int& n = items[item];
  const float old = freshOf(item);
  const float now = (old * float(n) + std::clamp(f, 0.0f, 1.0f) * float(count)) / float(n + count);
  n += count;
  if (now < 1) fresh[item] = now;
  else fresh.erase(item);
}

float Tray::freshOf(ItemIndex item) const {
  const auto it = fresh.find(item);
  return it == fresh.end() ? 1.0f : it->second;
}

Keeping SurvivalWorld::packKeeping() const {
  return {airTemperature(player_.pos), spoilageScale(info_.spoilage), 1};
}

Keeping SurvivalWorld::keeping(const Station& s) const {
  const StationDef& d = rules_.station(s.def);
  Keeping k{storageTemperature(s), spoilageScale(info_.spoilage), d.dryKeep, d.insulation};
  k.iced = d.insulation > 0 && meltingPieces(s.items, rules_) > 0;
  return k;
}

float SurvivalWorld::storageTemperature(const Station& s) const {
  return storageTemperatureAt(s, time_, burial(s), underSky(s));
}

float SurvivalWorld::storageTemperatureAt(const Station& s, double t, float b, bool sky) const {
  const DVec3 c = stationCenter(s);
  float air = airTemperatureAt(c, t);
  if (sky) air += kSunWarmC * std::max(0.0f, float(skyAt(t, daySeconds(), info_.seasonDays).sun.y));
  return b <= 0 ? air : air + b * (groundTemperatureAt(c, t) - air);
}

bool SurvivalWorld::underSky(const Station& s) const {
  CellPos lo, hi;
  stationBox(s.def, s.cell, s.rot, lo, hi);
  const std::int64_t x = lo.x + (hi.x - lo.x) / 2, z = lo.z + (hi.z - lo.z) / 2;
  const int scan = int(24.0 / kPlateM);
  if (s.vessel) {
    // Aboard: only the vessel's own deck or awning over it (a boat under a bridge is gone again soon).
    const Vessel* v = vessel(s.vessel);
    const TickBox above{{x * kTicksPerStud, hi.y * kTicksPerPlate, z * kTicksPerStud},
                        {(x + 1) * kTicksPerStud, (hi.y + scan) * kTicksPerPlate, (z + 1) * kTicksPerStud}};
    return !v || !v->scene().solidIn(above);
  }
  for (int k = 0; k < scan; ++k)
    if (terrain_.solid(x, hi.y + k, z)) return false;
  const TickBox above{{x * kTicksPerStud, hi.y * kTicksPerPlate, z * kTicksPerStud},
                      {(x + 1) * kTicksPerStud, (hi.y + scan) * kTicksPerPlate, (z + 1) * kTicksPerStud}};
  return !scene_.solidIn(above);
}

float SurvivalWorld::burial(const Station& s) const {
  if (s.vessel) return 0;  // afloat: never a cellar
  CellPos lo, hi;
  stationBox(s.def, s.cell, s.rot, lo, hi);
  const std::int64_t x = lo.x + (hi.x - lo.x) / 2, z = lo.z + (hi.z - lo.z) / 2;
  // How far its middle is below the ground as it was made (a hill counts: a tunnel into one is a cellar).
  const double middle = (double(lo.y) + double(hi.y)) * 0.5 * kPlateM;
  const double depth = double(terrain_.column(x, z).height) * kPlateM - middle;
  if (depth <= 0) return 0;
  // Earth or bricks straight over it, up to a few metres: a cellar room's air doesn't count, its roof does.
  const int need = int(std::ceil(kCellarCoverM / kPlateM));
  const int scan = int(6.0 / kPlateM);
  int solid = 0;
  for (int k = 0; k < scan && solid < need; ++k) {
    const std::int64_t y = hi.y + k;
    if (terrain_.solid(x, y, z) || scene_.solidIn(cellTicks({x, y, z}))) ++solid;
  }
  const float cover = float(solid) / float(need);
  return float(std::clamp(depth / kCellarDepthM, 0.0, 1.0)) * (0.5f + 0.5f * std::min(1.0f, cover));
}

const std::vector<ItemStack>* SurvivalWorld::contents(std::uint32_t id) const {
  const Station* s = station(id);
  return s && rules_.station(s->def).container() ? &s->items : nullptr;
}

void SurvivalWorld::spoilTray(Tray& t, const Keeping& k, double days) {
  std::vector<std::pair<ItemIndex, int>> rotted;
  int pieces = 0;
  for (auto& [item, n] : t.items)
    if (rules_.item(item).melts()) pieces += n;
  for (auto& [item, n] : t.items) {
    const ItemDef& d = rules_.item(item);
    if (!d.wastes()) continue;
    const float f = t.freshOf(item) - (d.melts() ? meltLoss(d, k, days, pieces) : freshLoss(d, k, days));
    if (f > 0) {
      t.fresh[item] = f;
    } else {
      rotted.push_back({item, n});
    }
  }
  for (auto& [item, n] : rotted) {
    t.items.erase(item);
    t.fresh.erase(item);
    if (const ItemIndex r = rules_.item(item).rotsTo; r != kNoItem) t.add(r, n);  // (melted: gone)
  }
}

void SurvivalWorld::catchUp(std::uint32_t id) {
  if (Station* s = stationMut(id)) catchUp(*s);
}

void SurvivalWorld::catchUp(Station& s) {
  const double from = s.updated;
  s.updated = time_;
  const float scale = spoilageScale(info_.spoilage);
  if (time_ <= from || scale <= 0) return;
  bool food = false;
  for (const ItemStack& it : s.items) food |= !it.empty() && rules_.item(it.item).wastes();
  for (auto& [item, n] : s.output.items) food |= rules_.item(item).wastes();
  if (!food) return;
  // A step at a time through the day and the seasons (a long gap, when the world was asleep, still sees winter).
  const StationDef& d = rules_.station(s.def);
  const float b = burial(s);
  const bool sky = underSky(s);
  const double step = daySeconds() / 8;
  for (double t = from; t < time_;) {
    const double dt = std::min(step, time_ - t);
    Keeping k{storageTemperatureAt(s, t + dt * 0.5, b, sky), scale, d.dryKeep, d.insulation};
    const double days = dt / daySeconds();
    spoilStacks(s.items, rules_, k, days);
    k.dryKeep = 1;
    k.insulation = 0;
    spoilTray(s.output, k, days);
    t += dt;
  }
}

void SurvivalWorld::spoil(float dt) {
  packSpoil_ += dt;
  if (packSpoil_ >= 1) {
    const double days = double(packSpoil_) / daySeconds();
    packSpoil_ = 0;
    if (spoilageScale(info_.spoilage) > 0) {
      const Keeping k = packKeeping();
      int melted = 0;
      const int rotted = spoilStacks(player_.inv.slots, rules_, k, days, &melted);
      spoilTray(player_.handOutput, k, days);
      if (rotted > 0) notices_.push_back({0, "Food in your pack has rotted", true});
      if (melted > 0) notices_.push_back({0, "The ice in your pack has melted", true});
    }
  }
  containerSpoil_ += dt;
  if (containerSpoil_ >= kCatchUpSeconds) {
    containerSpoil_ = 0;
    for (Station& s : stations_) catchUp(s);
  }
}

Result SurvivalWorld::store(std::uint32_t id, int slot, int count) {
  if (player_.dead) return Result::no("");
  Station* s = stationMut(id);
  if (!s || !rules_.station(s->def).container()) return Result::no("Nothing to put things in");
  if (!inReach(stationCenter(*s))) return Result::no("Too far away");
  if (slot < 0 || slot >= Inventory::kSlots) return Result::no("");
  ItemStack& st = player_.inv.slots[std::size_t(slot)];
  if (st.empty()) return Result::no("");
  catchUp(*s);
  const int n = count <= 0 ? st.count : std::min(count, st.count);
  const int moved = n - addToStacks(s->items, &rules_, st.item, n, st.durability, st.fresh);
  if (moved <= 0) return Result::no("It's full");
  const std::string name = rules_.item(st.item).name;
  st.count -= moved;
  if (st.count <= 0) st = {};
  return Result::yes("Put away " + std::to_string(moved) + " " + lowerName(name));
}

Result SurvivalWorld::retrieve(std::uint32_t id, int slot, int count) {
  if (player_.dead) return Result::no("");
  Station* s = stationMut(id);
  if (!s || !rules_.station(s->def).container()) return Result::no("Nothing there");
  if (!inReach(stationCenter(*s))) return Result::no("Too far away");
  if (slot < 0 || slot >= int(s->items.size())) return Result::no("");
  catchUp(*s);
  ItemStack& st = s->items[std::size_t(slot)];
  if (st.empty()) return Result::no("");
  const int n = count <= 0 ? st.count : std::min(count, st.count);
  const int moved = n - player_.inv.add(st.item, n, st.durability, st.fresh);
  if (moved <= 0) return Result::no("Your pack is full");
  const std::string name = rules_.item(st.item).name;
  st.count -= moved;
  if (st.count <= 0) st = {};
  return Result::yes("Took " + std::to_string(moved) + " " + lowerName(name));
}

Result SurvivalWorld::storeAll(std::uint32_t id, bool foodOnly) {
  if (player_.dead) return Result::no("");
  Station* s = stationMut(id);
  if (!s || !rules_.station(s->def).container()) return Result::no("Nothing to put things in");
  if (!inReach(stationCenter(*s))) return Result::no("Too far away");
  catchUp(*s);
  // Food from anywhere in the pack; everything else only from below the hotbar, so tools stay in hand.
  int moved = 0;
  bool full = false;
  for (int i = 0; i < Inventory::kSlots; ++i) {
    ItemStack& st = player_.inv.slots[std::size_t(i)];
    if (st.empty()) continue;
    const bool food = rules_.item(st.item).wastes();  // food, and ice for an icebox
    if (foodOnly ? !food : (i < Inventory::kHotbar && !food)) continue;
    const int n = st.count - addToStacks(s->items, &rules_, st.item, st.count, st.durability, st.fresh);
    full |= n < st.count;
    moved += n;
    st.count -= n;
    if (st.count <= 0) st = {};
  }
  if (moved == 0) return Result::no(full ? "It's full" : foodOnly ? "You have no food that spoils" : "Nothing to put away");
  return Result::yes("Put away " + std::to_string(moved) + (full ? "; it's full" : ""));
}

Result SurvivalWorld::takeAll(std::uint32_t id) {
  if (player_.dead) return Result::no("");
  Station* s = stationMut(id);
  if (!s || !rules_.station(s->def).container()) return Result::no("Nothing there");
  if (!inReach(stationCenter(*s))) return Result::no("Too far away");
  catchUp(*s);
  int moved = 0;
  bool left = false;
  for (ItemStack& st : s->items) {
    if (st.empty()) continue;
    const int n = st.count - player_.inv.add(st.item, st.count, st.durability, st.fresh);
    moved += n;
    st.count -= n;
    if (st.count <= 0) st = {};
    else left = true;
  }
  if (moved == 0) return Result::no(left ? "Your pack is full" : "It's empty");
  return Result::yes("Took " + std::to_string(moved) + (left ? "; your pack is full" : ""));
}

Result SurvivalWorld::moveInContainer(std::uint32_t id, int from, int to) {
  Station* s = stationMut(id);
  if (!s || !rules_.station(s->def).container()) return Result::no("Nothing there");
  if (from < 0 || to < 0 || from >= int(s->items.size()) || to >= int(s->items.size())) return Result::no("");
  moveStack(s->items[std::size_t(from)], s->items[std::size_t(to)], &rules_);
  return Result::yes();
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

bool SurvivalWorld::WorldHabitat::findPerch(DVec3 near, double radius, DVec3& at) const {
  // The top of the nearest tall tree, or the roof of a build if one stands nearer.
  const double chunkM = world::kChunkCells * kCellM;
  double best = radius;
  bool found = false;
  for (std::int64_t cx = std::int64_t(std::floor((near.x - radius) / chunkM)); cx <= std::int64_t(std::floor((near.x + radius) / chunkM)); ++cx)
    for (std::int64_t cz = std::int64_t(std::floor((near.z - radius) / chunkM)); cz <= std::int64_t(std::floor((near.z + radius) / chunkM)); ++cz)
      for (const Feature& f : features(cx, cz)) {
        const FeatureDef& d = w_.features_.def(f.def);
        if (d.id.rfind("tree_", 0) != 0 && d.id.rfind("apple_", 0) != 0 && d.id != "peach_tree" && d.id != "orange_tree") continue;
        if (d.height * f.scale < 2.5f) continue;
        const double dd = std::hypot(f.x - near.x, f.z - near.z);
        if (dd < best) {
          best = dd;
          at = {f.x, f.y + double(d.height) * f.scale * 0.88, f.z};
          found = true;
        }
      }
  // Rooftops: a few spots probed for the highest built thing well above the ground.
  if (w_.scene_.partCount() > 0) {
    std::uint64_t h = pb::noise::mix64(std::uint64_t(std::llround(near.x * 7 + near.z * 13)));
    for (int t = 0; t < 6; ++t) {
      h = pb::noise::mix64(h);
      const double a = pb::noise::unit(h) * 6.2831853, r = pb::noise::unit(pb::noise::mix64(h ^ 0x55)) * radius;
      const double x = near.x + std::sin(a) * r, z = near.z + std::cos(a) * r;
      const double ground = groundY(x, z);
      const TickBox box{{std::int64_t(std::floor((x - 0.3) / kTickM)), std::int64_t(std::floor((ground + 1.8) / kTickM)), std::int64_t(std::floor((z - 0.3) / kTickM))},
                        {std::int64_t(std::ceil((x + 0.3) / kTickM)), std::int64_t(std::ceil((ground + 40) / kTickM)), std::int64_t(std::ceil((z + 0.3) / kTickM))}};
      std::int64_t top = 0;
      if (!w_.scene_.solidIn(box, &top)) continue;
      const double dd = std::hypot(x - near.x, z - near.z);
      if (dd < best) {
        best = dd;
        at = {x, double(top) * kTickM, z};
        found = true;
      }
    }
  }
  return found;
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
  if (player_.blocking) return Result::no("Lower your shield to strike");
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
  float base = w.damage;
  if (player_.needs.stamina < 5) base *= 0.6f;  // tired
  base *= dietState(player_.needs).strike;      // short of protein
  float dmg = base;
  // A sleeping or resting animal doesn't see it coming.
  if (c.mode == life::Mode::Sleep || c.mode == life::Mode::Rest) dmg *= 2;
  // A spear set against a charge: it runs onto the point.
  const bool charging = c.mode == life::Mode::Chase && c.target == life::kPlayer && c.speed > 2;
  if (charging) dmg *= w.charge;
  std::uint32_t got = 0;
  double t = 0;
  life_->raycast(eye, dir, w.reach, false, got, t);
  const DVec3 point{eye.x + dir.x * t, eye.y + dir.y * t, eye.z + dir.z * t};
  const life::Clock clock = this->clock();
  life_->hit(id, dmg, w.type, point, dir, clock);
  if (w.stagger > 0) life_->stagger(id, w.stagger);  // no-op if it died
  // A sweeping blade catches others in the arc in front of you.
  if (w.sweep > 0) {
    const double fl = std::hypot(dir.x, dir.z);
    std::vector<std::uint32_t> caught;
    for (const life::Creature& o : life_->creatures()) {
      if (o.id == id || !o.alive() || o.tame || o.mode == life::Mode::Burrowed || fl < 1e-6) continue;
      const DVec3 oc = life_->center(o);
      const double dx = oc.x - eye.x, dz = oc.z - eye.z, d = std::hypot(dx, dz);
      const double reach = w.reach + life_->species().def(o.species).length * o.scale * 0.5;
      if (d > reach || d < 1e-6 || std::abs(oc.y - eye.y) > 2.5) continue;
      if ((dx * dir.x + dz * dir.z) / (d * fl) < 0.5) continue;  // within 60 degrees either side
      caught.push_back(o.id);
    }
    for (std::uint32_t o : caught) life_->hit(o, base * w.sweep, w.type, life_->center(*life_->find(o)), dir, clock);
  }
  player_.swing = w.swing;
  player_.needs.stamina = std::max(0.0f, player_.needs.stamina - w.stamina);
  r.message = charging && w.charge > 1.01f ? "It ran onto your " + (hand.empty() ? std::string("fist") : rules_.item(hand.item).tool.kind) + ". " : "";
  if (!hand.empty() && rules_.item(hand.item).isTool) {
    const std::string kind = rules_.item(hand.item).tool.kind;
    if (player_.inv.wear(slot, wearAmount())) r.message = "Your " + kind + " broke! ";
  }
  for (life::HitEvent& h : life_->takeHits()) {
    if (h.killed && h.attacker == life::kPlayer)
      if (const life::Creature* v = life_->find(h.victim)) {
        r.message += (h.victim == id ? "" : " ") + std::string("You killed the ") +
                     lowerName(h.victim == id ? sd.name : life_->species().def(v->species).name) + ".";
        if (const std::string up = gainSkill(Skill::Survival, 8); !up.empty()) r.message += " " + up;
      }
    hits_.push_back(h);
  }
  return r;
}

// ---- Ranged weapons ------------------------------------------------------------------------------------------------

int SurvivalWorld::ammoSlot() const {
  const ItemStack& hand = player_.inv.slots[std::size_t(player_.hotbar)];
  if (hand.empty()) return -1;
  const WeaponStats w = rules_.weapon(hand.item);
  if (!w.ranged) return -1;
  // Something thrown (javelins) throws the stack in your hand first.
  if (rules_.item(hand.item).isAmmo && rules_.item(hand.item).ammo.kind == w.ammo) return player_.hotbar;
  int best = -1;
  float bestDamage = -1;
  for (int i = 0; i < Inventory::kSlots; ++i) {
    const ItemStack& s = player_.inv.slots[std::size_t(i)];
    if (s.empty()) continue;
    const ItemDef& d = rules_.item(s.item);
    if (d.isAmmo && d.ammo.kind == w.ammo && d.ammo.damage > bestDamage) {
      best = i;
      bestDamage = d.ammo.damage;
    }
  }
  return best;
}

Result SurvivalWorld::canDraw() const {
  if (player_.dead) return Result::no("");
  const ItemStack& hand = player_.inv.slots[std::size_t(player_.hotbar)];
  if (hand.empty()) return Result::no("");
  const WeaponStats w = rules_.weapon(hand.item);
  if (!w.ranged) return Result::no("");
  if (ammoSlot() < 0) return Result::no(w.ammo == "arrow" ? "No arrows" : w.ammo == "shot" ? "No stones to sling" : "Nothing to shoot");
  if (player_.swing > 0 && player_.draw < 0) return Result::no("");
  if (player_.blocking) return Result::no("Lower your shield to shoot");
  return Result::yes("");
}

Result SurvivalWorld::drawWeapon(float dt) {
  const Result r = canDraw();
  if (!r.ok) {
    player_.draw = -1;
    return r;
  }
  const WeaponStats w = rules_.weapon(player_.inv.slots[std::size_t(player_.hotbar)].item);
  // Tired arms draw slower.
  const float rate = (player_.needs.stamina < 5 ? 0.6f : dietState(player_.needs).work) * tipsyWork(player_.tipsy);
  player_.draw = std::min(std::max(0.0f, player_.draw) + dt * rate, w.draw * 4);
  return r;
}

float SurvivalWorld::drawFraction() const {
  if (player_.draw < 0) return 0;
  const ItemStack& hand = player_.inv.slots[std::size_t(player_.hotbar)];
  if (hand.empty()) return 0;
  const WeaponStats w = rules_.weapon(hand.item);
  return w.ranged ? std::clamp(player_.draw / w.draw, 0.0f, 1.0f) : 0.0f;
}

Result SurvivalWorld::loose(DVec3 eye, DVec3 dir) {
  const float f = drawFraction();
  if (player_.draw < 0) return Result::no("");
  const Result can = canDraw();
  player_.draw = -1;
  if (!can.ok) return can;
  if (f < 0.2f) return Result::no("Draw it back further: hold the button");
  const int slot = player_.hotbar;
  const WeaponStats w = rules_.weapon(player_.inv.slots[std::size_t(slot)].item);
  const int as = ammoSlot();
  ItemStack& a = player_.inv.slots[std::size_t(as)];
  const AmmoInfo& ai = rules_.item(a.item).ammo;
  Projectile p;
  p.id = nextProjectile_++;
  p.ammo = a.item;
  p.type = ai.type;
  p.stagger = ai.stagger * f;
  float dmg = ai.damage * w.power * (0.25f + 0.75f * f);
  if (player_.needs.stamina < 5) dmg *= 0.6f;
  dmg *= dietState(player_.needs).strike;
  p.damage = dmg;
  const double len = std::sqrt(dir.x * dir.x + dir.y * dir.y + dir.z * dir.z);
  const DVec3 d = len > 1e-9 ? DVec3{dir.x / len, dir.y / len, dir.z / len} : DVec3{0, 0, 1};
  const double speed = w.launch * (0.4 + 0.6 * f);
  p.pos = {eye.x + d.x * 0.4, eye.y + d.y * 0.4, eye.z + d.z * 0.4};
  p.vel = {d.x * speed, d.y * speed, d.z * speed};
  projectiles_.push_back(p);
  if (--a.count <= 0) a = {};
  player_.swing = 0.25f;
  player_.needs.stamina = std::max(0.0f, player_.needs.stamina - w.stamina);
  Result r = Result::yes("");
  // Thrown weapons are their own ammo: nothing in hand to wear (and it may be gone, if that was the last one).
  if (as == slot || player_.inv.slots[std::size_t(slot)].empty() || rules_.item(player_.inv.slots[std::size_t(slot)].item).isAmmo)
    return r;
  const std::string kind = rules_.item(player_.inv.slots[std::size_t(slot)].item).tool.kind;
  if (player_.inv.wear(slot, wearAmount())) r.message = "Your " + kind + " broke!";
  return r;
}

std::uint32_t SurvivalWorld::raycastProjectile(DVec3 o, DVec3 d, double maxT, double& tOut) const {
  std::uint32_t best = 0;
  double bt = maxT;
  for (const Projectile& p : projectiles_) {
    if (!p.landed || !p.keep) continue;
    // A sphere around the visible part: an arrow stands up out of the ground, back along its flight.
    const double vl = std::sqrt(p.vel.x * p.vel.x + p.vel.y * p.vel.y + p.vel.z * p.vel.z);
    const bool longOne = rules_.item(p.ammo).ammo.kind != "shot";
    const double back = longOne && vl > 1e-6 ? 0.45 : 0.0, rad = longOne ? 0.4 : 0.25;
    const DVec3 c{p.pos.x - p.vel.x / std::max(vl, 1e-6) * back, p.pos.y - p.vel.y / std::max(vl, 1e-6) * back + 0.05,
                  p.pos.z - p.vel.z / std::max(vl, 1e-6) * back};
    const DVec3 oc{c.x - o.x, c.y - o.y, c.z - o.z};
    const double along = oc.x * d.x + oc.y * d.y + oc.z * d.z;
    if (along < 0 || along > bt + rad) continue;
    const double dd = oc.x * oc.x + oc.y * oc.y + oc.z * oc.z - along * along;
    if (dd > rad * rad) continue;
    const double t = std::max(0.0, along - std::sqrt(rad * rad - dd));
    if (t < bt) {
      bt = t;
      best = p.id;
    }
  }
  tOut = bt;
  return best;
}

Result SurvivalWorld::pickUp(std::uint32_t id) {
  if (player_.dead) return Result::no("");
  for (std::size_t i = 0; i < projectiles_.size(); ++i) {
    Projectile& p = projectiles_[i];
    if (p.id != id || !p.landed || !p.keep) continue;
    if (!inReach(p.pos)) return Result::no("Too far away");
    if (player_.inv.add(p.ammo, 1) > 0) return Result::no("Your pack is full");
    const std::string name = lowerName(rules_.item(p.ammo).name);
    projectiles_.erase(projectiles_.begin() + std::ptrdiff_t(i));
    return Result::yes("Picked up a " + name);
  }
  return Result::no("");
}

int SurvivalWorld::lodgedIn(std::uint32_t creature) const {
  const auto it = lodged_.find(creature);
  int n = 0;
  if (it != lodged_.end())
    for (const auto& [item, k] : it->second) n += k;
  return n;
}

void SurvivalWorld::updateProjectiles(float dt) {
  // Forget what was lodged in animals that are gone.
  if (life_ && !lodged_.empty())
    for (auto it = lodged_.begin(); it != lodged_.end();) it = life_->find(it->first) ? std::next(it) : lodged_.erase(it);
  const life::Clock clock = this->clock();
  for (std::size_t i = 0; i < projectiles_.size();) {
    Projectile& p = projectiles_[i];
    p.age += dt;
    if (p.landed) {
      bool gone = p.age > (p.keep ? kLandedSeconds : 2.0f);
      // Walk over a whole one to pick it up.
      if (!gone && p.keep && !player_.dead) {
        const double dx = p.pos.x - player_.pos.x, dz = p.pos.z - player_.pos.z, dy = p.pos.y - player_.pos.y;
        if (dx * dx + dz * dz < kPickupRange * kPickupRange && dy > -1.0 && dy < 2.5 && player_.inv.add(p.ammo, 1) == 0)
          gone = true;
      }
      if (gone) projectiles_.erase(projectiles_.begin() + std::ptrdiff_t(i));
      else ++i;
      continue;
    }
    const ItemDef& ad = rules_.item(p.ammo);
    auto land = [&](DVec3 at) {
      p.landed = true;
      p.age = 0;
      p.pos = at;
      p.keep = pb::noise::unit(rollSeed(0xA770, rolls_++)) < ad.ammo.recover;
    };
    // Move in short steps, checking animals, the ground and built parts along each.
    const double speed = std::sqrt(p.vel.x * p.vel.x + p.vel.y * p.vel.y + p.vel.z * p.vel.z);
    const int steps = std::max(1, int(std::ceil(speed * dt / 0.5)));
    const float h = dt / float(steps);
    for (int s = 0; s < steps && !p.landed; ++s) {
      const DVec3 next{p.pos.x + p.vel.x * h, p.pos.y + p.vel.y * h, p.pos.z + p.vel.z * h};
      const DVec3 seg{next.x - p.pos.x, next.y - p.pos.y, next.z - p.pos.z};
      const double len = std::sqrt(seg.x * seg.x + seg.y * seg.y + seg.z * seg.z);
      if (len < 1e-9) break;
      const DVec3 dn{seg.x / len, seg.y / len, seg.z / len};
      double best = len + 1;
      // The ground: march in small steps.
      for (double t = 0; t <= len; t += 0.08) {
        const DVec3 q{p.pos.x + dn.x * t, p.pos.y + dn.y * t, p.pos.z + dn.z * t};
        const CellPos c = cellAt(q);
        if (terrain_.solid(c.x, c.y, c.z)) {
          best = t;
          break;
        }
      }
      RayHit rh;
      if (scene_.partCount() > 0 && scene_.raycast({p.pos.x / kTickM, p.pos.y / kTickM, p.pos.z / kTickM}, dn, rh, {}, best / kTickM) &&
          rh.part != kGround && rh.t * kTickM < best)
        best = rh.t * kTickM;
      std::uint32_t cid = 0;
      double ct = 0;
      const bool hitAnimal = life_ && life_->raycast(p.pos, dn, std::min(best, len), false, cid, ct);
      if (hitAnimal) {
        const DVec3 at{p.pos.x + dn.x * ct, p.pos.y + dn.y * ct, p.pos.z + dn.z * ct};
        const life::Creature* c = life_->find(cid);
        if (c && !c->tame) {
          float dmg = p.damage;
          if (c->mode == life::Mode::Sleep || c->mode == life::Mode::Rest) dmg *= 2;  // never saw it coming
          const std::string name = lowerName(life_->species().def(c->species).name);
          life_->hit(cid, dmg, p.type, at, dn, clock);
          if (p.stagger > 0) life_->stagger(cid, p.stagger);
          for (life::HitEvent& e : life_->takeHits()) {
            if (e.killed && e.victim == cid) {
              notices_.push_back({cid, "You killed the " + name + ".", true});
              if (const std::string up = gainSkill(Skill::Survival, 8); !up.empty()) notices_.push_back({cid, up, true});
            }
            hits_.push_back(e);
          }
        }
        if (c && !c->tame) {
          // Whole ones stay in the animal, to be had back when it's butchered; broken ones are gone.
          if (pb::noise::unit(rollSeed(0xA770, rolls_++)) < ad.ammo.recover) lodged_[cid][p.ammo] += 1;
          p.landed = true;
          p.keep = false;
          p.age = kLandedSeconds;  // gone at once
          break;
        }
        // Your own animal: it bounces off and falls.
        const CellPos cc = cellAt(at);
        land({at.x, std::min(at.y, double(terrain_.surfaceY(cc.x, cc.z)) * kPlateM + 0.05), at.z});
        break;
      }
      if (best <= len) {
        land({p.pos.x + dn.x * std::max(0.0, best - 0.05), p.pos.y + dn.y * std::max(0.0, best - 0.05),
              p.pos.z + dn.z * std::max(0.0, best - 0.05)});
        break;
      }
      p.pos = next;
      p.vel.y -= kGravity * h;
    }
    if (!p.landed && (p.age > 12 || p.pos.y < -64)) projectiles_.erase(projectiles_.begin() + std::ptrdiff_t(i));
    else ++i;
  }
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
  if (auto it = lodged_.find(id); it != lodged_.end()) {
    for (auto& [item, n] : it->second) {
      const int over = player_.inv.add(item, n);
      if (over > 0) player_.handOutput.items[item] += over;
      if (!got.empty()) got += ", ";
      got += std::to_string(n) + " " + rules_.item(item).name + " back";
    }
    lodged_.erase(it);
  }
  player_.needs.stamina = std::max(0.0f, player_.needs.stamina - 4.0f);
  life_->remove(id);
  r.message += got.empty() ? "Nothing useful" : "+ " + got;
  if (const std::string up = gainSkill(Skill::Survival, 6); !up.empty()) r.message += ". " + up;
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
  const life::FeedResult f = life_->feed(id, foodId, o, clock(), 1.0f - kHusbandryFeeds * skillFraction(Skill::Husbandry));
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
  if (const std::string up = gainSkill(Skill::Husbandry, f.what == life::Feed::Tamed ? 15.0f : 3.0f); !up.empty()) r.message += " " + up;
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

Result SurvivalWorld::collectEggs(std::uint32_t id) {
  if (!isPet(id)) return Result::no("");
  const life::Creature& c = *life_->find(id);
  const life::SpeciesDef& sd = life_->species().def(c.species);
  if (sd.lays.empty()) return Result::no(c.name + " doesn't lay");
  if (c.eggs <= 0) return Result::no(c.name + " hasn't laid since you last looked");
  const ItemIndex item = rules_.findItem(sd.lays);
  if (item == kNoItem) return Result::no("");
  const int n = life_->takeEggs(id);
  const int over = player_.inv.add(item, n);
  if (over > 0) player_.handOutput.items[item] += over;
  return Result::yes("+ " + std::to_string(n) + " " + rules_.item(item).name + (n == 1 ? "" : "s") + " from " + c.name);
}

// The pet you aim at, close enough to handle; the message names it.
static bool nearPet(const Player& p, const life::Ecosystem& life, const life::Creature& c) {
  const DVec3 m = life.center(c);
  return std::hypot(m.x - p.pos.x, m.z - p.pos.z) <= SurvivalWorld::kFeedReach && std::abs(m.y - p.pos.y) <= 2.5;
}

Result SurvivalWorld::canMilk(std::uint32_t id) const {
  if (player_.dead || !life_) return Result::no("");
  const life::Creature* c = life_->find(id);
  if (!c || !c->alive()) return Result::no("");
  const ItemStack& hand = player_.inv.slots[std::size_t(player_.hotbar)];
  if (hand.empty() || rules_.item(hand.item).id != "pb:bucket") return Result::no("");
  const life::SpeciesDef& sd = life_->species().def(c->species);
  if (sd.milk.item.empty()) return Result::no("");
  if (!c->tame) return Result::no("Only one of your own animals lets you milk her");
  if (!c->female) return Result::no(c->name + " is a male: no milk there");
  if (c->young) return Result::no(c->name + " is too young to give milk");
  if (!nearPet(player_, *life_, *c)) return Result::no("Come closer to milk " + c->name);
  if (!life::Ecosystem::canMilk(*c, sd, clock())) {
    const double next = c->milked + double(sd.milk.days) * daySeconds() - time_;
    const int hours = std::max(1, int(std::ceil(next / daySeconds() * 24.0)));
    return Result::no(c->name + " has been milked: in " + std::to_string(hours) + (hours == 1 ? " hour" : " hours"));
  }
  return Result::yes("Milk " + c->name);
}

Result SurvivalWorld::milk(std::uint32_t id) {
  Result r = canMilk(id);
  if (!r.ok) return r;
  const life::Creature& c = *life_->find(id);
  const life::SpeciesDef& sd = life_->species().def(c.species);
  const ItemIndex item = rules_.findItem(sd.milk.item);
  if (item == kNoItem) return Result::no("");
  const int base = life_->milk(id, clock());
  if (base <= 0) return Result::no("");
  const int n = base + int(std::floor(float(base) * kHusbandryYield * skillFraction(Skill::Husbandry) + 1e-4f));
  const int over = player_.inv.add(item, n);
  if (over > 0) player_.handOutput.items[item] += over;
  r = Result::yes("+ " + std::to_string(n) + " " + rules_.item(item).name + " from " + c.name);
  if (const std::string up = gainSkill(Skill::Husbandry, 4.0f); !up.empty()) r.message += " " + up;
  return r;
}

Result SurvivalWorld::canShear(std::uint32_t id) const {
  if (player_.dead || !life_) return Result::no("");
  const life::Creature* c = life_->find(id);
  if (!c || !c->alive()) return Result::no("");
  const ItemStack& hand = player_.inv.slots[std::size_t(player_.hotbar)];
  if (hand.empty()) return Result::no("");
  const ItemDef& tool = rules_.item(hand.item);
  if (!tool.isTool || tool.tool.kind != "shears") return Result::no("");
  const life::SpeciesDef& sd = life_->species().def(c->species);
  if (sd.wool.item.empty()) return Result::no("");
  if (!c->tame) return Result::no("Only one of your own animals stands still for the shears");
  if (c->young) return Result::no(c->name + " is too young to shear");
  if (!nearPet(player_, *life_, *c)) return Result::no("Come closer to shear " + c->name);
  if (c->shorn) {
    const double next = c->shornAt + double(sd.wool.days) * daySeconds() - time_;
    const int days = std::max(1, int(std::ceil(next / daySeconds())));
    return Result::no(c->name + " was shorn: the fleece is back in " + std::to_string(days) + (days == 1 ? " day" : " days"));
  }
  return Result::yes("Shear " + c->name);
}

Result SurvivalWorld::shear(std::uint32_t id) {
  Result r = canShear(id);
  if (!r.ok) return r;
  const life::Creature& c = *life_->find(id);
  const life::SpeciesDef& sd = life_->species().def(c.species);
  const ItemIndex item = rules_.findItem(sd.wool.item);
  if (item == kNoItem) return Result::no("");
  const int base = life_->shear(id, clock());
  if (base <= 0) return Result::no("");
  const int n = base + int(std::floor(float(base) * kHusbandryYield * skillFraction(Skill::Husbandry) + 1e-4f));
  player_.inv.wear(player_.hotbar, wearAmount());
  const int over = player_.inv.add(item, n);
  if (over > 0) player_.handOutput.items[item] += over;
  r = Result::yes("+ " + std::to_string(n) + " " + rules_.item(item).name + " from " + c.name);
  if (const std::string up = gainSkill(Skill::Husbandry, 4.0f); !up.empty()) r.message += " " + up;
  return r;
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

// ---- What you wear ----

Result SurvivalWorld::putOn(int slot) {
  if (player_.dead) return Result::no("");
  if (slot < 0 || slot >= Inventory::kSlots) return Result::no("");
  ItemStack& st = player_.inv.slots[std::size_t(slot)];
  if (st.empty()) return Result::no("");
  const ItemDef& d = rules_.item(st.item);
  if (!d.wearable()) return Result::no("You can't wear that");
  ItemStack& w = player_.worn[std::size_t(d.wornSlot())];
  const std::string name = lowerName(d.name);
  std::swap(w, st);  // what you wore goes where this came from
  if (d.isShield) return Result::yes("Your " + name + " is on your arm: hold Block to raise it");
  return Result::yes("You put on the " + name);
}

Result SurvivalWorld::takeOff(WornSlot s) {
  ItemStack& w = player_.worn[std::size_t(s)];
  if (w.empty()) return Result::no("");
  if (player_.inv.room(w.item) < 1) return Result::no("Your pack is full");
  const std::string name = lowerName(rules_.item(w.item).name);
  player_.inv.add(w.item, 1, w.durability);
  w = {};
  if (s == WornSlot::Shield) player_.blocking = false;
  return Result::yes("You took off the " + name);
}

float SurvivalWorld::protection(life::DamageType t) const {
  // Pieces stack the way layers do: each takes its share of what got through the one before.
  float through = 1;
  for (const ItemStack& w : player_.worn)
    if (!w.empty() && rules_.item(w.item).isArmor) through *= 1.0f - rules_.item(w.item).armor.against(t);
  return std::min(kMaxProtection, 1.0f - through);
}

float SurvivalWorld::load() const {
  float kg = 0;
  for (const ItemStack& w : player_.worn) {
    if (w.empty()) continue;
    const ItemDef& d = rules_.item(w.item);
    kg += d.isArmor ? d.armor.weight : d.isShield ? d.shield.weight : 0.0f;
  }
  return kg;
}

float SurvivalWorld::wornWarmth() const {
  float c = 0;
  for (const ItemStack& w : player_.worn)
    if (!w.empty() && rules_.item(w.item).isArmor) c += rules_.item(w.item).armor.warmth;
  return c;
}

float SurvivalWorld::speedScale() const {
  // Up to a tenth slower in the heaviest plate; half speed behind a raised shield.
  float s = 1.0f - std::min(0.1f, load() * 0.006f);
  if (player_.blocking) s *= 0.5f;
  return s;
}

Result SurvivalWorld::canBlock() const {
  if (player_.dead) return Result::no("");
  if (worn(WornSlot::Shield).empty()) return Result::no("No shield: make one and put it on");
  if (player_.needs.stamina < 1) return Result::no("Too tired to hold your shield up");
  return Result::yes("");
}

void SurvivalWorld::setBlocking(bool on, DVec3 facing) {
  if (on && !canBlock().ok) on = false;
  if (on && !player_.blocking) {  // raising it lets go of a draw
    player_.draw = -1;
  }
  player_.blocking = on;
  const double l = std::sqrt(facing.x * facing.x + facing.z * facing.z);
  if (l > 1e-6) player_.facing = {facing.x / l, 0, facing.z / l};
}

void SurvivalWorld::guard(life::HitEvent& h) {
  const float before = h.damage;
  if (before <= 0) return;
  // A raised shield, facing the blow.
  ItemStack& sh = player_.worn[std::size_t(WornSlot::Shield)];
  if (player_.blocking && !sh.empty()) {
    const ShieldInfo& si = rules_.item(sh.item).shield;
    const double l = std::sqrt(h.dir.x * h.dir.x + h.dir.z * h.dir.z);
    // h.dir runs from the attacker to you: the attacker is the other way.
    const double cosA = l > 1e-6 ? -(h.dir.x * player_.facing.x + h.dir.z * player_.facing.z) / l : 1.0;
    if (cosA >= std::cos(double(si.arc) * 3.14159265358979 / 180.0)) {
      float stopped = h.damage * si.block;
      float cost = stopped * si.stamina;
      if (cost > player_.needs.stamina && cost > 0) {  // too tired to take all of it
        stopped *= player_.needs.stamina / cost;
        cost = player_.needs.stamina;
      }
      player_.needs.stamina -= cost;
      h.damage -= stopped;
      h.blocked = stopped > 0;
      if (h.blocked && life_) life_->stagger(h.attacker, 0.25f + 0.6f * si.block * stopped / before);
      sh.durability -= stopped;
      if (sh.durability <= 0) {
        notices_.push_back({0, "Your " + lowerName(rules_.item(sh.item).name) + " broke!", true});
        sh = {};
        player_.blocking = false;
      }
    }
  }
  // Armour takes its share of what's left; each piece wears with what it stops.
  const float p = protection(h.type);
  const float absorbed = h.damage * p;
  if (absorbed > 0) {
    float weights = 0;
    for (const ItemStack& w : player_.worn)
      if (!w.empty() && rules_.item(w.item).isArmor) weights += rules_.item(w.item).armor.against(h.type);
    for (ItemStack& w : player_.worn) {
      if (w.empty() || !rules_.item(w.item).isArmor || weights <= 0) continue;
      w.durability -= absorbed * rules_.item(w.item).armor.against(h.type) / weights;
      if (w.durability <= 0) {
        notices_.push_back({0, "Your " + lowerName(rules_.item(w.item).name) + " fell apart!", true});
        w = {};
      }
    }
    h.damage -= absorbed;
    h.armour = absorbed;
  }
  // Venom gets in only as far as the sting does.
  if (h.venom > 0) h.venom *= h.damage / before;
}

}  // namespace pb::survival
