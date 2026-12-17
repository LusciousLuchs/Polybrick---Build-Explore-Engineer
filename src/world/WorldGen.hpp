// World generation: a pure function of (seed, settings, generator version, position). See docs/ARCHITECTURE.md
// section 9 and docs/SURVIVAL_SPEC.md sections 1 and 2.
//
// Terrain is a field of cells on the lattice, one stud across (0.30 m) and one plate tall (0.12 m). Generation gives
// each column a height (in plates; sea level is 0), a surface material and the material under it, from:
//   1. continents and oceans (low-frequency noise: from version 4, landmasses tens of kilometres across with seas
//      between; finite worlds from before version 3 have an ocean ring at the edge),
//   2. hills and mountain ranges: from generator version 2, patches of real-world elevation (world/Topo.hpp) scattered
//      over the land by climate and a relief field; version 1 worlds keep their noise hills and ridged ranges,
//   3. climate: temperature from broad warm and cold regions (version 3; latitude before) and height, moisture from
//      noise and nearness to the sea,
//   4. a biome from the climate, so neighbouring biomes make sense together. From version 4 the land is cut into
//      regions about 1.5 km across, each with one biome (so no small patches); before, each column had its own.
// Then natural features (trees, bushes, rocks, ore outcrops) are scattered on a jittered grid by biome.
// From version 5 continents have open sea all round them (a strait wherever two come close), and rivers run from their
// middles to the sea, building deltas where they reach it (world/Plates.cpp).
// Not yet: caves, settlements, weather (later slices).
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "core/Lattice.hpp"
#include "world/Topo.hpp"

