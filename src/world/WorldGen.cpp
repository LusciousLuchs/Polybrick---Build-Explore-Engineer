#include "world/WorldGen.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "core/util/Json.hpp"
#include "world/Noise.hpp"

namespace pb::world {

namespace {

// Salts keep each noise field independent of the others.
enum Salt : std::uint64_t {
  kContinent = 101, kHills = 202, kMountainMask = 303, kRidge = 404, kTemp = 505, kMoist = 606, kBadlands = 707,
  kVolcano = 808, kClay = 909, kDetail = 1010, kFeature = 1111, kFeatureJitter = 1212, kIslands = 1313,
  kRelief = 1414, kHillDrop = 1515, kMountainDrop = 1616, kClimate = 1717, kSpawn = 1818,
  // Generator version 4
  kContinent4 = 1919, kCoast = 2020, kWarp = 2121 /* to 2124 */, kRegion = 2525, kRegionSite = 2626, kClimate4 = 2727,
  kMoist4 = 2828, kMountainMask4 = 2929, kVolcano4 = 3030, kBadlands4 = 3131, kTemp4 = 3232,
  kContinentSite = 3333, kContinentWarp = 3434 /* to 3437 */,
};

// Generator version 3 (infinite worlds): warm and cold regions come from noise this broad (metres), not from latitude.
// Infinite worlds (versions 3 and on) go on to a border this far out (km): the world is 100,000 km across.
constexpr double kClimateScale = 7000;
constexpr double kClimateSpread = 0.200;  // the standard deviation of a 3-octave fbm, measured
constexpr double kBorderKm = 50000;

// Generator version 4: continent sites this far apart (metres: a lone land site makes a landmass about this wide, sites
// side by side ones hundreds of kilometres across), biome regions this far apart (each about this wide, all one biome),
// and the warm and cold regions this broad.
constexpr double kContinentScale = 60000, kRegionSpacing = 1500, kClimateScale4 = 25000;
// Version 5's continents are hundreds of kilometres across, so its climate, wet and dry lands and mountain ranges are
// broader too (metres): a continent spans a few climates, not dozens.
constexpr double kClimateScale5 = 160000, kMoistScale5 = 22000, kMountainScale5 = 16000, kBadlandsScale5 = 12000;
constexpr double kLandShare = 0.45;  // of continent sites: a little less land than sea, so landmasses stay apart
constexpr double kEdgeFade = 150;   // metres inside a region over which its own shaping (dunes, flat swamp) comes in

// Real-world hills (generator version 2): drops of each layer this far apart (metres), and how high each family
// stands at its tallest (metres, before the world's Hills or Mountains setting).
constexpr double kHillSpacing = 520, kMountainSpacing = 900;
constexpr double kFamilyHeight[kTopoFamilies] = {18, 35, 52, 110, 36, 42};

const char* kBiomeNames[kBiomeCount] = {"Ocean",  "Tropical Coast", "Grasslands", "Temperate Forest", "Desert",
                                        "Jungle", "Savannah",       "Taiga",      "Tundra",           "Arctic",
                                        "Mountains", "Swamp",       "Badlands",   "Volcanic"};
const char* kBiomeIds[kBiomeCount] = {"ocean",  "tropical_coast", "grasslands", "temperate_forest", "desert",
                                      "jungle", "savannah",       "taiga",      "tundra",           "arctic",
                                      "mountains", "swamp",       "badlands",   "volcanic"};

const MatInfo kMats[kMatCount] = {
    {"pb:air", "Air", 0, 0, 0, "", "hand", 0},
    {"pb:grass", "Grass", 98, 152, 70, "pb:dirt", "shovel", 1.0f},
    {"pb:forest_grass", "Forest floor", 72, 122, 56, "pb:dirt", "shovel", 1.0f},
    {"pb:dry_grass", "Dry grass", 182, 164, 92, "pb:dirt", "shovel", 1.0f},
    {"pb:jungle_grass", "Jungle floor", 58, 134, 62, "pb:dirt", "shovel", 1.0f},
    {"pb:moss", "Tundra moss", 132, 142, 112, "pb:dirt", "shovel", 1.0f},
    {"pb:snow", "Snow", 236, 241, 246, "pb:snow", "shovel", 0.6f},
    {"pb:ice", "Ice", 186, 214, 236, "pb:ice", "pick", 2.0f},
    {"pb:sand", "Sand", 224, 206, 152, "pb:sand", "shovel", 0.8f},
    {"pb:dirt", "Dirt", 130, 94, 64, "pb:dirt", "shovel", 1.0f},
    {"pb:stone", "Stone", 132, 132, 138, "pb:stone", "pick", 3.0f},
    {"pb:gravel", "Gravel", 152, 146, 140, "pb:gravel", "shovel", 1.2f},
    {"pb:clay", "Clay", 178, 112, 82, "pb:clay", "shovel", 1.2f},
    {"pb:red_rock", "Red rock", 184, 98, 64, "pb:stone", "pick", 2.6f},
    {"pb:basalt", "Basalt", 60, 58, 62, "pb:stone", "pick", 3.5f},
    {"pb:mud", "Mud", 94, 80, 58, "pb:clay", "shovel", 1.2f},
    {"pb:tilled", "Tilled earth", 104, 72, 46, "pb:dirt", "shovel", 0.8f},
    {"pb:tilled_wet", "Watered earth", 70, 48, 32, "pb:dirt", "shovel", 0.8f},
};

constexpr double kPlate = kPlateM;

}  // namespace

const char* biomeName(Biome b) { return kBiomeNames[std::min(int(b), kBiomeCount - 1)]; }
const char* biomeId(Biome b) { return kBiomeIds[std::min(int(b), kBiomeCount - 1)]; }
bool biomeFromId(const std::string& id, Biome& out) {
  for (int i = 0; i < kBiomeCount; ++i)
    if (id == kBiomeIds[i]) {
      out = Biome(i);
      return true;
    }
  return false;
}

const MatInfo& matInfo(Mat m) { return kMats[std::min(int(m), kMatCount - 1)]; }
bool matFromId(const std::string& id, Mat& out) {
  for (int i = 0; i < kMatCount; ++i)
    if (id == kMats[i].id) {
      out = Mat(i);
      return true;
    }
  return false;
}

// ---- Features -------------------------------------------------------------------------------------------------------

int FeatureLibrary::find(const std::string& id) const {
  for (std::size_t i = 0; i < defs_.size(); ++i)
    if (defs_[i].id == id) return int(i);
  return -1;
}

bool FeatureLibrary::load(const std::string& path, std::string& errors) {
  json::Document doc;
  if (!doc.loadFile(path, errors)) return false;
  {
    const std::size_t slash = path.find_last_of("/\\");
    const std::string dir = slash == std::string::npos ? std::string("topo") : path.substr(0, slash) + "/topo";
    if (!topo_.load(dir, errors)) return false;
  }
  defs_.clear();
  bool ok = true;
  for (json::Value f : doc.root().get("features").items()) {
    FeatureDef d;
    d.id = f.str("id");
    d.name = f.str("name", d.id);
    if (d.id.empty()) {
      errors += path + ": a feature has no id\n";
      ok = false;
      continue;
    }
    auto seasons = [&](json::Value v, std::uint8_t& out) {
      if (!v.isArray()) return;
      out = 0;
      static const char* const kNames[4] = {"spring", "summer", "autumn", "winter"};
      for (json::Value n : v.items()) {
        const std::string name(n.asString());
        bool known = false;
        for (int i = 0; i < 4; ++i)
          if (name == kNames[i]) {
            out |= std::uint8_t(1 << i);
            known = true;
          }
        if (!known) {
          errors += path + ": feature " + d.id + " names an unknown season '" + name + "'\n";
          ok = false;
        }
      }
    };
    for (json::Value m : f.get("models").items()) {
      FeatureModel fm;
      fm.mesh = m.str("mesh");
      fm.leaves = m.get("leaves").asBool(false);
      seasons(m.get("seasons"), fm.seasons);
      std::int64_t c[3] = {200, 200, 200};
      m.get("color").ints(c, 3);
      fm.r = std::uint8_t(c[0]);
      fm.g = std::uint8_t(c[1]);
      fm.b = std::uint8_t(c[2]);
      d.models.push_back(fm);
    }
    d.scaleMin = float(f.number("scaleMin", 1));
    d.scaleMax = float(f.number("scaleMax", d.scaleMin));
    d.radius = float(f.number("radius", 0.3));
    d.height = float(f.number("height", 1));
    d.onWater = f.get("onWater").asBool(false);
    {
      const std::string fol = f.str("foliage", "evergreen");
      if (fol == "deciduous") d.foliage = Foliage::Deciduous;
      else if (fol == "withers") d.foliage = Foliage::Withers;
      else if (fol != "evergreen") {
        errors += path + ": feature " + d.id + " has unknown foliage '" + fol + "'\n";
        ok = false;
      }
    }
    json::Value dens = f.get("density");
    for (int b = 0; b < kBiomeCount; ++b) d.density[b] = float(dens.number(kBiomeIds[b], 0));
    for (const std::string& key : dens.keys()) {
      Biome b;
      if (!biomeFromId(key, b)) {
        errors += path + ": feature " + d.id + " names an unknown biome '" + key + "'\n";
        ok = false;
      }
    }
    json::Value h = f.get("harvest");
    d.tool = h.str("tool", "hand");
    d.tier = int(h.integer("tier", 0));
    d.seconds = float(h.number("seconds", 2));
    d.regrowDays = float(h.number("regrowDays", 0));
    d.mineral = f.get("mineral").asBool(d.tool == "pick");
    d.crop = f.get("crop").asBool(false);
    for (json::Value dr : h.get("drops").items()) {
      FeatureDrop fd;
      fd.item = dr.str("item");
      fd.min = int(dr.integer("min", 1));
      fd.max = int(dr.integer("max", fd.min));
      seasons(dr.get("seasons"), fd.seasons);
      d.drops.push_back(fd);
    }
    if (find(d.id) >= 0) {
      errors += path + ": feature " + d.id + " is defined twice\n";
      ok = false;
      continue;
    }
    defs_.push_back(std::move(d));
  }
  return ok;
}

// ---- Terrain ------------------------------------------------------------------------------------------------------

WorldGen::WorldGen(WorldSettings settings, const FeatureLibrary* features) : s_(settings), features_(features) {
  s_.sizeKm = std::clamp(s_.sizeKm, 1, 32);
  s_.hills = std::clamp(s_.hills, 0.0f, 3.0f);
  std::uint32_t hb = 0;
  std::memcpy(&hb, &s_.hills, sizeof hb);
  std::uint32_t lb = 0;
  std::memcpy(&lb, &s_.landAmount, sizeof lb);
  dropKey_ = noise::mix64(s_.seed ^ noise::mix64(std::uint64_t(hb) << 16 ^ std::uint64_t(s_.sizeKm) ^
                                                 std::uint64_t(s_.generatorVersion) << 48) ^
                          noise::mix64(std::uint64_t(lb) + 77));
}

bool WorldGen::infinite() const { return s_.generatorVersion >= 3; }

std::int64_t WorldGen::halfCells() const {
  return std::int64_t((infinite() ? kBorderKm * 1000.0 : s_.sizeKm * 500.0) / kCellM);
}

double WorldGen::coldness(double mx, double mz) const {
  if (s_.generatorVersion >= 4) {
    const double sc = s_.generatorVersion >= 5 ? kClimateScale5 : kClimateScale4;
    const double n = noise::fbm(s_.seed, kClimate4, mx / sc, mz / sc, 3);
    return std::clamp(0.5 * std::erfc(-n / (kClimateSpread * 1.4142135623730951)), 0.0, 1.0);
  }
  if (infinite()) {
    // Broad regions kilometres across, as much land at each coldness as the old latitudes gave: the noise is mapped
    // through its own distribution so it comes out even from 0 to 1.
    const double n = noise::fbm(s_.seed, kClimate, mx / kClimateScale, mz / kClimateScale, 3);
    return std::clamp(0.5 * std::erfc(-n / (kClimateSpread * 1.4142135623730951)), 0.0, 1.0);
  }
  return std::min(1.0, std::fabs(mz) / (s_.sizeKm * 500.0));
}

double WorldGen::baseTemperature(double mx, double mz) const {
  const double c = coldness(mx, mz);
  if (s_.generatorVersion >= 4) {
    // Version 4: the same curve, with only a broad wobble, so the climate changes over kilometres, not metres.
    return 30.0 - 52.0 * (0.6 * c + 0.4 * std::pow(c, 8)) +
           noise::fbm(s_.seed, kTemp4, mx / 3000.0, mz / 3000.0, 2) * 3.0;
  }
  const double wobble = noise::fbm(s_.seed, kTemp, mx / 900.0, mz / 900.0, 3) * 7.0;
  if (!infinite()) return 29.0 - 52.0 * std::pow(c, 1.25) + wobble;
  // Infinite worlds: the same range, but the cold comes on steeply only in the coldest tenth or so, so about a quarter
  // of the land is hot, two fifths mild, and a third taiga, tundra or ice.
  return 30.0 - 52.0 * (0.6 * c + 0.4 * std::pow(c, 8)) + wobble;
}

double WorldGen::continentV4(double mx, double mz) const {
  const std::uint64_t seed = s_.seed;
  // Sites on a jittered grid, each land or sea; the field blends them smoothly (a site counts for less the further
  // away it is, and nothing past 1.3 grid steps), so land sites side by side make one landmass. Seen through a broad
  // warp, so the shapes are free of the grid.
  const double wx = mx + noise::fbm(seed, kContinentWarp, mx / 50000.0, mz / 50000.0, 3) * 24000.0 +
                    noise::fbm(seed, kContinentWarp + 2, mx / 9000.0, mz / 9000.0, 3) * 3000.0;
  const double wz = mz + noise::fbm(seed, kContinentWarp + 1, mx / 50000.0, mz / 50000.0, 3) * 24000.0 +
                    noise::fbm(seed, kContinentWarp + 3, mx / 9000.0, mz / 9000.0, 3) * 3000.0;
  const double land = std::clamp(kLandShare + (s_.landAmount - 0.5) * 0.6, 0.0, 1.0);
  const std::int64_t ci = std::int64_t(std::floor(wx / kContinentScale));
  const std::int64_t cj = std::int64_t(std::floor(wz / kContinentScale));
  constexpr double kReach = 1.3 * kContinentScale;
  double sum = 0, weight = 0;
  for (std::int64_t j = cj - 2; j <= cj + 2; ++j)
    for (std::int64_t i = ci - 2; i <= ci + 2; ++i) {
      const std::uint64_t h = noise::hash(seed, kContinentSite, i, j);
      const double sx = (double(i) + 0.15 + 0.7 * noise::unit(h)) * kContinentScale;
      const double sz = (double(j) + 0.15 + 0.7 * noise::unit(noise::mix64(h))) * kContinentScale;
      const double d2 = ((sx - wx) * (sx - wx) + (sz - wz) * (sz - wz)) / (kReach * kReach);
      if (d2 >= 1) continue;
      const double w = (1 - d2) * (1 - d2) * (1 - d2);
      sum += w * (noise::unit(noise::mix64(h + 1)) < land ? 1.0 : -1.0);
      weight += w;
    }
  double c = weight > 0 ? 0.5 * sum / weight : -0.5;
  // Coasts: peninsulas and inland seas tens of kilometres across, bays and headlands a few, and islands offshore.
  c += noise::fbm(seed, kContinent4, mx / 20000.0, mz / 20000.0, 3) * 0.25;
  c += noise::fbm(seed, kCoast, mx / 3500.0, mz / 3500.0, 3) * 0.15;
  c += noise::fbm(seed, kIslands, mx / 400.0, mz / 400.0, 3) * 0.06;
  return c;
}

double WorldGen::moistScale() const { return s_.generatorVersion >= 5 ? kMoistScale5 : 6000.0; }
double WorldGen::mountainScale() const { return s_.generatorVersion >= 5 ? kMountainScale5 : 7000.0; }

double WorldGen::mountainMask(double mx, double mz, double c) const {
  if (s_.generatorVersion >= 4)  // broader ranges, rising a little way in from the coast
    return noise::smoothstep(0.10, 0.50, noise::fbm(s_.seed, kMountainMask4, mx / mountainScale(), mz / mountainScale(),
                                                    3)) *
           noise::smoothstep(0.02, 0.10, c);
  return noise::smoothstep(0.10, 0.50, noise::fbm(s_.seed, kMountainMask, mx / 1700.0, mz / 1700.0, 3)) *
         noise::smoothstep(0.03, 0.18, c);
}

double WorldGen::volcano(double mx, double mz) const {
  if (s_.generatorVersion >= 4) return noise::fbm(s_.seed, kVolcano4, mx / 4000.0, mz / 4000.0, 2);
  return noise::fbm(s_.seed, kVolcano, mx / 2600.0, mz / 2600.0, 2);
}

double WorldGen::elevationM(double mx, double mz, double* continentOut, double* maskOut, double* edgeOut) const {
  const std::uint64_t seed = s_.seed;
  const bool v4 = s_.generatorVersion >= 4;
  // Continents: large blobs of land; a finite world's edge sinks into ocean.
  double c;
  if (edgeOut) *edgeOut = 1e9;
  if (s_.generatorVersion >= 5) {
    c = continentV5(mx, mz, edgeOut);
  } else if (v4) {
    c = continentV4(mx, mz);
  } else {
    c = noise::fbm(seed, kContinent, mx / 1500.0, mz / 1500.0, 5, 0.55);
    c += (s_.landAmount - 0.5) * 0.5 + 0.10;
    c += noise::fbm(seed, kIslands, mx / 380.0, mz / 380.0, 3) * 0.12;  // islands and ragged coasts
  }
  if (!infinite()) {
    const double edge = std::max(std::fabs(mx), std::fabs(mz)) / (s_.sizeKm * 500.0);
    c -= noise::smoothstep(0.62, 0.98, edge) * 1.3;
  }
  const bool real = s_.generatorVersion >= 2 && features_ && !features_->topo().empty();
  double e;
  if (c < 0) {
    e = c * 48.0;  // continental shelf, then deep water
    e = std::max(e, -40.0);
  } else if (v4) {
    // The land rises gently inland and stops rising; the hills make the rest.
    e = 1.0 + std::min(c, 0.6) * 10.0 +
        noise::fbm(seed, kHills, mx / 240.0, mz / 240.0, 4) * 2.5 * std::min(1.0, c * 12.0);
  } else if (real) {
    e = 1.0 + c * 12.0 + noise::fbm(seed, kHills, mx / 240.0, mz / 240.0, 4) * 2.5 * std::min(1.0, c * 4.0);
  } else {
    e = 1.0 + c * 16.0 + noise::fbm(seed, kHills, mx / 240.0, mz / 240.0, 4) * 5.0 * std::min(1.0, c * 4.0);
  }
  // Mountain ranges where a broad mask allows, rising from land only.
  const double mask = mountainMask(mx, mz, c);
  if (real) {
    // Real hills over the land, fading out towards the coast; real ranges where the mask allows, with a little of
    // the old ridges to join them up.
    if (c > 0) e += hillsV2(mx, mz, c) * noise::smoothstep(0.0, v4 ? 0.08 : 0.2, c) * (1 - 0.6 * mask);
    if (mask > 0) {
      const double ridge = noise::ridged(seed, kRidge, mx / 430.0, mz / 430.0, 5);
      e += mask * (mountainsV2(mx, mz) + ridge * 25.0) * s_.mountains;
    }
  } else {
    const double ridge = noise::ridged(seed, kRidge, mx / 430.0, mz / 430.0, 5);
    e += mask * ridge * 115.0 * s_.mountains;
  }
  // Volcanoes: rare cones.
  const double v = volcano(mx, mz);
  if (v > 0.55 && c > 0.05) {
    const double k = noise::smoothstep(0.55, 0.75, v);
    e += k * k * 60.0;
  }
  if (continentOut) *continentOut = c;
  if (maskOut) *maskOut = mask;
  return e;
}

// ---- Real-world hills (generator version 2) ------------------------------------------------------------------------

namespace {
// The climate a drop's centre will have, roughly (as column() works it out, before height): which family suits it.
TopoFamily familyFor(std::uint64_t seed, double mx, double mz, double t, double relief) {
  const double m = noise::fbm(seed, kMoist, mx / 800.0, mz / 800.0, 4) * 0.5 + 0.5;
  if (t > 21 && m < 0.42) return relief > 0.3 ? TopoFamily::Canyon : TopoFamily::Rolling;  // desert, badlands
  if (t > 21 && m > 0.62) return relief > 0.5 ? TopoFamily::Karst : TopoFamily::Hills;     // jungle
  if (relief < 0.33) return TopoFamily::Rolling;
  if (relief < 0.68) return TopoFamily::Hills;
  return TopoFamily::Highlands;
}

// A small cache per thread: neighbouring columns ask about the same few drops (terrain is meshed on worker threads).
// A drop's slot comes from where it is on its grid (8 x 8 per layer), so the drops one column blends never push each
// other out.
struct DropCache {
  struct Slot {
    std::uint64_t key = ~0ull, seed = 0;
    const void* gen = nullptr;
    TopoDrop drop;
  };
  std::array<Slot, 128> slots;
};
thread_local DropCache t_drops;

template <class Make>
TopoDrop cachedDrop(const void* gen, std::uint64_t seed, std::uint64_t layer, std::int64_t i, std::int64_t j, Make&& make) {
  const std::uint64_t key = (std::uint64_t(std::uint32_t(i)) << 32 | std::uint32_t(j)) ^ (layer << 62);
  const std::size_t slot = std::size_t((layer & 1) << 6 | (std::uint64_t(i) & 7) << 3 | (std::uint64_t(j) & 7));
  DropCache::Slot& s = t_drops.slots[slot];
  if (s.key == key && s.seed == seed && s.gen == gen) return s.drop;
  s.key = key;
  s.seed = seed;
  s.gen = gen;
  s.drop = make();
  return s.drop;
}

// Version 4: the family suits the region's biome.
TopoFamily familyForBiome(Biome b, double relief) {
  switch (b) {
    case Biome::Desert:
    case Biome::Badlands: return relief > 0.3 ? TopoFamily::Canyon : TopoFamily::Rolling;
    case Biome::Jungle: return relief > 0.5 ? TopoFamily::Karst : TopoFamily::Hills;
    case Biome::Swamp:
    case Biome::TropicalCoast: return TopoFamily::Rolling;
    default: break;
  }
  if (relief < 0.33) return TopoFamily::Rolling;
  if (relief < 0.68) return TopoFamily::Hills;
  return TopoFamily::Highlands;
}

// Version 4's biome regions, a thousand per thread: a column looks at the 25 around it, and its neighbours at the
// same ones. A region's slot comes from where it is on the grid (32 x 32), so those 25 never push each other out.
struct RegionCache {
  struct Slot {
    std::uint64_t key = ~0ull, gen = 0;
    Biome biome = Biome::Grasslands;
  };
  std::array<Slot, 1024> slots;
};
thread_local RegionCache t_regions;

TopoDrop makeDrop(const TopoLibrary& lib, const std::vector<int>& choices, std::uint64_t h, double spacing,
                  double height) {
  TopoDrop d;
  if (choices.empty()) return d;
  d.patch = choices[std::size_t(noise::mix64(h) % choices.size())];
  const TopoPatch& p = lib.patches()[std::size_t(d.patch)];
  d.turn = int(noise::mix64(h + 1) & 7);
  // The footprint takes a quarter of the patch across (so a real hill a kilometre wide is about 300 m here), its
  // centre anywhere that keeps it inside.
  d.radiusPx = p.size * 0.125 * (spacing / 520.0);
  const double slack = p.size * 0.5 - d.radiusPx - 1;
  d.u = p.size * 0.5 + (noise::unit(noise::mix64(h + 2)) * 2 - 1) * slack;
  d.v = p.size * 0.5 + (noise::unit(noise::mix64(h + 3)) * 2 - 1) * slack;
  d.amplitude = height * (0.75 + 0.5 * noise::unit(noise::mix64(h + 4)));
  topoFitDrop(lib, d);
  // A window that's nearly flat in a hilly patch stays fairly flat, not stretched into cliffs.
  const double span = d.hi - d.lo;
  if (span < 0.25) d.amplitude *= span / 0.25;
  return d;
}
}  // namespace

TopoDrop WorldGen::hillDrop(std::int64_t i, std::int64_t j) const {
  return cachedDrop(features_, dropKey_, 0, i, j, [&] {
    const double mx = double(i) * kHillSpacing, mz = double(j) * kHillSpacing;
    const double relief = std::clamp(noise::fbm(s_.seed, kRelief, mx / 2400.0, mz / 2400.0, 3) * 0.75 + 0.5, 0.0, 1.0);
    const TopoFamily f = s_.generatorVersion >= 4 ? familyForBiome(region(mx, mz).biome, relief)
                                                  : familyFor(s_.seed, mx, mz, baseTemperature(mx, mz), relief);
    const TopoLibrary& lib = features_->topo();
    const std::vector<int>& pool = lib.family(f).empty() ? lib.family(TopoFamily::Hills) : lib.family(f);
    const double height = kFamilyHeight[int(f)] * (0.6 + 0.8 * relief) * s_.hills;
    return makeDrop(lib, pool, noise::hash(s_.seed, kHillDrop, i, j), kHillSpacing, height);
  });
}

TopoDrop WorldGen::mountainDrop(std::int64_t i, std::int64_t j) const {
  return cachedDrop(features_, dropKey_, 1, i, j, [&] {
    const TopoLibrary& lib = features_->topo();
    return makeDrop(lib, lib.family(TopoFamily::Mountains), noise::hash(s_.seed, kMountainDrop, i, j), kMountainSpacing,
                    kFamilyHeight[int(TopoFamily::Mountains)]);
  });
}

double WorldGen::hillsV2(double mx, double mz, double) const {
  return topoLayer(features_->topo(), mx, mz, kHillSpacing, [&](std::int64_t i, std::int64_t j) { return hillDrop(i, j); });
}

double WorldGen::mountainsV2(double mx, double mz) const {
  return topoLayer(features_->topo(), mx, mz, kMountainSpacing,
                   [&](std::int64_t i, std::int64_t j) { return mountainDrop(i, j); });
}

const TopoPatch* WorldGen::topoAt(double mx, double mz) const {
  if (s_.generatorVersion < 2 || !features_ || features_->topo().empty()) return nullptr;
  double mask = 0, c = 0;
  elevationM(mx, mz, &c, &mask);
  if (c < 0) return nullptr;
  const bool mountain = mask > 0.4;
  const double sp = mountain ? kMountainSpacing : kHillSpacing;
  const std::int64_t i = std::int64_t(std::llround(mx / sp)), j = std::int64_t(std::llround(mz / sp));
  const TopoDrop d = mountain ? mountainDrop(i, j) : hillDrop(i, j);
  return d.patch < 0 ? nullptr : &features_->topo().patches()[std::size_t(d.patch)];
}

// ---- Biome regions (generator version 4) ---------------------------------------------------------------------------

Biome WorldGen::regionBiome(std::int64_t i, std::int64_t j, double sx, double sz) const {
  const std::uint64_t seed = s_.seed;
  const std::uint64_t h = noise::hash(seed, kRegion, i, j);
  const double c = continentAt(sx, sz);
  if (volcano(sx, sz) > 0.58 && c > 0.05) return Biome::Volcanic;
  if (mountainMask(sx, sz, c) > 0.45) return Biome::Mountains;
  // The climate where the region's site is, nudged a little either way so neighbours don't all agree.
  const double t = baseTemperature(sx, sz) + (noise::unit(h) * 2 - 1) * 2.0;
  double m = noise::fbm(seed, kMoist4, sx / moistScale(), sz / moistScale(), 3) * 0.9 + 0.5;
  m += (noise::unit(noise::mix64(h)) * 2 - 1) * 0.08 + 0.12 * (1.0 - noise::smoothstep(0.0, 0.15, c));
  if (t < -8) return Biome::Arctic;
  if (t < 0) return Biome::Tundra;
  if (t < 7) return Biome::Taiga;
  if (t > 21) {
    if (c < 0.06) return Biome::TropicalCoast;
    if (m > 0.62) return Biome::Jungle;
    if (m > 0.42) return Biome::Savannah;
    const double bs = s_.generatorVersion >= 5 ? kBadlandsScale5 : 5000.0;
    return noise::fbm(seed, kBadlands4, sx / bs, sz / bs, 2) > 0.1 ? Biome::Badlands : Biome::Desert;
  }
  if (m > 0.72 && c < 0.15) return Biome::Swamp;
  if (m > 0.46) return Biome::TemperateForest;
  return Biome::Grasslands;
}

WorldGen::Region WorldGen::region(double mx, double mz) const {
  Region r;
  if (s_.generatorVersion < 4) {
    r.biome = column(std::int64_t(std::floor(mx / kCellM)), std::int64_t(std::floor(mz / kCellM))).biome;
    return r;
  }
  const std::uint64_t seed = s_.seed;
  // The regions are the cells around sites on a jittered grid (the nearest site wins), seen through a gentle warp so
  // their borders wander instead of running straight. The warp is kept gentle enough never to fold, which would
  // leave scraps of a region inside another.
  const double wx = mx + noise::fbm(seed, kWarp, mx / 2200.0, mz / 2200.0, 2) * 450.0 +
                    noise::fbm(seed, kWarp + 2, mx / 400.0, mz / 400.0, 2) * 40.0;
  const double wz = mz + noise::fbm(seed, kWarp + 1, mx / 2200.0, mz / 2200.0, 2) * 450.0 +
                    noise::fbm(seed, kWarp + 3, mx / 400.0, mz / 400.0, 2) * 40.0;
  const std::int64_t ci = std::int64_t(std::floor(wx / kRegionSpacing));
  const std::int64_t cj = std::int64_t(std::floor(wz / kRegionSpacing));
  // The sites themselves are cheap (a hash each); a site's biome is not, so it is only worked out (or found in the
  // cache) for the nearest site and for neighbours whose border is close enough to matter.
  struct Site {
    double x, z, d2;
    std::int64_t i, j;
  };
  std::array<Site, 25> sites;
  int n = 0, best = 0;
  for (std::int64_t j = cj - 2; j <= cj + 2; ++j)
    for (std::int64_t i = ci - 2; i <= ci + 2; ++i) {
      const std::uint64_t h = noise::hash(seed, kRegionSite, i, j);
      const double x = (double(i) + 0.15 + 0.7 * noise::unit(h)) * kRegionSpacing;
      const double z = (double(j) + 0.15 + 0.7 * noise::unit(noise::mix64(h))) * kRegionSpacing;
      sites[std::size_t(n)] = {x, z, (x - wx) * (x - wx) + (z - wz) * (z - wz), i, j};
      if (sites[std::size_t(n)].d2 < sites[std::size_t(best)].d2) best = n;
      ++n;
    }
  auto biomeOf = [&](const Site& st) {
    const std::uint64_t key = std::uint64_t(std::uint32_t(st.i)) << 32 | std::uint32_t(st.j);
    RegionCache::Slot& slot = t_regions.slots[
        std::size_t((std::uint64_t(st.i) & 31) << 5 | (std::uint64_t(st.j) & 31))];
    if (slot.key != key || slot.gen != dropKey_) {
      slot.key = key;
      slot.gen = dropKey_;
      slot.biome = regionBiome(st.i, st.j, st.x, st.z);
    }
    return slot.biome;
  };
  const Site& b = sites[std::size_t(best)];
  r.i = b.i;
  r.j = b.j;
  r.biome = biomeOf(b);
  // How far to the nearest region of another biome: the distance to the line halfway between the two sites. Only
  // borders within kEdgeFade matter; past that, the edge is just "far".
  for (const Site& o : sites) {
    if (&o == &b) continue;
    const double sep = std::hypot(o.x - b.x, o.z - b.z);
    if (sep <= 0) continue;
    const double d = (o.d2 - b.d2) / (2.0 * sep);
    if (d < kEdgeFade && d < r.edge && biomeOf(o) != r.biome) r.edge = d;
  }
  return r;
}

Column WorldGen::columnV4(std::int64_t x, std::int64_t z) const {
  const std::uint64_t seed = s_.seed;
  const double mx = (double(x) + 0.5) * kCellM, mz = (double(z) + 0.5) * kCellM;
  const bool v5 = s_.generatorVersion >= 5;
  double c = 0, mask = 0, edge = 1e9;
  double e = elevationM(mx, mz, &c, &mask, &edge);
  const Region reg = region(mx, mz);
  // Version 5: rivers cut to sea level in their valleys, and deltas lay low, flat land out into the sea.
  River riv;
  const double cut = v5 && e > -15.0 ? carveRivers(mx, mz, edge, mask, &riv) : 1e9;  // (no river or delta out at sea)
  auto deltaFlat = [&](double h) {
    return riv.delta > 0 ? h + (riv.deltaLevel - h) * riv.delta * (1.0 - noise::smoothstep(3.5, 6.0, h)) : h;
  };

  const double t = baseTemperature(mx, mz) - std::max(0.0, e) * 0.16;  // colder higher up
  double m = noise::fbm(seed, kMoist4, mx / moistScale(), mz / moistScale(), 3) * 0.9 + 0.5;
  m = std::clamp(m + 0.12 * (1.0 - noise::smoothstep(0.0, 0.15, c)), 0.0, 1.0);

  Column col;
  col.temperature = float(t);
  col.moisture = float(m);
  // The whole region has one biome; only the sea is decided column by column (a river is the land's).
  const Biome b = (v5 ? deltaFlat(e) : e) < -1.2 ? Biome::Ocean : reg.biome;
  col.biome = b;

  // A region's own shaping fades in from its border, so neighbours meet without a step.
  const double inside = noise::smoothstep(0.0, kEdgeFade, reg.edge);
  e += noise::gradient(seed, kDetail, mx / 18.0, mz / 18.0) * 0.35;
  if (b == Biome::Swamp) e += (0.3 + (e - 0.3) * 0.25 - e) * inside;                             // low and flat
  if (b == Biome::Desert) e += noise::ridged(seed, kDetail + 1, mx / 60.0, mz / 60.0, 2) * 3.0 * inside;  // dunes
  if (v5) {
    e = deltaFlat(e);
    // The river cuts in: a smooth minimum, so the valley's walls meet the land without a crease.
    const double k = 2.0, hk = std::max(k - std::fabs(e - cut), 0.0) / k;
    e = std::min(e, cut) - hk * hk * k * 0.25;
  }
  col.height = std::int32_t(std::floor(e / kPlate));
  const bool riverBed = v5 && riv.bank < 0 && e < 0.1 && b != Biome::Ocean;
  const bool marsh = v5 && !riverBed && b != Biome::Ocean && riv.delta > 0.5 && e < 0.8 && t > 0;

  switch (b) {
    case Biome::Ocean: col.surface = e < -12 ? Mat::Gravel : Mat::Sand; col.sub = Mat::Sand; break;
    case Biome::TropicalCoast:
      col.surface = e < 2.5 ? Mat::Sand : Mat::Grass;
      col.sub = e < 2.5 ? Mat::Sand : Mat::Dirt;
      break;
    case Biome::Grasslands: col.surface = Mat::Grass; break;
    case Biome::TemperateForest: col.surface = Mat::ForestGrass; break;
    case Biome::Desert: col.surface = Mat::Sand; col.sub = Mat::Sand; col.subDepth = 12; break;
    case Biome::Jungle: col.surface = Mat::JungleGrass; break;
    case Biome::Savannah: col.surface = Mat::DryGrass; break;
    case Biome::Taiga: col.surface = Mat::ForestGrass; break;
    case Biome::Tundra: col.surface = Mat::Moss; col.sub = Mat::Gravel; break;
    case Biome::Arctic: col.surface = Mat::Snow; col.sub = Mat::Snow; col.subDepth = 6; break;
    case Biome::Mountains:
      if (e < 12 && mask < 0.35) {  // meadows in the valleys and foothills
        col.surface = t < 0 ? Mat::Moss : Mat::Grass;
      } else {
        col.surface = (t < -2 || e > 75) ? Mat::Snow : Mat::Stone;
        col.sub = Mat::Stone;
        col.subDepth = 2;
      }
      break;
    case Biome::Swamp: col.surface = Mat::Mud; col.sub = Mat::Mud; break;
    case Biome::Badlands: col.surface = Mat::RedRock; col.sub = Mat::RedRock; col.subDepth = 20; break;
    case Biome::Volcanic: col.surface = Mat::Basalt; col.sub = Mat::Basalt; col.subDepth = 20; break;
    default: break;
  }
  // Beaches along the sea, and sand or gravel under shallow water.
  const bool shore = b != Biome::Ocean && b != Biome::Swamp && b != Biome::Volcanic && b != Biome::TropicalCoast &&
                     b != Biome::Arctic && !marsh;
  if (shore && (e < 0 || (e < 1.0 && c < 0.1))) {
    col.surface = col.sub = t < 2 ? Mat::Gravel : Mat::Sand;
    col.subDepth = 4;
  }
  // Clay banks by fresh, mild water's edge.
  if (b != Biome::Ocean && e > -0.5 && e < 2.2 && m > 0.5 && t > 2 && c > 0.1 &&
      noise::fbm(seed, kClay, mx / 40.0, mz / 40.0, 2) > 0.15) {
    col.surface = Mat::Clay;
    col.sub = Mat::Clay;
  }
  // Steep mountainsides show rock.
  if (b != Biome::Mountains && mask > 0.3 && e > 20 && col.surface != Mat::Snow) col.surface = Mat::Stone;
  if (riverBed) {
    // Gravel in cold rivers, mud in swampy and jungle ones and through deltas, sand in the rest.
    col.surface = col.sub = t < 2                                                        ? Mat::Gravel
                            : (b == Biome::Swamp || b == Biome::Jungle || riv.delta > 0.4) ? Mat::Mud
                                                                                         : Mat::Sand;
    col.subDepth = 3;
  } else if (marsh) {
    // A delta's marsh: mud with patches of the land's own ground.
    if (noise::fbm(seed, kClay + 1, mx / 70.0, mz / 70.0, 2) > -0.1) {
      col.surface = Mat::Mud;
      col.sub = Mat::Mud;
    }
  } else if (v5 && riv.bank < 2.5 && e < 0.9 && b != Biome::Ocean && b != Biome::Swamp && b != Biome::Volcanic) {
    col.surface = col.sub = t < 2 ? Mat::Gravel : Mat::Sand;  // a little beach on the bank
    col.subDepth = 3;
  }
  return col;
}

Column WorldGen::column(std::int64_t x, std::int64_t z) const {
  if (s_.generatorVersion >= 4) return columnV4(x, z);
  const std::uint64_t seed = s_.seed;
  const double mx = (double(x) + 0.5) * kCellM, mz = (double(z) + 0.5) * kCellM;
  double c = 0, mask = 0;
  double e = elevationM(mx, mz, &c, &mask);

  // Climate. A finite world's latitude runs along Z: warm in the middle of the map, cold towards both ends. An
  // infinite world has broad warm and cold regions instead.
  double t = baseTemperature(mx, mz);
  t -= std::max(0.0, e) * 0.16;  // colder higher up (exaggerated so a mountain gets a snow cap)
  double m = noise::fbm(seed, kMoist, mx / 800.0, mz / 800.0, 4) * 0.5 + 0.5;
  m += 0.18 * (1.0 - noise::smoothstep(0.0, 0.25, c));  // wetter near the sea
  m = std::clamp(m, 0.0, 1.0);
  const double vol = noise::fbm(seed, kVolcano, mx / 2600.0, mz / 2600.0, 2);

  Column col;
  col.temperature = float(t);
  col.moisture = float(m);
  Biome b;
  if (e < -1.2) b = Biome::Ocean;
  else if (vol > 0.6 && c > 0.05) b = Biome::Volcanic;
  else if (e < 1.6 && c < 0.07) b = t > 19 ? Biome::TropicalCoast : (t < -8 ? Biome::Arctic : Biome::Grasslands);
  else if (mask > 0.45 && e > 32) b = Biome::Mountains;
  else if (t < -8) b = Biome::Arctic;
  else if (t < 0) b = Biome::Tundra;
  else if (t < 7) b = Biome::Taiga;
  else if (t > 21) {
    if (m > 0.62) b = Biome::Jungle;
    else if (m > 0.42) b = Biome::Savannah;
    else if (noise::fbm(seed, kBadlands, mx / 700.0, mz / 700.0, 3) > 0.12) b = Biome::Badlands;
    else b = Biome::Desert;
  } else if (m > 0.68 && e < 7) b = Biome::Swamp;
  else if (m > 0.46) b = Biome::TemperateForest;
  else b = Biome::Grasslands;
  col.biome = b;

  // Small detail so flat land isn't perfectly flat.
  e += noise::gradient(seed, kDetail, mx / 18.0, mz / 18.0) * 0.35;
  if (b == Biome::Swamp) e = 0.3 + (e - 0.3) * 0.25;  // swamps are low and flat
  if (b == Biome::Desert) e += noise::ridged(seed, kDetail + 1, mx / 60.0, mz / 60.0, 2) * 3.0;  // dunes
  col.height = std::int32_t(std::floor(e / kPlate));

  switch (b) {
    case Biome::Ocean: col.surface = e < -12 ? Mat::Gravel : Mat::Sand; col.sub = Mat::Sand; break;
    case Biome::TropicalCoast: col.surface = Mat::Sand; col.sub = Mat::Sand; break;
    case Biome::Grasslands: col.surface = e < 1.2 ? Mat::Sand : Mat::Grass; col.sub = e < 1.2 ? Mat::Sand : Mat::Dirt; break;
    case Biome::TemperateForest: col.surface = Mat::ForestGrass; break;
    case Biome::Desert: col.surface = Mat::Sand; col.sub = Mat::Sand; col.subDepth = 12; break;
    case Biome::Jungle: col.surface = Mat::JungleGrass; break;
    case Biome::Savannah: col.surface = Mat::DryGrass; break;
    case Biome::Taiga: col.surface = Mat::ForestGrass; break;
    case Biome::Tundra: col.surface = Mat::Moss; col.sub = Mat::Gravel; break;
    case Biome::Arctic: col.surface = Mat::Snow; col.sub = Mat::Snow; col.subDepth = 6; break;
    case Biome::Mountains:
      col.surface = (t < -2 || e > 75) ? Mat::Snow : Mat::Stone;
      col.sub = Mat::Stone;
      col.subDepth = 2;
      break;
    case Biome::Swamp: col.surface = Mat::Mud; col.sub = Mat::Mud; break;
    case Biome::Badlands: col.surface = Mat::RedRock; col.sub = Mat::RedRock; col.subDepth = 20; break;
    case Biome::Volcanic: col.surface = Mat::Basalt; col.sub = Mat::Basalt; col.subDepth = 20; break;
    default: break;
  }
  // Clay banks by fresh, mild water's edge.
  if (b != Biome::Ocean && e > -0.5 && e < 2.2 && m > 0.5 && t > 2 &&
      noise::fbm(seed, kClay, mx / 40.0, mz / 40.0, 2) > 0.15) {
    col.surface = Mat::Clay;
    col.sub = Mat::Clay;
  }
  // Steep mountainsides show rock.
  if (b != Biome::Mountains && mask > 0.3 && e > 20 && col.surface != Mat::Snow) col.surface = Mat::Stone;
  return col;
}

void WorldGen::features(std::int64_t cx, std::int64_t cz, std::vector<Feature>& out) const {
  if (!features_ || features_->defs().empty()) return;
  constexpr std::int64_t G = 6;  // grid cell: 6 x 6 columns (1.8 m)
  const std::int64_t x0 = cx * kChunkCells, z0 = cz * kChunkCells;
  const std::int64_t lim = halfCells();
  const double area = double(G * G) * kCellM * kCellM;  // square metres per grid cell
  const auto& defs = features_->defs();
  for (std::int64_t gz = floorDiv(z0, G); gz * G < z0 + kChunkCells; ++gz)
    for (std::int64_t gx = floorDiv(x0, G); gx * G < x0 + kChunkCells; ++gx) {
      const std::uint64_t h = noise::hash(s_.seed, kFeatureJitter, gx, gz);
      const std::int64_t fx = gx * G + std::int64_t(h % G), fz = gz * G + std::int64_t((h >> 8) % G);
      if (fx < x0 || fx >= x0 + kChunkCells || fz < z0 || fz >= z0 + kChunkCells) continue;
      if (std::llabs(fx) > lim || std::llabs(fz) > lim) continue;
      const Column col = column(fx, fz);
      // Pick at most one feature: each has a chance (its density for this biome) of taking the grid cell.
      double roll = noise::unit(noise::hash(s_.seed, kFeature, gx, gz));
      int chosen = -1;
      for (std::size_t i = 0; i < defs.size(); ++i) {
        const FeatureDef& d = defs[i];
        if (col.height <= 0 && !d.onWater) continue;
        if (col.height < -3) continue;  // nothing on the sea floor
        double dens = d.density[int(col.biome)];
        dens *= d.mineral ? s_.resourceAbundance : s_.vegetation;
        const double p = dens * area / 100.0;
        if (roll < p) {
          chosen = int(i);
          break;
        }
        roll -= p;
      }
      if (chosen < 0) continue;
      // Not on a cliff: the ground around must be within a brick's height.
      const Column n1 = column(fx + 1, fz), n2 = column(fx, fz + 1);
      if (std::abs(n1.height - col.height) > 3 || std::abs(n2.height - col.height) > 3) continue;
      const FeatureDef& d = defs[std::size_t(chosen)];
      Feature f;
      f.id = (std::uint64_t(std::uint32_t(gx)) << 32) | std::uint32_t(gz);
      f.def = std::uint16_t(chosen);
      f.x = (double(fx) + 0.5) * kCellM;
      f.z = (double(fz) + 0.5) * kCellM;
      f.y = double(std::max(col.height, 0)) * kPlateM;
      f.biome = col.biome;
      f.temperature = col.temperature;
      const std::uint64_t h2 = noise::mix64(h);
      f.yaw = float(noise::unit(h2) * 6.283185307179586);
      f.scale = d.scaleMin + float(noise::unit(noise::mix64(h2))) * (d.scaleMax - d.scaleMin);
      out.push_back(f);
    }
}

bool WorldGen::goodSpawn(std::int64_t x, std::int64_t z, bool mildOnly) const {
  // Version 5: the sea, the shore and steep ground are ruled out first, cheaply (a column's rivers take a while to work
  // out the first time).
  if (s_.generatorVersion >= 5) {
    const double mx = (double(x) + 0.5) * kCellM, mz = (double(z) + 0.5) * kCellM;
    if (continentAt(mx, mz) < 0.01) return false;
    const double e = elevationM(mx, mz);
    if (e < 1.5) return false;
    for (int d = -1; d <= 1; d += 2)
      if (std::fabs(elevationM(mx + d * 3 * kCellM, mz) - e) > 0.5 || std::fabs(elevationM(mx, mz + d * 3 * kCellM) - e) > 0.5)
        return false;
  }
  const Column c = column(x, z);
  if (c.biome == Biome::Ocean || c.height < 12) return false;  // dry land, above the beach
  if (mildOnly && c.biome != Biome::Grasslands && c.biome != Biome::TemperateForest && c.biome != Biome::Savannah)
    return false;
  for (int d = -3; d <= 3; d += 3)
    for (int e = -3; e <= 3; e += 3)
      if (std::abs(column(x + d, z + e).height - c.height) > 2) return false;
  return true;
}

void WorldGen::findSpawn(std::int64_t& x, std::int64_t& z) const {
  if (infinite()) {
    // Anywhere on dry, gentle land, in whatever biome the seed lands on: points scattered over a wide square until
    // one is good (so every biome gets its share, not just coasts).
    for (std::int64_t i = 0; i < 4000; ++i) {
      // From version 4 the square widens as the tries go, so a start out at sea still finds a continent (version 5's
      // oceans can be hundreds of kilometres across).
      const double grow = s_.generatorVersion >= 5 ? 40.0 : s_.generatorVersion >= 4 ? 400.0 : 0.0;
      const double range = (grow > 0 ? 12000.0 * (1.0 + double(i) / grow) : 12000.0) / kCellM;
      const std::uint64_t h = noise::hash(s_.seed, kSpawn, i, 0);
      const std::int64_t cx = std::int64_t((noise::unit(h) * 2 - 1) * range);
      const std::int64_t cz = std::int64_t((noise::unit(noise::mix64(h)) * 2 - 1) * range);
      if (!goodSpawn(cx, cz, false)) continue;
      x = cx;
      z = cz;
      return;
    }
  }
  // Walk a spiral out from the middle until we find mild, dry, gentle ground.
  const double step = 30.0 / kCellM;
  for (int ring = 0; ring < 120; ++ring) {
    const int n = std::max(1, ring * 8);
    for (int i = 0; i < n; ++i) {
      const double a = 6.283185307179586 * i / n;
      const std::int64_t cx = std::int64_t(std::cos(a) * ring * step), cz = std::int64_t(std::sin(a) * ring * step);
      if (!goodSpawn(cx, cz, !infinite())) continue;
      x = cx;
      z = cz;
      return;
    }
  }
  x = z = 0;
}

}  // namespace pb::world
