// Farming: tilled plots, sowing, watering, growth, frost, fertility and reaping; and the skills.
#include "survival/SurvivalWorld.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>

#include "world/Climate.hpp"
#include "world/Noise.hpp"

namespace pb::survival {

using world::CellPos;
using world::Feature;
using world::FeatureDef;
using world::Mat;

namespace {

constexpr double kCellM = world::kCellM;

std::string lowerName(std::string s) {
  for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

std::string fmtSecs(float s) {
  char buf[32];
  std::snprintf(buf, sizeof buf, s < 10 ? "%.1f s" : "%.0f s", double(s));
  return buf;
}

// What a plot starts with when this is turned.
float fertilityOf(Mat m) {
  switch (m) {
    case Mat::Grass: return 70;
    case Mat::ForestGrass: return 80;
    case Mat::JungleGrass: return 75;
    case Mat::DryGrass: return 50;
    case Mat::Moss: return 40;
    case Mat::Dirt: return 60;
    case Mat::Mud: return 70;
    default: return -1;  // can't be tilled
  }
}

constexpr std::uint64_t kCropIdMark = 0x4000000040000000ull;

// "an apple tree", "a grape vine", "strawberries".
std::string withArticle(const std::string& lower) {
  if (lower.empty()) return lower;
  if (lower.back() == 's') return lower;
  const char c = lower.front();
  return (c == 'a' || c == 'e' || c == 'i' || c == 'o' || c == 'u' ? "an " : "a ") + lower;
}

// "in autumn", "in winter and spring", "all year".
std::string seasonList(std::uint8_t mask) {
  if ((mask & 15) == 15) return "all year";
  static const char* const kNames[4] = {"spring", "summer", "autumn", "winter"};
  std::vector<std::string> names;
  for (int i = 0; i < 4; ++i)
    if (mask & (1 << i)) names.push_back(kNames[i]);
  if (names.empty()) return "never";
  std::string s = "in ";
  for (std::size_t i = 0; i < names.size(); ++i) {
    if (i > 0) s += i + 1 == names.size() ? " and " : ", ";
    s += names[i];
  }
  return s;
}

}  // namespace

// ---- Skills -----------------------------------------------------------------------------------------------------------

const char* skillId(Skill s) {
  static const char* ids[] = {"mining", "farming", "husbandry", "crafting", "survival"};
  return ids[std::size_t(s)];
}

const char* skillName(Skill s) {
  static const char* names[] = {"Mining", "Farming", "Husbandry", "Crafting", "Survival"};
  return names[std::size_t(s)];
}

const char* skillBlurb(Skill s) {
  static const char* blurbs[] = {
      "Rises with every stud you dig. Digs quicker.",
      "Rises from tilling, sowing and reaping. Crops grow a little quicker, yield more and take less from the earth.",
      "Rises from feeding and taming animals. Animals take fewer feeds to tame.",
      "Rises with every batch made by hand or at a workstation. Everything is made quicker.",
      "Rises from gathering, hunting and butchering. More from wild plants; drying and salting go quicker in the sun.",
  };
  return blurbs[std::size_t(s)];
}

int skillLevel(float xp) {
  if (xp <= 0) return 0;
  return std::min(kSkillMax, int(std::floor(std::sqrt(xp / 20.0f))));
}

float skillNextLevelXp(int level) { return 20.0f * float((level + 1) * (level + 1)); }

std::string SurvivalWorld::gainSkill(Skill s, float xp) {
  if (xp <= 0) return {};
  float& v = player_.skills[std::size_t(s)];
  const int before = survival::skillLevel(v);
  v = std::min(v + xp, skillNextLevelXp(kSkillMax - 1) * 1.5f);
  const int after = survival::skillLevel(v);
  if (after > before) return std::string(skillName(s)) + " " + std::to_string(after) + "!";
  return {};
}

// ---- Plots ------------------------------------------------------------------------------------------------------------

bool SurvivalWorld::tillable(Mat m) { return world::tilled(m) || fertilityOf(m) >= 0; }

std::uint64_t SurvivalWorld::plotKey(std::int64_t x, std::int64_t z) {
  const std::int64_t px = floorDiv(x, kPlotSpan) * kPlotSpan, pz = floorDiv(z, kPlotSpan) * kPlotSpan;
  return (std::uint64_t(std::uint32_t(px)) << 32) | std::uint32_t(pz);
}

std::uint64_t SurvivalWorld::cropFeatureId(std::uint64_t key) { return key ^ kCropIdMark; }

bool SurvivalWorld::isCropFeature(std::uint64_t id) {
  // Cell coordinates stay well inside 2^29, so bits 29..31 of each half are all set or all clear for the generator's
  // ids (grid cells) and plot keys alike; a crop id has bit 30 flipped, which neither can have.
  const auto half = [](std::uint32_t v) { return (v >> 29) & 7; };
  const std::uint32_t hi = std::uint32_t(id >> 32), lo = std::uint32_t(id);
  return (half(hi) == 2 || half(hi) == 5) && (half(lo) == 2 || half(lo) == 5);
}

const Plot* SurvivalWorld::plotOfFeature(std::uint64_t id) const {
  if (!isCropFeature(id)) return nullptr;
  auto it = plots_.find(id ^ kCropIdMark);
  return it == plots_.end() || it->second.bare() ? nullptr : &it->second;
}

const Plot* SurvivalWorld::plotAt(CellPos c) const {
  if (plots_.empty()) return nullptr;
  auto it = plots_.find(plotKey(c.x, c.z));
  if (it == plots_.end()) return nullptr;
  const Plot& p = it->second;
  return (c.y == p.cell.y || c.y == p.cell.y + 1) ? &p : nullptr;
}

int SurvivalWorld::cropStage(const Plot& p) const {
  if (p.perennial) {
    if (p.growth >= 1) return p.fruit ? 3 : 2;  // grown; in fruit
    return p.growth >= 0.35f ? 1 : 0;           // planted; young
  }
  if (p.growth >= 1) return 3;
  if (p.growth >= 0.6f) return 2;
  if (p.growth >= 0.25f) return 1;
  return 0;
}

void SurvivalWorld::cropFeature(const Plot& p, Feature& f) const {
  const std::uint64_t key = plotKey(p.cell.x, p.cell.z);
  f = Feature();
  f.id = cropFeatureId(key);
  f.def = cropDefs_[p.crop][std::size_t(cropStage(p))];
  f.x = (p.cell.x + 1) * kCellM;
  f.z = (p.cell.z + 1) * kCellM;
  f.y = (p.cell.y + 1) * kPlateM;
  f.yaw = float(pb::noise::unit(pb::noise::mix64(key)) * 6.283185307179586);
  f.scale = 1;
  const world::Column col = terrain_.column(p.cell.x, p.cell.z);
  f.biome = col.biome;
  f.temperature = col.temperature;
  f.leaves = p.dead ? world::LeafStage::Bare : world::LeafStage::Green;
  if (p.perennial && !p.dead) {
    // A bush or tree keeps its own seasons: bare in winter unless it's evergreen.
    const Calendar cal = calendar();
    f.leaves = world::leafStage(features_.def(f.def).foliage, col.biome, world::dailyMeanTemperature(col, cal.dayFraction), int(cal.season));
  }
  f.inSeason = world::kAllSeasons;
}

void SurvivalWorld::setPlotCells(const Plot& p) {
  const Mat m = p.water > 0 ? Mat::TilledWet : Mat::Tilled;
  for (int dx = 0; dx < kPlotSpan; ++dx)
    for (int dz = 0; dz < kPlotSpan; ++dz)
      if (terrain_.cell(p.cell.x + dx, p.cell.y, p.cell.z + dz) != m)
        terrain_.setCell(p.cell.x + dx, p.cell.y, p.cell.z + dz, m);
}

void SurvivalWorld::dropPlot(std::uint64_t key) {
  auto it = plots_.find(key);
  if (it == plots_.end()) return;
  const Plot p = it->second;
  plots_.erase(it);
  // Whatever earth is left of it is plain dirt again.
  for (int dx = 0; dx < kPlotSpan; ++dx)
    for (int dz = 0; dz < kPlotSpan; ++dz)
      if (world::tilled(terrain_.cell(p.cell.x + dx, p.cell.y, p.cell.z + dz)))
        terrain_.setCell(p.cell.x + dx, p.cell.y, p.cell.z + dz, Mat::Dirt);
  habitat_.forgetChunk(world::chunkKey(floorDiv(p.cell.x, world::kChunkCells), floorDiv(p.cell.z, world::kChunkCells)));
}

float SurvivalWorld::dailyMeanAt(DVec3 pos, int dayIndex) const {
  const double d = daySeconds();
  return 0.5f * (airTemperatureAt(pos, (dayIndex + 0.5) * d) + airTemperatureAt(pos, (dayIndex + 1.0) * d));
}

float SurvivalWorld::dailyLowAt(DVec3 pos, int dayIndex) const {
  return airTemperatureAt(pos, (dayIndex + 1.0) * daySeconds());
}

std::string SurvivalWorld::plotText(const Plot& p) const {
  std::string s;
  if (p.bare()) {
    s = "Tilled earth";
  } else {
    const CropDef& c = rules_.crop(p.crop);
    s = c.name;
    if (p.dead) s += ", dead";
    else if (p.perennial && p.grown()) {
      if (p.fruit) s += p.ripeDays > kOverripeDays ? ", fruit going over" : ", in fruit";
      else s += ", grown, " + perennialNote(p);
    } else if (p.ripe()) s += p.ripeDays > kOverripeDays ? ", gone over" : ", ripe";
    else s += std::string(p.perennial ? ", young" : "") + ", day " + std::to_string(std::min(c.days, int(std::floor(p.growth * c.days)) + 1)) + " of " + std::to_string(c.days);
  }
  if (p.nearWater) s += ", by water";
  else if (p.water > 0) s += ", watered";
  else s += p.bare() || (p.perennial && p.grown()) ? ", dry" : (", dry " + std::to_string(p.dryDays) + " of " + std::to_string(kDryDaysToDie) + " days");
  s += p.fertility >= 60 ? ", fertile" : p.fertility >= 30 ? ", middling earth" : ", poor earth";
  return s;
}

// ---- Tilling ----------------------------------------------------------------------------------------------------------

Result SurvivalWorld::canTill(CellPos c, float* seconds) const {
  if (player_.dead) return Result::no("");
  const int slot = player_.inv.bestTool("hoe");
  if (slot < 0) return Result::no("Needs a hoe");
  const Mat aimed = terrain_.cell(c.x, c.y, c.z);
  if (aimed == Mat::Air) return Result::no("Nothing to till");
  if (!inReach({(c.x + 0.5) * kCellM, (c.y + 1) * kPlateM, (c.z + 0.5) * kCellM})) return Result::no("Too far away");
  const std::uint64_t key = plotKey(c.x, c.z);
  const CellPos corner{floorDiv(c.x, kPlotSpan) * kPlotSpan, c.y, floorDiv(c.z, kPlotSpan) * kPlotSpan};
  std::string grub;  // a live perennial to grub up
  if (auto it = plots_.find(key); it != plots_.end() && it->second.cell.y == c.y) {
    const Plot& p = it->second;
    if (p.bare()) return Result::no("Already tilled");
    if (!p.dead) {
      if (!p.perennial) return Result::no("Harvest the " + lowerName(rules_.crop(p.crop).name) + " first");
      if (p.fruit) return Result::no("Pick the fruit first");
      grub = lowerName(rules_.crop(p.crop).name);
    }
  }
  if (c.y < 0) return Result::no("Too wet to till");
  // Every cell of the plot: the top of its column, level with the aimed one, of earth or grass.
  for (int dx = 0; dx < kPlotSpan; ++dx)
    for (int dz = 0; dz < kPlotSpan; ++dz) {
      const std::int64_t x = corner.x + dx, z = corner.z + dz;
      if (terrain_.surfaceY(x, z) != c.y + 1) return Result::no("The ground isn't level");
      const Mat m = terrain_.cell(x, c.y, z);
      if (!world::tilled(m) && fertilityOf(m) < 0)
        return Result::no(std::string(world::matInfo(m).name) + " can't be tilled");
      if (terrain_.water(x, c.y + 1, z)) return Result::no("Too wet to till");
    }
  // Not frozen: snow lying on it, or a freezing day.
  const DVec3 mid{(corner.x + 1) * kCellM, (c.y + 1) * kPlateM, (corner.z + 1) * kCellM};
  if (world::snowy(corner.x, corner.z, terrain_.column(corner.x, corner.z), snowYear()) ||
      dailyMeanAt(mid, int(std::floor(time_ / daySeconds()))) <= 0)
    return Result::no("The ground is frozen");
  // Nothing built on it, and no tree or rock in it (small plants are cleared by the hoe).
  Blockers b;
  gatherBlockers(corner, {corner.x + kPlotSpan - 1, c.y, corner.z + kPlotSpan - 1}, b);
  b.features.erase(std::remove_if(b.features.begin(), b.features.end(),
                                  [&](const Feature& f) { return features_.def(f.def).radius <= 0; }),
                   b.features.end());
  std::string why;
  for (int dx = 0; dx < kPlotSpan; ++dx)
    for (int dz = 0; dz < kPlotSpan; ++dz)
      if (blockedBy(b, {corner.x + dx, c.y, corner.z + dz}, &why)) return Result::no(why);
  const ToolInfo& t = rules_.item(player_.inv.slots[std::size_t(slot)].item).tool;
  float s = kTillSeconds / t.speed;
  if (!grub.empty()) s *= 2;
  if (player_.needs.stamina < 5) s *= 1.5f;
  s /= dietState(player_.needs).work * tipsyWork(player_.tipsy);
  if (seconds) *seconds = s;
  if (!grub.empty()) return Result::yes("Grub up the " + grub + " (" + fmtSecs(s) + ")");
  return Result::yes("Till a plot (" + fmtSecs(s) + ")");
}

Result SurvivalWorld::till(CellPos c) {
  Result r = canTill(c);
  if (!r.ok) return r;
  r.message.clear();
  const int slot = player_.inv.bestTool("hoe");
  if (player_.inv.wear(slot, wearAmount())) r.message = "Your hoe broke! ";
  const std::uint64_t key = plotKey(c.x, c.z);
  const CellPos corner{floorDiv(c.x, kPlotSpan) * kPlotSpan, c.y, floorDiv(c.z, kPlotSpan) * kPlotSpan};
  Plot p;
  bool cleared = false;
  std::string grubbed;
  if (auto it = plots_.find(key); it != plots_.end()) {
    p = it->second;  // a dead crop (or a perennial grubbed up): cleared, the earth as it was
    cleared = !p.bare();
    if (cleared && !p.dead) grubbed = lowerName(rules_.crop(p.crop).name);
    p.crop = kNoCrop;
    p.growth = 0;
    p.ripeDays = p.dryDays = 0;
    p.dead = false;
    p.perennial = p.fruit = false;
  } else {
    p.cell = corner;
    float fert = 0;
    for (int dx = 0; dx < kPlotSpan; ++dx)
      for (int dz = 0; dz < kPlotSpan; ++dz) {
        const Mat m = terrain_.cell(corner.x + dx, c.y, corner.z + dz);
        fert += world::tilled(m) ? 60.0f : fertilityOf(m);
      }
    p.fertility = fert / float(kPlotSpan * kPlotSpan);
    p.water = 0;
    p.day = int(std::floor(time_ / daySeconds()));
    // Water close by, no higher than the plot, keeps it wet.
    p.nearWater = false;
    if (c.y <= kPlotWaterRise)
      for (std::int64_t dx = -kPlotWaterCells; dx <= kPlotWaterCells && !p.nearWater; ++dx)
        for (std::int64_t dz = -kPlotWaterCells; dz <= kPlotWaterCells && !p.nearWater; ++dz)
          p.nearWater = terrain_.water(corner.x + dx, -1, corner.z + dz);
    if (p.nearWater) p.water = 2;
  }
  plots_[key] = p;
  setPlotCells(p);
  habitat_.forgetChunk(world::chunkKey(floorDiv(corner.x, world::kChunkCells), floorDiv(corner.z, world::kChunkCells)));
  player_.needs.stamina = std::max(0.0f, player_.needs.stamina - 4.0f);
  const std::string up = gainSkill(Skill::Farming, 3);
  r.message += !grubbed.empty() ? "Grubbed up the " + grubbed : cleared ? "Cleared the plot" : (p.nearWater ? "Tilled a plot by the water" : "Tilled a plot");
  if (!up.empty()) r.message += ". " + up;
  return r;
}

// ---- Sowing and watering ------------------------------------------------------------------------------------------

Result SurvivalWorld::canSow(CellPos c, int slot) const {
  if (player_.dead || slot < 0 || slot >= Inventory::kSlots) return Result::no("");
  const ItemStack& s = player_.inv.slots[std::size_t(slot)];
  if (s.empty()) return Result::no("");
  const CropIndex ci = rules_.cropForSeed(s.item);
  if (ci == kNoCrop) return Result::no("That can't be sown");
  const Plot* p = plotAt(c);
  if (!p) return Result::no("Sow on tilled earth");
  if (!inReach({(p->cell.x + 1) * kCellM, (p->cell.y + 1) * kPlateM, (p->cell.z + 1) * kCellM})) return Result::no("Too far away");
  const CropDef& crop = rules_.crop(ci);
  if (!p->bare()) {
    if (p->dead) return Result::no("Clear the dead " + lowerName(rules_.crop(p->crop).name) + " first (till it, or harvest it)");
    return Result::no(rules_.crop(p->crop).name + " is growing there");
  }
  const DVec3 mid{(p->cell.x + 1) * kCellM, (p->cell.y + 1) * kPlateM, (p->cell.z + 1) * kCellM};
  const float mean = dailyMeanAt(mid, int(std::floor(time_ / daySeconds())));
  if (mean < crop.tempMin) return Result::no("Too cold to " + std::string(crop.perennial ? "plant " : "sow ") + lowerName(crop.name) + " (" + std::to_string(int(crop.tempMin)) + " C or more by day)");
  if (mean > crop.tempMax) return Result::no("Too hot to " + std::string(crop.perennial ? "plant " : "sow ") + lowerName(crop.name));
  if (crop.perennial) return Result::yes("Plant " + withArticle(lowerName(crop.name)));
  return Result::yes("Sow " + lowerName(crop.name));
}

Result SurvivalWorld::sow(CellPos c, int slot) {
  Result r = canSow(c, slot);
  if (!r.ok) return r;
  ItemStack& s = player_.inv.slots[std::size_t(slot)];
  const CropIndex ci = rules_.cropForSeed(s.item);
  Plot& p = plots_[plotKey(c.x, c.z)];
  const CropDef& crop = rules_.crop(ci);
  p.crop = ci;
  p.growth = 0;
  p.ripeDays = p.dryDays = 0;
  p.dead = false;
  p.perennial = crop.perennial;
  p.fruit = false;
  p.fruitedDay = p.blightDay = -1;
  p.chilled = true;  // a sapling from the nursery has had its winter
  if (--s.count <= 0) s = {};
  habitat_.forgetChunk(world::chunkKey(floorDiv(p.cell.x, world::kChunkCells), floorDiv(p.cell.z, world::kChunkCells)));
  if (crop.perennial)
    r.message = "Planted " + withArticle(lowerName(crop.name)) + ": " + std::to_string(crop.days) + " days to grow, then it bears " + seasonList(crop.fruitSeasons);
  else
    r.message = "Sowed " + lowerName(crop.name) + ": " + std::to_string(crop.days) + " days to ripen";
  if (p.water <= 0) r.message += ". The earth is dry: water it";
  const std::string up = gainSkill(Skill::Farming, 1);
  if (!up.empty()) r.message += ". " + up;
  return r;
}

Result SurvivalWorld::canWater(CellPos c, int slot) const {
  if (player_.dead || slot < 0 || slot >= Inventory::kSlots) return Result::no("");
  const ItemStack& s = player_.inv.slots[std::size_t(slot)];
  const ItemIndex full = rules_.findItem("pb:pot_of_water");
  if (s.empty() || s.item != full) return Result::no("Needs a pot of water");
  const Plot* p = plotAt(c);
  if (!p) return Result::no("Nothing there to water");
  if (!inReach({(p->cell.x + 1) * kCellM, (p->cell.y + 1) * kPlateM, (p->cell.z + 1) * kCellM})) return Result::no("Too far away");
  if (p->nearWater) return Result::no("The water keeps it wet");
  const float need = p->bare() ? 2.0f : rules_.crop(p->crop).wetDays;
  if (p->water >= need * 0.75f) return Result::no("Still wet");
  return Result::yes("Water the plot");
}

Result SurvivalWorld::water(CellPos c, int slot) {
  Result r = canWater(c, slot);
  if (!r.ok) return r;
  ItemStack& s = player_.inv.slots[std::size_t(slot)];
  const ItemIndex back = rules_.item(s.item).returns;
  Plot& p = plots_[plotKey(c.x, c.z)];
  p.water = p.bare() ? 2.0f : rules_.crop(p.crop).wetDays;
  p.dryDays = 0;
  setPlotCells(p);
  if (--s.count <= 0) s = {};
  if (back != kNoItem && player_.inv.add(back, 1) > 0) player_.handOutput.items[back] += 1;
  r.message = "Watered the plot";
  if (!p.bare()) r.message += ": wet for " + std::to_string(int(std::ceil(p.water))) + " days";
  return r;
}

Result SurvivalWorld::canFertilize(CellPos c, int slot) const {
  if (player_.dead || slot < 0 || slot >= Inventory::kSlots) return Result::no("");
  const ItemStack& s = player_.inv.slots[std::size_t(slot)];
  if (s.empty() || rules_.item(s.item).id != "pb:compost") return Result::no("Needs compost");
  const Plot* p = plotAt(c);
  if (!p) return Result::no("Nothing there to feed");
  if (!inReach({(p->cell.x + 1) * kCellM, (p->cell.y + 1) * kPlateM, (p->cell.z + 1) * kCellM})) return Result::no("Too far away");
  if (p->fertility >= 99.5f) return Result::no("The earth is as rich as it gets");
  return Result::yes("Feed the earth");
}

Result SurvivalWorld::fertilize(CellPos c, int slot) {
  Result r = canFertilize(c, slot);
  if (!r.ok) return r;
  ItemStack& s = player_.inv.slots[std::size_t(slot)];
  if (--s.count <= 0) s = {};
  Plot& p = plots_[plotKey(c.x, c.z)];
  p.fertility = std::min(100.0f, p.fertility + kCompostFertility);
  r.message = "Fed the earth: " + std::string(p.fertility >= 60 ? "fertile" : p.fertility >= 30 ? "middling" : "still poor") +
              " (" + std::to_string(int(std::lround(p.fertility))) + " of 100)";
  const std::string up = gainSkill(Skill::Farming, 1);
  if (!up.empty()) r.message += ". " + up;
  return r;
}

// ---- Reaping ----------------------------------------------------------------------------------------------------------

namespace {
// The plots a sickle takes with the one aimed at: the eight round it, with ripe or dead grain, at about its height.
bool sickleTakes(const Plot& aimed, const Plot& other, const std::vector<CropDef>& crops) {
  if (&aimed == &other || other.bare() || (!other.ripe() && !other.dead)) return false;
  if (crops[other.crop].kind != "grain") return false;
  return std::llabs(other.cell.x - aimed.cell.x) <= SurvivalWorld::kPlotSpan && std::llabs(other.cell.z - aimed.cell.z) <= SurvivalWorld::kPlotSpan &&
         std::llabs(other.cell.y - aimed.cell.y) <= 3;
}
}  // namespace

int SurvivalWorld::sickleNeighbours(const Plot& p, std::vector<std::uint64_t>* keys) const {
  if (p.bare() || rules_.crop(p.crop).kind != "grain" || player_.inv.bestTool("sickle") < 0) return 0;
  int n = 0;
  for (int dx = -1; dx <= 1; ++dx)
    for (int dz = -1; dz <= 1; ++dz) {
      if (dx == 0 && dz == 0) continue;
      const std::uint64_t key = plotKey(p.cell.x + dx * kPlotSpan, p.cell.z + dz * kPlotSpan);
      const auto it = plots_.find(key);
      if (it == plots_.end() || !sickleTakes(p, it->second, rules_.crops())) continue;
      ++n;
      if (keys) keys->push_back(key);
    }
  return n;
}

Result SurvivalWorld::canReap(std::uint64_t id, float* seconds) const {
  if (player_.dead) return Result::no("");
  const Plot* p = plotOfFeature(id);
  if (!p) return Result::no("Nothing there");
  const CropDef& crop = rules_.crop(p->crop);
  const DVec3 mid{(p->cell.x + 1) * kCellM, (p->cell.y + 1) * kPlateM, (p->cell.z + 1) * kCellM};
  if (!inReach(mid)) return Result::no("Too far away");
  if (!p->dead && p->perennial && p->grown() && !p->fruit) return Result::no(crop.name + ": " + perennialNote(*p));
  if (!p->dead && !p->ripe()) {
    const int left = std::max(1, int(std::ceil((1.0f - p->growth) * float(crop.days))));
    return Result::no(crop.name + ": " + std::to_string(left) + (left == 1 ? " day" : " days") + " to go" + (p->perennial ? " before it can bear" : ""));
  }
  float s = kReapSeconds;
  if (p->perennial || p->dead) {
    // Picking fruit, or clearing: no blade helps.
  } else if (const int sickle = player_.inv.bestTool("sickle"); sickle >= 0) {
    s /= rules_.item(player_.inv.slots[std::size_t(sickle)].item).tool.speed * 1.6f;
  } else if (const int knife = player_.inv.bestTool("knife"); knife >= 0) {
    s /= rules_.item(player_.inv.slots[std::size_t(knife)].item).tool.speed * 1.25f;
  }
  if (player_.needs.stamina < 5) s *= 1.5f;
  s /= dietState(player_.needs).work * tipsyWork(player_.tipsy);
  if (seconds) *seconds = s;
  std::string what;
  if (p->dead) what = "Clear the dead " + lowerName(crop.name);
  else if (p->perennial) what = "Pick the " + (crop.yields.empty() ? std::string("fruit") : lowerName(rules_.item(crop.yields.front().item).name));
  else what = "Reap the " + lowerName(crop.name);
  if (const int more = sickleNeighbours(*p, nullptr); more > 0) what += " and " + std::to_string(more) + " more";
  return Result::yes(what + " (" + fmtSecs(s) + ")");
}

// Reaps one plot: its yields go to the pack (or the hand tray), tallied in `got`; the plot is left bare.
void SurvivalWorld::reapPlot(std::uint64_t key, std::map<ItemIndex, int>& got, bool& over, std::string& levelUp) {
  Plot& p = plots_[key];
  const CropDef& crop = rules_.crop(p.crop);
  const std::uint64_t id = cropFeatureId(key);
  if (p.dead) {
    levelUp = gainSkill(Skill::Farming, 1);
  } else {
    const float f = skillFraction(Skill::Farming);
    float scale = 1.0f + kFarmingYield * f;
    if (p.ripeDays > kOverripeDays) {
      scale *= 0.5f;
      over = true;
    }
    if (p.fertility < 30) scale *= 0.5f;
    for (std::size_t i = 0; i < crop.yields.size(); ++i) {
      const CropYield& y = crop.yields[i];
      const ItemIndex item = y.item;
      if (item == kNoItem) continue;
      const std::uint64_t h = rollSeed(id ^ (std::uint64_t(i) << 56), rolls_);
      float n = float(y.min) + float(pb::noise::unit(h) * double(y.max - y.min + 1));
      n = std::clamp(std::floor(n), float(y.min), float(y.max)) * scale;
      int count = int(std::floor(n));
      if (pb::noise::unit(pb::noise::mix64(h)) < double(n - float(count))) ++count;
      if (count <= 0) continue;
      if (const int overflow = player_.inv.add(item, count); overflow > 0) player_.handOutput.items[item] += overflow;
      got[item] += count;
    }
    ++rolls_;
    p.fertility = std::clamp(p.fertility - float(crop.fertilityTake) * (1.0f - kFarmingYield * f) + float(crop.fertilityGive), 0.0f, 100.0f);
    const std::string up = gainSkill(Skill::Farming, 5);
    if (!up.empty()) levelUp = up;
    if (crop.perennial) {
      // Picked: the plant stays, to bear again next season.
      p.fruit = false;
      p.ripeDays = 0;
      habitat_.forgetChunk(world::chunkKey(floorDiv(p.cell.x, world::kChunkCells), floorDiv(p.cell.z, world::kChunkCells)));
      return;
    }
  }
  p.crop = kNoCrop;
  p.growth = 0;
  p.ripeDays = p.dryDays = 0;
  p.dead = false;
  p.perennial = p.fruit = false;
  habitat_.forgetChunk(world::chunkKey(floorDiv(p.cell.x, world::kChunkCells), floorDiv(p.cell.z, world::kChunkCells)));
}

std::string SurvivalWorld::perennialNote(const Plot& p) const {
  if (p.bare() || !p.perennial) return {};
  const CropDef& crop = rules_.crop(p.crop);
  if (p.dead) return "dead";
  if (p.fruit) return "in fruit";
  if (p.growth < 1) return "young";
  const int today = int(std::floor(time_ / daySeconds()));
  const Calendar cal = calendarAt((today + 0.5) * daySeconds(), daySeconds(), info_.seasonDays);
  const bool tropic = world::tropical(terrain_.column(p.cell.x, p.cell.z).biome);
  if (p.blightDay >= 0 && today < p.blightDay + kBlossomDays + cal.seasonDays) return "a late frost took the blossom";
  if (crop.chill && !p.chilled) return "needs a freezing night before it bears again";
  if (!tropic && !(crop.fruitSeasons & std::uint8_t(1 << int(cal.season)))) return "bears " + seasonList(crop.fruitSeasons);
  if (p.fruitedDay >= 0 && today - p.fruitedDay < cal.seasonDays) return "picked this season";
  if (p.water <= 0 && !p.nearWater) return "dry: water it and it sets fruit";
  return "setting fruit";
}

Result SurvivalWorld::reap(std::uint64_t id) {
  Result r = canReap(id, nullptr);
  if (!r.ok) return r;
  const std::uint64_t key = id ^ kCropIdMark;
  const Plot& aimed = plots_[key];
  const CropDef& crop = rules_.crop(aimed.crop);
  const bool wasDead = aimed.dead;
  std::vector<std::uint64_t> keys{key};
  sickleNeighbours(aimed, &keys);
  const int sickle = player_.inv.bestTool("sickle");
  std::map<ItemIndex, int> got;
  bool over = false, broke = false;
  std::string levelUp;
  int plotsReaped = 0;
  for (const std::uint64_t k : keys) {
    if (plotsReaped > 0 && broke) break;  // the sickle went: the rest stands
    reapPlot(k, got, over, levelUp);
    ++plotsReaped;
    player_.needs.stamina = std::max(0.0f, player_.needs.stamina - (plotsReaped == 1 ? 4.0f : 2.0f));
    if (sickle >= 0 && keys.size() > 1 && player_.inv.wear(sickle, wearAmount())) broke = true;
  }
  std::string s;
  for (const auto& [item, count] : got) {
    if (!s.empty()) s += ", ";
    s += std::to_string(count) + " " + rules_.item(item).name;
  }
  if (got.empty()) r.message = wasDead && plotsReaped == 1 ? "Cleared the dead " + lowerName(crop.name) : "Nothing worth keeping";
  else r.message = "+ " + s;
  if (plotsReaped > 1) r.message += " (" + std::to_string(plotsReaped) + " plots)";
  if (over) r.message += " (some had gone over)";
  if (broke) r.message += ". Your sickle broke!";
  if (!levelUp.empty()) r.message += ". " + levelUp;
  return r;
}

// ---- Growth -----------------------------------------------------------------------------------------------------------

void SurvivalWorld::updatePlots() {
  const int today = int(std::floor(time_ / daySeconds()));
  for (auto& [key, p] : plots_) {
    if (p.day >= today) continue;
    const DVec3 mid{(p.cell.x + 1) * kCellM, (p.cell.y + 1) * kPlateM, (p.cell.z + 1) * kCellM};
    const bool wasWet = p.water > 0;
    const bool tropic = p.perennial && world::tropical(terrain_.column(p.cell.x, p.cell.z).biome);
    for (; p.day < today; ++p.day) {
      const int d = p.day;  // the day that has just ended
      if (p.nearWater) {
        p.water = std::max(p.water, 2.0f);
        p.dryDays = 0;
      } else {
        p.water = std::max(0.0f, p.water - 1.0f);
      }
      if (p.bare()) {
        p.fertility = std::min(100.0f, std::max(p.fertility, std::min(60.0f, p.fertility + 3.0f)));  // lying fallow
        continue;
      }
      if (p.dead) continue;
      const CropDef& crop = rules_.crop(p.crop);
      const float low = dailyLowAt(mid, d);
      // Frost.
      if (!crop.overwinters && low < crop.killBelow) {
        p.dead = true;
        continue;
      }
      if (crop.perennial && low < 0) {
        p.chilled = true;  // the cold apples need between crops
        // A freezing night in the days before an early-blossoming tree's season takes that crop.
        if (crop.lateFrost && p.growth >= 1) {
          const Calendar now = calendarAt((d + 0.5) * daySeconds(), daySeconds(), info_.seasonDays);
          const Calendar soon = calendarAt((d + kBlossomDays + 0.5) * daySeconds(), daySeconds(), info_.seasonDays);
          if (!(crop.fruitSeasons & std::uint8_t(1 << int(now.season))) && (crop.fruitSeasons & std::uint8_t(1 << int(soon.season))))
            p.blightDay = d;
        }
      }
      // Drought: kills a crop, or a perennial still growing; a grown one just sets no fruit while it's dry.
      if (p.water <= 0 && !p.nearWater) {
        if (++p.dryDays >= kDryDaysToDie) {
          p.dryDays = kDryDaysToDie;
          if (!(crop.perennial && p.growth >= 1)) {
            p.dead = true;
            continue;
          }
        }
      } else {
        p.dryDays = 0;
      }
      const float mean = dailyMeanAt(mid, d);
      if (p.growth >= 1) {
        if (!crop.perennial) {
          if (++p.ripeDays > kRotDays) p.dead = true;
          continue;
        }
        if (p.fruit) {
          if (++p.ripeDays > kRotDays) {  // unpicked: the fruit drops
            p.fruit = false;
            p.ripeDays = 0;
          }
          continue;
        }
        // Fruit set: in one of its seasons (any, in the tropics), once a season, on a wet day that's warm enough; apples
        // only after a freezing night since the last crop, peaches not after a late frost.
        const Calendar cal = calendarAt((d + 0.5) * daySeconds(), daySeconds(), info_.seasonDays);
        const bool inSeason = tropic || (crop.fruitSeasons & std::uint8_t(1 << int(cal.season)));
        const bool rested = p.fruitedDay < 0 || d - p.fruitedDay >= cal.seasonDays;
        const bool blighted = p.blightDay >= 0 && d < p.blightDay + kBlossomDays + cal.seasonDays;
        const bool wet = p.water > 0 || p.nearWater;
        if (inSeason && rested && !blighted && wet && mean >= crop.tempMin && mean <= crop.tempMax && (!crop.chill || p.chilled)) {
          p.fruit = true;
          p.ripeDays = 0;
          p.fruitedDay = d;
          p.chilled = false;
        }
        continue;
      }
      // A day's growth: wet, and the day's mean in the crop's range.
      if (p.water > 0 && mean >= crop.tempMin && mean <= crop.tempMax) {
        float step = (1.0f / float(std::max(1, crop.days))) * (1.0f + kFarmingGrowth * skillFraction(Skill::Farming));
        if (p.fertility < 30) step *= 0.5f;
        p.growth = std::min(1.0f, p.growth + step);
      }
    }
    if ((p.water > 0) != wasWet) setPlotCells(p);
    habitat_.forgetChunk(world::chunkKey(floorDiv(p.cell.x, world::kChunkCells), floorDiv(p.cell.z, world::kChunkCells)));
  }
}

}  // namespace pb::survival