namespace pb::world {

// 5: continents with open sea between them, rivers and deltas (0.16); 4: continents, biome regions (0.15.1);
// 3: infinite worlds, climate regions from noise (0.15); 2: real-world hills (0.11); 1: noise only
inline constexpr int kGeneratorVersion = 5;
inline constexpr int kChunkCells = 32;        // columns per chunk side (9.6 m)
inline constexpr double kCellM = pb::kStudM;   // a cell: one stud across, one plate (pb::kPlateM) tall

enum class Biome : std::uint8_t {
  Ocean, TropicalCoast, Grasslands, TemperateForest, Desert, Jungle, Savannah, Taiga, Tundra, Arctic, Mountains,
  Swamp, Badlands, Volcanic, Count
};
inline constexpr int kBiomeCount = int(Biome::Count);
const char* biomeName(Biome b);        // "Temperate Forest"
const char* biomeId(Biome b);          // "temperate_forest" (data files)
bool biomeFromId(const std::string& id, Biome& out);

// Terrain materials. Air is 0. The order is saved in world files: only append.
enum class Mat : std::uint8_t {
  Air, Grass, ForestGrass, DryGrass, JungleGrass, Moss, Snow, Ice, Sand, Dirt, Stone, Gravel, Clay, RedRock, Basalt,
  Mud, Tilled, TilledWet, Count
};
// Earth a hoe has turned: a plot for crops (survival), dry or watered.
inline constexpr bool tilled(Mat m) { return m == Mat::Tilled || m == Mat::TilledWet; }
inline constexpr int kMatCount = int(Mat::Count);
struct MatInfo {
  const char* id;        // "pb:grass"
  const char* name;      // "Grass"
  std::uint8_t r, g, b;
  const char* digItem;   // what digging it gives ("" for nothing)
  const char* tool;      // the tool that digs it well: "shovel" or "pick"
  float hardness;        // seconds to dig a cell by hand
};
const MatInfo& matInfo(Mat m);
bool matFromId(const std::string& id, Mat& out);

struct WorldSettings {
  std::uint64_t seed = 1;
  int sizeKm = 4;                 // generator versions 1 and 2: the world is sizeKm x sizeKm, ringed by ocean
  float resourceAbundance = 1.0f; // multiplies ore and rock density
  float vegetation = 1.0f;        // multiplies tree and bush density
  float mountains = 1.0f;         // height of mountain ranges
  float hills = 1.0f;             // height of hills, highlands, mesas and karst (generator version 2)
  float landAmount = 0.5f;        // 0 = mostly ocean and islands, 1 = mostly land
  int generatorVersion = kGeneratorVersion;
};

struct Column {
  std::int32_t height = 0;        // solid cells occupy y < height (plates); sea level is y = 0
  Mat surface = Mat::Grass;       // the top cell
  Mat sub = Mat::Dirt;            // the next subDepth cells
  std::uint8_t subDepth = 4;
  Biome biome = Biome::Grasslands;
  float temperature = 15;         // degrees C at the surface, yearly average
  float moisture = 0.5f;          // 0..1
  Mat materialAt(std::int32_t y) const {
    if (y >= height) return Mat::Air;
    if (y == height - 1) return surface;
    if (y >= height - 1 - subDepth) return sub;
    return Mat::Stone;
  }
};

// ---- Natural features (trees, bushes, rocks, ores) -------------------------------------------------------------------

// Seasons as bits, for what's only there some of the year (fruit, nuts, leaves to gather).
inline constexpr std::uint8_t kSpringBit = 1, kSummerBit = 2, kAutumnBit = 4, kWinterBit = 8, kAllSeasons = 15;
// How a plant's leaves change through the year: evergreens don't; deciduous leaves turn and fall; grass and bushes
// wither brown in the cold.
enum class Foliage : std::uint8_t { Evergreen, Deciduous, Withers };
// How a feature's leaves look today. Bare: a deciduous plant has none; a withering one is brown.
enum class LeafStage : std::uint8_t { Green, Budding, Turning, Autumn, Bare };

struct FeatureModel {
  std::string mesh;               // OBJ, relative to the game root
  std::uint8_t r = 255, g = 255, b = 255;
  bool leaves = false;            // changes with the seasons (Foliage)
  std::uint8_t seasons = kAllSeasons;  // only shown in these (berries)
};
struct FeatureDrop {
  std::string item;
  int min = 1, max = 1;
  std::uint8_t seasons = kAllSeasons;  // only given in these
};
struct FeatureDef {
  std::string id, name;
  std::vector<FeatureModel> models;   // drawn together, each in its own colour
  float scaleMin = 1, scaleMax = 1;
  float radius = 0.3f;                // metres: the solid trunk or body, for walking into it
  float height = 1.0f;                // metres
  std::array<float, kBiomeCount> density{};  // per 100 square metres, by biome
  Foliage foliage = Foliage::Evergreen;
  bool onWater = false;               // may stand in shallow water
  bool mineral = false;               // scaled by resource abundance instead of vegetation
  // Harvesting (pb_survival reads the item ids)
  std::string tool = "hand";          // "hand", "axe", "pick", "shovel"
  int tier = 0;                       // the lowest tool tier that can harvest it
  float seconds = 2;                  // time to harvest with a tier-1 tool of the right kind
  std::vector<FeatureDrop> drops;
  float regrowDays = 0;               // 0 = never comes back
  bool crop = false;                  // a growth stage of a farmed crop: never scattered; stands on a plot (survival)
};

class FeatureLibrary {
 public:
  bool load(const std::string& path, std::string& errors);
  const std::vector<FeatureDef>& defs() const { return defs_; }
  const FeatureDef& def(std::uint16_t i) const { return defs_[i]; }
  int find(const std::string& id) const;
  // Real-world terrain patches, read by load() from the topo/ folder beside the features file.
  const TopoLibrary& topo() const { return topo_; }

 private:
  std::vector<FeatureDef> defs_;
  TopoLibrary topo_;
};

struct Feature {
  std::uint64_t id = 0;               // unique in the world (from its grid cell); harvested ids are saved
  std::uint16_t def = 0;
  double x = 0, y = 0, z = 0;         // metres: where it stands (y = the ground under it)
  float yaw = 0;                      // radians
  float scale = 1;
  // The climate where it stands (its column's biome and yearly mean, C), so its look needs no ground.
  Biome biome = Biome::Grasslands;
  float temperature = 15;
  // Today's look, set by the survival world from the season and the climate where it stands.
  LeafStage leaves = LeafStage::Green;
  std::uint8_t inSeason = kAllSeasons;  // the season bit now (all of them where there are no seasons)
};

// ---- The generator ----------------------------------------------------------------------------------------------

class WorldGen {
 public:
  WorldGen(WorldSettings settings, const FeatureLibrary* features);

  const WorldSettings& settings() const { return s_; }
  // The column at cell (x, z). Pure: the same answer for the same settings, always.
  Column column(std::int64_t x, std::int64_t z) const;
  // Natural features standing in chunk (cx, cz), in a fixed order.
  void features(std::int64_t cx, std::int64_t cz, std::vector<Feature>& out) const;
  // A good place to start: dry, gentle land. In an infinite world, in any biome, anywhere within a dozen km of the
  // middle; in a finite one, in a mild biome near the middle. Cell coordinates.
  void findSpawn(std::int64_t& x, std::int64_t& z) const;
  // Does the land go on (generator version 3), rather than ending in a ring of ocean?
  bool infinite() const;
  // Half the world's width, in cells: a finite world's size, or an infinite one's far border (50,000 km out: the world
  // is 100,000 km across).
  std::int64_t halfCells() const;

  // Climate pieces, for tests and the HUD.
  // plateEdge: as plateEdge() below.
  double elevationM(double mx, double mz, double* continent = nullptr, double* mountainMask = nullptr,
                    double* plateEdge = nullptr) const;
  // The real-world patch (and its family) most shaping the land at (mx, mz), or null (generator version 2).
  const TopoPatch* topoAt(double mx, double mz) const;
  // How cold the region is, 0 (the hottest) to 1 (the coldest): latitude in a finite world, broad noise in an
  // infinite one, spread evenly either way.
  double coldness(double mx, double mz) const;
  // The yearly mean temperature there at sea level (degrees C), before height cools it.
  double baseTemperature(double mx, double mz) const;

  // The biome region at (mx, mz) (generator version 4): its biome, and how far it is (metres, about) to the nearest
  // region of another biome when that is within 150 m (further, 1e9). Older versions: the column's biome, no edge.
  struct Region {
    Biome biome = Biome::Grasslands;
    double edge = 1e9;
    std::int64_t i = 0, j = 0;  // which region (its site on the grid)
  };
  Region region(double mx, double mz) const;

  // Rivers (generator version 5): the nearest river or delta channel. Rivers run at sea level, so a boat can go from
  // the sea up any of them.
  struct River {
    double bank = 1e9;              // metres from its nearest bank (negative: in the water); 1e9: no river near
    double width = 0;               // metres across
    double flowX = 0, flowZ = 0;    // downstream, a unit vector
    double delta = 0;               // 0..1: how much this is the flat land of a delta
    double deltaLevel = 0;          // that flat's height (metres)
  };
  River river(double mx, double mz) const;
  // Version 5: about how far (metres) from the strait between this continent and the next (below 0: in it, and so
  // always open sea); 1e6 where no other continent is near. Older versions: 1e9.
  double plateEdge(double mx, double mz) const;

  struct RiverSite;   // a point of the drainage network (Plates.cpp)
  struct RiverShape;  // a river's course from one site to the next, and its delta

 private:
  double continentV5(double mx, double mz, double* edge = nullptr) const;
  double continentAt(double mx, double mz) const;  // the version's continent field
  // The continent field (metres; above 0 is land), how far from a strait (as plateEdge()), and what water runs down.
  // exact: work it out on the spot, not blended from the grid the terrain uses.
  double plateField(double mx, double mz, double* edge, double* potential, bool exact = false) const;
  RiverSite& riverSite(std::int64_t i, std::int64_t j) const;
  void riverDown(RiverSite& s, bool resolved) const;
  int riverAcc(std::int64_t i, std::int64_t j) const;
  const RiverShape& riverShape(std::int64_t i, std::int64_t j) const;
  // The lowest the rivers and their valleys cut the ground at (mx, mz) (metres; 1e9 where none reach), and the river
  // and delta there.
  double carveRivers(double mx, double mz, double edge, double mask, River* out) const;
  Column columnV4(std::int64_t x, std::int64_t z) const;
  double continentV4(double mx, double mz) const;
  double mountainMask(double mx, double mz, double c) const;
  double moistScale() const;     // metres: how broad wet and dry lands are
  double mountainScale() const;  // metres: how broad mountain ranges are
  double volcano(double mx, double mz) const;
  Biome regionBiome(std::int64_t i, std::int64_t j, double sx, double sz) const;
  double hillsV2(double mx, double mz, double c) const;
  double mountainsV2(double mx, double mz) const;
  TopoDrop hillDrop(std::int64_t i, std::int64_t j) const;
  TopoDrop mountainDrop(std::int64_t i, std::int64_t j) const;
  bool goodSpawn(std::int64_t x, std::int64_t z, bool mildOnly) const;

  WorldSettings s_;
  const FeatureLibrary* features_;
  std::uint64_t dropKey_ = 0;  // what the drop cache must match: the seed and settings that shape the drops
};

}  // namespace pb::world
